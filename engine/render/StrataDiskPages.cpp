#include "StrataDiskPages.h"
#include "engine/core/HashPrimitives.h"
#include "StrataStreamingCoordinator.h"
#include "third_party/zstd/zstd.h"
#include <algorithm>
#include <atomic>
#include <array>
#include <bit>
#include <unordered_map>
#include <condition_variable>
#include <cstring>
#include <cmath>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <system_error>
#include <thread>
#include <utility>

namespace aiverse::render::strata {
namespace {
using Key=std::pair<uint32_t,uint32_t>;
constexpr char kMagic[8]={'S','T','R','I','D','X','0','3'};
constexpr uint32_t kVersion=1;      // index pages, indices into the source VB
constexpr uint32_t kMeshVersion=2;  // mesh pages: own vertices + local indices
constexpr uint32_t kCompactVersion=3; // mesh pages, MeshPageCodec::Compact
constexpr uint64_t kHeaderSize=40, kEntrySize=32;
constexpr uint64_t kGridSize=64;    // version 3: shared quantisation grid
constexpr uint64_t kMaximumFileSize=256ull*1024ull*1024ull;
// Vertex records are 60 bytes; whole streamed surfaces need larger archives.
constexpr uint64_t kMaximumMeshFileSize=16ull*1024ull*1024ull*1024ull;
static_assert(std::endian::native==std::endian::little,
              "STRATA archives store little-endian raw vertex records");
constexpr uint32_t kMaximumPages=2000000;
bool fail(std::string* err,const char* reason) {
    if(err)*err=reason;
    return false;
}
void put32(std::ostream& out,uint32_t value) {
    for(unsigned i=0;i<4;++i)out.put(char((value>>(i*8))&255u));
}
void put64(std::ostream& out,uint64_t value) {
    for(unsigned i=0;i<8;++i)out.put(char((value>>(i*8))&255u));
}
bool get32(std::istream& in,uint32_t& value) {
    value=0;
    for(unsigned i=0;i<4;++i) {
        const int b=in.get();
        if(b==std::char_traits<char>::eof())return false;
        value |= uint32_t(uint8_t(b))<<(i*8);
    }
    return true;
}
[[maybe_unused]] bool get64(std::istream& in,uint64_t& value) { // unused on Emscripten (no disk pages)
    value=0;
    for(unsigned i=0;i<8;++i) {
        const int b=in.get();
        if(b==std::char_traits<char>::eof())return false;
        value |= uint64_t(uint8_t(b))<<(i*8);
    }
    return true;
}
void mix(uint64_t& hash,uint32_t value) { hash=fnv1a64Le(hash,value,4); }
uint64_t hashIndices(const uint32_t* data,size_t count) {
    uint64_t hash=kFnv64Offset;
    for(size_t i=0;i<count;++i)mix(hash,data[i]);
    return hash;
}
// Mesh pages: vertex record words first, then the local indices.
uint64_t hashMeshPage(const ModelVertex* vertices,size_t vertexCount,
                      const uint32_t* indices,size_t indexCount) {
    static_assert(sizeof(ModelVertex)%4==0);
    uint64_t hash=kFnv64Offset;
    const auto* bytes=reinterpret_cast<const uint8_t*>(vertices);
    for(size_t i=0;i<vertexCount*sizeof(ModelVertex);i+=4){
        uint32_t word=0;
        std::memcpy(&word,bytes+i,4);
        mix(hash,word);
    }
    for(size_t i=0;i<indexCount;++i)mix(hash,indices[i]);
    return hash;
}
uint64_t signature(const ModelAsset& asset) {
    uint64_t hash=kFnv64Offset;
    mix(hash,uint32_t(asset.primitives.size()));
    for(const auto& entry:asset.primitives){
        mix(hash,entry.mesh);mix(hash,entry.primitive);mix(hash,entry.material);
        const auto& g=entry.geometry;
        mix(hash,uint32_t(g.nodes.size()));
        mix(hash,uint32_t(g.indices.size()));
        mix(hash,uint32_t(g.roots.size()));
        for(uint32_t root:g.roots)mix(hash,root);
        for(const auto& n:g.nodes){
            mix(hash,n.firstChild);mix(hash,n.childCount);
            mix(hash,n.firstIndex);mix(hash,n.indexCount);
            mix(hash,n.materialGroup);
            uint32_t bits=0;
            std::memcpy(&bits,&n.geometricError,sizeof(bits));
            mix(hash,bits);
        }
        for(uint32_t index:g.indices)mix(hash,index);
    }
    return hash;
}
struct Entry {
    uint32_t count=0, vertices=0; // vertices: mesh pages only
    uint64_t offset=0, checksum=0;
    uint64_t stored=0;            // bytes on disk; differs from bytes() in v3
    uint64_t bytes() const {
        return uint64_t(vertices)*sizeof(ModelVertex)+uint64_t(count)*sizeof(uint32_t);
    }
};

// ---- MeshPageCodec::Compact ------------------------------------------------
// One grid for the whole archive: equal source floats give equal grid
// coordinates in every page, and decoding is a pure function of them.
struct Grid {
    double pos[3]{}, posStep=1, uv[2]{}, uvStep=1;
};
constexpr unsigned kPosBits=24, kUvBits=20;
constexpr uint8_t kStoredPlanes=0, kZstdPlanes=1;
// Column widths of one vertex: grid x,y,z; grid u,v; normal oct x,y; tangent
// oct x,y; flags; tangent w; colour; joints; weights.
constexpr std::array<uint8_t,14> kColumns{4,4,4,4,4,2,2,2,2,1,4,4,4,4};
constexpr uint64_t kCompactVertexBytes=45, kCompactIndexBytes=4;
static_assert(sizeof(ModelVertex)==60, "Compact codec maps every ModelVertex field");

uint64_t compactRawBytes(uint64_t vertices,uint64_t indices) {
    return vertices*kCompactVertexBytes+indices*kCompactIndexBytes;
}
uint32_t zigzag(int64_t v) { return uint32_t((uint64_t(v)<<1)^uint64_t(v>>63)); }
int64_t unzigzag(uint32_t v) { return int64_t(v>>1)^-int64_t(v&1u); }
bool gridFor(std::span<const ModelVertex> vertices,Grid& grid) {
    double lo[5],hi[5];
    for(unsigned k=0;k<5;++k){lo[k]=HUGE_VAL;hi[k]=-HUGE_VAL;}
    for(const auto& v:vertices){
        const float f[5]{v.pos.x,v.pos.y,v.pos.z,v.uv.x,v.uv.y};
        for(unsigned k=0;k<5;++k){
            if(!std::isfinite(f[k]))return false;
            lo[k]=std::min(lo[k],double(f[k]));
            hi[k]=std::max(hi[k],double(f[k]));
        }
    }
    double pe=0,ue=0;
    for(unsigned k=0;k<3;++k){grid.pos[k]=lo[k];pe=std::max(pe,hi[k]-lo[k]);}
    for(unsigned k=0;k<2;++k){grid.uv[k]=lo[k+3];ue=std::max(ue,hi[k+3]-lo[k+3]);}
    grid.posStep=pe>0 ? pe/double((1u<<kPosBits)-1u) : 1.0;
    grid.uvStep=ue>0 ? ue/double((1u<<kUvBits)-1u) : 1.0;
    return true;
}
uint32_t snap(float value,double base,double step,unsigned bits) {
    const double q=std::nearbyint((double(value)-base)/step);
    return uint32_t(std::clamp(q,0.0,double((1u<<bits)-1u)));
}
float unsnap(uint32_t q,double base,double step) {
    return float(std::fma(double(q),step,base));
}
// Octahedral unit vector, 16 bits per axis; false for a (near) zero vector.
bool octEncode(const float* v,uint16_t& ox,uint16_t& oy) {
    const double x=v[0],y=v[1],z=v[2];
    const double l1=std::abs(x)+std::abs(y)+std::abs(z);
    if(!(l1>1e-20) || !std::isfinite(l1)){ox=oy=0;return false;}
    double px=x/l1,py=y/l1;
    if(z<0){
        const double qx=(1-std::abs(py))*(px>=0?1:-1);
        const double qy=(1-std::abs(px))*(py>=0?1:-1);
        px=qx;py=qy;
    }
    ox=uint16_t(std::nearbyint((std::clamp(px,-1.0,1.0)*0.5+0.5)*65535.0));
    oy=uint16_t(std::nearbyint((std::clamp(py,-1.0,1.0)*0.5+0.5)*65535.0));
    return true;
}
void octDecode(uint16_t ox,uint16_t oy,float* out) {
    double x=double(ox)/65535.0*2.0-1.0, y=double(oy)/65535.0*2.0-1.0;
    const double z=1.0-std::abs(x)-std::abs(y);
    if(z<0){
        const double nx=(1.0-std::abs(y))*(x>=0?1:-1);
        const double ny=(1.0-std::abs(x))*(y>=0?1:-1);
        x=nx;y=ny;
    }
    const double len=std::sqrt(x*x+y*y+z*z);
    out[0]=float(x/len);out[1]=float(y/len);out[2]=float(z/len);
}
// Byte planes: every column, byte by byte, over all vertices, then the four
// byte planes of the zigzag index deltas.
void encodeCompact(const MeshPage& page,const Grid& grid,std::vector<uint8_t>& raw) {
    const size_t n=page.vertices.size(), m=page.indices.size();
    raw.assign(size_t(compactRawBytes(n,m)),0);
    std::array<uint32_t,14> previous{};
    std::array<size_t,14> plane{};
    size_t at=0;
    for(size_t c=0;c<kColumns.size();++c){plane[c]=at;at+=size_t(kColumns[c])*n;}
    for(size_t i=0;i<n;++i){
        const ModelVertex& v=page.vertices[i];
        std::array<uint32_t,14> value{};
        const float pos[3]{v.pos.x,v.pos.y,v.pos.z}, uv[2]{v.uv.x,v.uv.y};
        const float nrm[3]{v.nrm.x,v.nrm.y,v.nrm.z};
        const float tangent[3]{v.tangent.x,v.tangent.y,v.tangent.z};
        for(unsigned k=0;k<3;++k)value[k]=snap(pos[k],grid.pos[k],grid.posStep,kPosBits);
        for(unsigned k=0;k<2;++k)value[3+k]=snap(uv[k],grid.uv[k],grid.uvStep,kUvBits);
        uint16_t o[4]{};
        uint32_t flags=0;
        if(!octEncode(nrm,o[0],o[1]))flags|=1u;
        if(!octEncode(tangent,o[2],o[3]))flags|=2u;
        for(unsigned k=0;k<4;++k)value[5+k]=o[k];
        value[9]=flags;
        std::memcpy(&value[10],&v.tangent.w,4);
        value[11]=v.color;
        std::memcpy(&value[12],v.joints,4);
        std::memcpy(&value[13],v.weights,4);
        for(size_t c=0;c<kColumns.size();++c){
            uint32_t stored=value[c];
            if(c<5)stored=zigzag(int64_t(value[c])-int64_t(previous[c]));
            else if(c<9)stored=uint16_t(value[c]-previous[c]);
            previous[c]=value[c];
            for(unsigned b=0;b<kColumns[c];++b)
                raw[plane[c]+b*n+i]=uint8_t(stored>>(8*b));
        }
    }
    int64_t last=0;
    for(size_t i=0;i<m;++i){
        const uint32_t d=zigzag(int64_t(page.indices[i])-last);
        last=page.indices[i];
        for(unsigned b=0;b<4;++b)raw[at+b*m+i]=uint8_t(d>>(8*b));
    }
}
bool decodeCompact(const uint8_t* raw,uint32_t n,uint32_t m,const Grid& grid,MeshPage& page) {
    page.vertices.assign(n,ModelVertex{});
    page.indices.assign(m,0);
    std::array<uint32_t,14> previous{};
    std::array<size_t,14> plane{};
    size_t at=0;
    for(size_t c=0;c<kColumns.size();++c){plane[c]=at;at+=size_t(kColumns[c])*n;}
    for(size_t i=0;i<n;++i){
        std::array<uint32_t,14> value{};
        for(size_t c=0;c<kColumns.size();++c){
            uint32_t stored=0;
            for(unsigned b=0;b<kColumns[c];++b)
                stored|=uint32_t(raw[plane[c]+b*n+i])<<(8*b);
            if(c<5){
                const int64_t q=int64_t(previous[c])+unzigzag(stored);
                const unsigned bits=c<3 ? kPosBits : kUvBits;
                if(q<0 || q>int64_t((1u<<bits)-1u))return false;
                value[c]=uint32_t(q);
            }else if(c<9)value[c]=uint16_t(previous[c]+stored);
            else value[c]=stored;
            previous[c]=value[c];
        }
        ModelVertex& v=page.vertices[i];
        v.pos={unsnap(value[0],grid.pos[0],grid.posStep),
               unsnap(value[1],grid.pos[1],grid.posStep),
               unsnap(value[2],grid.pos[2],grid.posStep)};
        v.uv={unsnap(value[3],grid.uv[0],grid.uvStep),
              unsnap(value[4],grid.uv[1],grid.uvStep)};
        if(value[9]&~3u)return false;
        float d[3]{};
        v.nrm={0,0,0};
        if(!(value[9]&1u)){
            octDecode(uint16_t(value[5]),uint16_t(value[6]),d);
            v.nrm={d[0],d[1],d[2]};
        }
        v.tangent={0,0,0,0};
        if(!(value[9]&2u)){
            octDecode(uint16_t(value[7]),uint16_t(value[8]),d);
            v.tangent={d[0],d[1],d[2],0};
        }
        std::memcpy(&v.tangent.w,&value[10],4);
        v.color=value[11];
        std::memcpy(v.joints,&value[12],4);
        std::memcpy(v.weights,&value[13],4);
    }
    int64_t last=0;
    for(size_t i=0;i<m;++i){
        uint32_t d=0;
        for(unsigned b=0;b<4;++b)d|=uint32_t(raw[at+b*m+i])<<(8*b);
        const int64_t index=last+unzigzag(d);
        if(index<0 || index>=int64_t(n))return false;
        page.indices[i]=uint32_t(index);
        last=index;
    }
    return true;
}
bool compactCompressionAvailable() {
#if AIVERSE_STRATA_ZSTD_WRITE
    return true;
#else
    return false;
#endif
}
// Stored page: one method byte, then the planes as they are or zstd'd.
void packCompact(const std::vector<uint8_t>& raw,std::vector<uint8_t>& out) {
#if AIVERSE_STRATA_ZSTD_WRITE
    out.resize(1+ZSTD_compressBound(raw.size()));
    const size_t got=ZSTD_compress(out.data()+1,out.size()-1,raw.data(),raw.size(),9);
    if(!ZSTD_isError(got) && got<raw.size()){
        out[0]=kZstdPlanes;
        out.resize(1+got);
        return;
    }
#endif
    out.resize(1+raw.size());
    out[0]=kStoredPlanes;
    if(!raw.empty())std::memcpy(out.data()+1,raw.data(),raw.size());
}

bool verifyPage(const Entry& entry,const MeshPage& page) {
    if(entry.vertices){
        for(uint32_t index:page.indices)
            if(index>=entry.vertices)return false;
        return hashMeshPage(page.vertices.data(),page.vertices.size(),
                            page.indices.data(),page.indices.size())==entry.checksum;
    }
    return hashIndices(page.indices.data(),page.indices.size())==entry.checksum;
}
bool readPage(const std::string& path,const Entry& entry,MeshPage& out,
              const Grid* compact=nullptr) {
    std::ifstream file(path,std::ios::binary);
    if(!file || entry.count==0)return false;
    file.seekg(std::streamoff(entry.offset),std::ios::beg);
    if(!file)return false;
    MeshPage page;
    if(compact){
        const uint64_t rawBytes=compactRawBytes(entry.vertices,entry.count);
        if(entry.stored<2 || entry.stored>rawBytes+1)return false;
        std::vector<uint8_t> stored(size_t(entry.stored));
        file.read(reinterpret_cast<char*>(stored.data()),std::streamsize(stored.size()));
        if(!file)return false;
        std::vector<uint8_t> raw;
        if(stored[0]==kStoredPlanes){
            if(entry.stored!=rawBytes+1)return false;
            raw.assign(stored.begin()+1,stored.end());
        }else if(stored[0]==kZstdPlanes){
            raw.resize(size_t(rawBytes));
            const size_t got=ZSTD_decompress(raw.data(),raw.size(),
                                              stored.data()+1,stored.size()-1);
            if(ZSTD_isError(got) || got!=raw.size())return false;
        }else return false;
        if(!decodeCompact(raw.data(),entry.vertices,entry.count,*compact,page) ||
           !verifyPage(entry,page))
            return false;
        out=std::move(page);
        return true;
    }
    page.vertices.resize(entry.vertices);
    if(entry.vertices){
        file.read(reinterpret_cast<char*>(page.vertices.data()),
                  std::streamsize(entry.vertices*sizeof(ModelVertex)));
        if(!file)return false;
    }
    page.indices.resize(entry.count);
    for(uint32_t& index:page.indices)
        if(!get32(file,index))return false;
    if(!verifyPage(entry,page))return false;
    out=std::move(page);
    return true;
}
bool sourceValid(const ModelAsset& asset) {
    if(asset.primitives.empty() || !asset.skipped.empty())return false;
    for(const auto& entry:asset.primitives){
        const auto& g=entry.geometry;
        if(!validate(g.nodes,g.roots) ||
           g.bounds.size()!=g.nodes.size() || g.indices.empty())
            return false;
        for(size_t n=0;n<g.nodes.size();++n) {
            const auto& node=g.nodes[n];
            if(!node.resident ||
               node.firstIndex>g.indices.size() ||
               node.indexCount>g.indices.size()-node.firstIndex)
                return false;
            const auto& b=g.bounds[n];
            for(unsigned k=0;k<3;++k)
                if(!std::isfinite(b.min[k]) || !std::isfinite(b.max[k]) ||
                   b.min[k]>b.max[k])
                    return false;
        }
    }
    return true;
}
} // namespace

bool buildMeshPage(std::span<const uint32_t> indices,
                   std::span<const ModelVertex> vertices,MeshPage& out) {
    MeshPage page;
    page.indices.reserve(indices.size());
    std::unordered_map<uint32_t,uint32_t> local;
    local.reserve(indices.size());
    for(uint32_t index:indices){
        if(index>=vertices.size())return false;
        const auto [it,added]=local.emplace(index,uint32_t(page.vertices.size()));
        if(added)page.vertices.push_back(vertices[index]);
        page.indices.push_back(it->second);
    }
    out=std::move(page);
    return true;
}

// A failed read is retried after a request-count backoff (2,4,8,16
// request() calls) and becomes permanent only after kMaxReadAttempts
// consecutive failures; a verified read clears the record. Transient IO
// errors therefore do not pin a page to its coarse parent forever.
constexpr uint32_t kMaxReadAttempts=5;
constexpr uint32_t kPermanentFailure=std::numeric_limits<uint32_t>::max();
struct ReadFailure {
    uint32_t attempts=0;
    uint32_t cooldown=0; // remaining refused request() calls
};

struct DiskIndexPages::State {
    std::string path;
    std::map<Key,Entry> entries;
    mutable std::mutex mutex;
    std::condition_variable cv;
    std::deque<Key> queue;
    std::set<Key> pending;
    std::set<Key> desired;
    std::map<Key,ReadFailure> failures;
    std::map<Key,MeshPage> pages;
    bool meshPages=false;
    bool compact=false; // version 3
    Grid grid;
    const Grid* codec() const { return compact ? &grid : nullptr; }
    size_t readyLimit=0, queuedLimit=0, readyBytes=0;
    std::atomic<bool> cancelled{false};
    // Single flight per archive: the one executing job's key. abortActive
    // is what the job's shared-memory wait observes; close() and a
    // retainRequested() that drops activeKey set it.
    std::atomic<bool> abortActive{false};
    Key activeKey{};
    bool hasActive=false;
    bool stop=false, scheduled=false;
    DiskPageStats counters;
    void recordFailureLocked(const Key& key) {
        auto& f=failures[key];
        ++f.attempts;
        f.cooldown=f.attempts>=kMaxReadAttempts ? kPermanentFailure :
                   (2u<<std::min<uint32_t>(f.attempts-1,3u));
        ++counters.failedReads;
    }
};

// scheduleLocked is called only under State::mutex. A single shared-worker
// task per archive permits fair rotation across many simultaneous worlds.
bool DiskIndexPages::scheduleLocked(const std::shared_ptr<State>& state) {
    if(state->stop || state->scheduled || state->queue.empty())return true;
    state->scheduled=true;
    if(!submitSharedDiskJob([state]{serviceOne(state);})){ 
        state->scheduled=false;
        ++state->counters.queueRefused;
        return false;
    }
    return true;
}

void DiskIndexPages::serviceOne(const std::shared_ptr<State>& state) {
    Key key{};
    Entry entry{};
    size_t bytes=0;
    {
        std::lock_guard lock(state->mutex);
        if(state->stop || state->queue.empty()){
            state->scheduled=false;
            return;
        }
        key=state->queue.front();
        state->queue.pop_front();
        if(!state->desired.count(key)){
            state->pending.erase(key);
            state->scheduled=false;
            (void)scheduleLocked(state);
            return;
        }
        entry=state->entries.at(key);
        bytes=size_t(entry.bytes());
        if(bytes>state->readyLimit-state->readyBytes){
            // Do not hold a globally shared worker blocked on one scene's
            // full CPU cache; consume()/retainRequested() will reschedule.
            state->queue.push_front(key);
            state->scheduled=false;
            return;
        }
        state->activeKey=key;
        state->hasActive=true;
        state->abortActive.store(false,std::memory_order_release);
    }
    if(!acquireSharedDiskReady(bytes,state->abortActive)){
        std::lock_guard lock(state->mutex);
        state->pending.erase(key);
        state->hasActive=false;
        // Closing or no longer wanted is a cancellation, not a read error.
        if(!state->stop && state->desired.count(key))
            state->recordFailureLocked(key);
        state->scheduled=false;
        (void)scheduleLocked(state);
        return;
    }
    MeshPage payload;
    bool okay=false;
    try { okay=readPage(state->path,entry,payload,state->codec()); }
    catch (const std::exception&) { okay=false; }
    bool keep=false;
    {
        std::lock_guard lock(state->mutex);
        state->pending.erase(key);
        state->hasActive=false;
        if(!state->stop){
            if(okay){
                ++state->counters.completedReads;
                state->counters.bytesRead+=bytes;
                state->failures.erase(key); // verified: forget earlier errors
                if(state->desired.count(key)){
                    state->readyBytes+=bytes;
                    state->pages[key]=std::move(payload);
                    keep=true;
                }
            }else if(state->desired.count(key)){
                state->recordFailureLocked(key);
            }
        }
        state->scheduled=false;
        (void)scheduleLocked(state);
    }
    if(!keep)releaseSharedDiskReady(bytes);
}

DiskIndexPages::DiskIndexPages()=default;
DiskIndexPages::~DiskIndexPages(){close();}

std::string DiskIndexPages::archiveFilename(const std::string& sourceKey) {
    const uint64_t h=fnv1a64(sourceKey);
    std::ostringstream result;
    result<<"strata-"<<std::hex<<std::setw(16)<<std::setfill('0')<<h<<".strataidx";
    return result.str();
}

size_t DiskIndexPages::vertexBudgetBytes(double mb) {
    return mb>=1 && mb<=1024 ? size_t(mb*1024*1024) : 0;
}

// GPU-TWIN: exempt — archive naming is file I/O.
// SIMD: exempt — reuse the shared streaming file hash.
std::string DiskIndexPages::meshArchiveFilename(const std::string& key,
                                                std::span<const ModelVertex> vertices) {
    // The hierarchy key excludes some attributes, including generated tangents.
    const auto hash=fnv1a64(reinterpret_cast<const uint8_t*>(vertices.data()),vertices.size_bytes());
    return "mesh-"+std::to_string(hash)+"-"+archiveFilename(key);
}

bool DiskIndexPages::compactCompression() { return compactCompressionAvailable(); }

namespace {
void putDouble(std::ostream& out,double value) {
    uint64_t bits=0;
    std::memcpy(&bits,&value,8);
    put64(out,bits);
}
[[maybe_unused]] bool getDouble(std::istream& in,double& value) { // unused on Emscripten (no disk pages)
    uint64_t bits=0;
    if(!get64(in,bits))return false;
    std::memcpy(&value,&bits,8);
    return std::isfinite(value);
}
bool finishArchive(std::ofstream& file,const std::filesystem::path& temporary,
                   const std::filesystem::path& destination,std::string* error) {
    file.flush();
    const bool good=bool(file);
    file.close();
    std::error_code ec;
    if(!good){
        std::filesystem::remove(temporary,ec);
        return fail(error,"STRATA disk archive write failed");
    }
    std::filesystem::rename(temporary,destination,ec);
    if(ec){
        std::filesystem::remove(temporary,ec);
        return fail(error,"STRATA disk archive atomic rename failed");
    }
    return true;
}
} // namespace

bool DiskIndexPages::writeArchive(const std::string& path,
                                  const ModelAsset& asset,std::string* error,
                                  std::span<const ModelVertex> vertices,
                                  MeshPageCodec codec) {
    if(error)error->clear();
    if(path.empty() || !sourceValid(asset))
        return fail(error,"STRATA disk archive requires valid staged asset");
    const bool mesh=!vertices.empty();
    const bool compact=mesh && codec==MeshPageCodec::Compact;
    Grid grid;
    if(compact && !gridFor(vertices,grid))
        return fail(error,"STRATA compact pages need finite positions and UVs");
    std::vector<std::pair<Key,Entry>> directory;
    for(uint32_t p=0;p<asset.primitives.size();++p){
        const auto& g=asset.primitives[p].geometry;
        for(uint32_t n=0;n<g.nodes.size();++n){
            const auto& node=g.nodes[n];
            const std::span<const uint32_t> source(g.indices.data()+node.firstIndex,node.indexCount);
            Entry entry{node.indexCount,0,0,0};
            if(mesh && !compact){
                MeshPage page;
                if(!buildMeshPage(source,vertices,page))
                    return fail(error,"STRATA mesh page references a missing vertex");
                entry.vertices=uint32_t(page.vertices.size());
                entry.checksum=hashMeshPage(page.vertices.data(),page.vertices.size(),
                                            page.indices.data(),page.indices.size());
            }else if(!mesh)entry.checksum=hashIndices(source.data(),source.size());
            directory.push_back({{p,n},entry});
            if(directory.size()>kMaximumPages)
                return fail(error,"STRATA archive too many pages");
        }
    }
    const uint64_t limit=mesh ? kMaximumMeshFileSize : kMaximumFileSize;
    const uint64_t dataOffset=kHeaderSize+directory.size()*kEntrySize+(compact ? kGridSize : 0);
    const std::filesystem::path destination(path);
    const std::filesystem::path temporary=destination.string()+".tmp";
    std::ofstream file(temporary,std::ios::binary|std::ios::trunc);
    if(!file)return fail(error,"STRATA archive output cannot be created");
    auto abandon=[&](const char* reason){
        file.close();
        std::error_code ec;
        std::filesystem::remove(temporary,ec);
        return fail(error,reason);
    };
    auto writeHead=[&](){
        file.write(kMagic,8);
        put32(file,compact ? kCompactVersion : mesh ? kMeshVersion : kVersion);
        put32(file,uint32_t(directory.size()));
        put64(file,signature(asset));
        put64(file,kHeaderSize);
        put64(file,dataOffset);
        for(const auto& [key,entry]:directory){
            put32(file,key.first);put32(file,key.second);
            put32(file,entry.count);put32(file,entry.vertices);
            put64(file,entry.offset);put64(file,entry.checksum);
        }
        if(compact){
            for(unsigned k=0;k<3;++k)putDouble(file,grid.pos[k]);
            putDouble(file,grid.posStep);
            for(unsigned k=0;k<2;++k)putDouble(file,grid.uv[k]);
            putDouble(file,grid.uvStep);
            put64(file,0); // reserved
        }
    };
    if(compact){
        // Page sizes are known only once encoded: stream the pages, then
        // rewrite the header and directory in place.
        writeHead();
        uint64_t cursor=dataOffset;
        std::vector<uint8_t> raw, stored;
        for(auto& [key,entry]:directory){
            const auto& g=asset.primitives[key.first].geometry;
            const uint32_t from=g.nodes[key.second].firstIndex;
            MeshPage page, decoded;
            if(!buildMeshPage({g.indices.data()+from,entry.count},vertices,page))
                return abandon("STRATA mesh page references a missing vertex");
            encodeCompact(page,grid,raw);
            if(!decodeCompact(raw.data(),uint32_t(page.vertices.size()),entry.count,grid,decoded))
                return abandon("STRATA compact page failed to round-trip");
            entry.vertices=uint32_t(page.vertices.size());
            entry.checksum=hashMeshPage(decoded.vertices.data(),decoded.vertices.size(),
                                        decoded.indices.data(),decoded.indices.size());
            entry.offset=cursor;
            packCompact(raw,stored);
            cursor+=stored.size();
            if(cursor>limit)return abandon("STRATA archive exceeds maximum size");
            file.write(reinterpret_cast<const char*>(stored.data()),std::streamsize(stored.size()));
            if(!file)return abandon("STRATA disk archive write failed");
        }
        file.seekp(0,std::ios::beg);
        writeHead();
        return finishArchive(file,temporary,destination,error);
    }
    uint64_t cursor=dataOffset;
    for(auto& entry:directory){
        entry.second.offset=cursor;
        cursor+=entry.second.bytes();
        if(cursor>limit)
            return abandon("STRATA archive exceeds maximum size");
    }
    writeHead();
    for(const auto& [key,entry]:directory){
        const auto& g=asset.primitives[key.first].geometry;
        const uint32_t from=g.nodes[key.second].firstIndex;
        if(mesh){
            MeshPage page;
            if(!buildMeshPage({g.indices.data()+from,entry.count},vertices,page))
                return abandon("STRATA mesh page references a missing vertex");
            file.write(reinterpret_cast<const char*>(page.vertices.data()),
                       std::streamsize(page.vertices.size()*sizeof(ModelVertex)));
            for(uint32_t index:page.indices)put32(file,index);
            continue;
        }
        for(uint32_t n=0;n<entry.count;++n)
            put32(file,g.indices[from+n]);
    }
    return finishArchive(file,temporary,destination,error);
}

bool DiskIndexPages::open(const std::string& path,const ModelAsset& asset,
                          size_t readyBudgetBytes,size_t maxRequests,
                          std::string* error) {
    if(error)error->clear();
    close();
#if defined(__EMSCRIPTEN__)
    (void)path;(void)asset;(void)readyBudgetBytes;(void)maxRequests;
    return fail(error,"STRATA disk IO is unsupported on WebGL2");
#else
    if(!sourceValid(asset) || !readyBudgetBytes || !maxRequests ||
       readyBudgetBytes>kMaximumMeshFileSize || maxRequests>kMaximumPages)
        return fail(error,"STRATA disk archive invalid limits or source");
    std::error_code ec;
    const uint64_t size=std::filesystem::file_size(path,ec);
    if(ec || size<kHeaderSize || size>kMaximumMeshFileSize)
        return fail(error,"STRATA archive missing or oversized");
    std::ifstream file(path,std::ios::binary);
    std::array<char,8> magic{};
    file.read(magic.data(),8);
    uint32_t version=0,count=0;
    uint64_t sourceHash=0,dirOffset=0,dataOffset=0;
    if(!file || magic!=std::array<char,8>{kMagic[0],kMagic[1],kMagic[2],
                                           kMagic[3],kMagic[4],kMagic[5],
                                           kMagic[6],kMagic[7]} ||
       !get32(file,version) || !get32(file,count) ||
       !get64(file,sourceHash) || !get64(file,dirOffset) ||
       !get64(file,dataOffset) ||
       (version!=kVersion && version!=kMeshVersion && version!=kCompactVersion) ||
       (version==kVersion && size>kMaximumFileSize) ||
       !count || count>kMaximumPages ||
       sourceHash!=signature(asset) || dirOffset!=kHeaderSize ||
       dataOffset!=kHeaderSize+uint64_t(count)*kEntrySize+
                   (version==kCompactVersion ? kGridSize : 0) ||
       dataOffset>size)
        return fail(error,"STRATA archive header/signature is invalid");

    auto next=std::make_shared<State>();
    next->path=path;
    next->readyLimit=readyBudgetBytes;
    next->queuedLimit=maxRequests;
    next->meshPages=version==kMeshVersion || version==kCompactVersion;
    next->compact=version==kCompactVersion;
    uint64_t expectedPages=0;
    for(uint32_t p=0;p<asset.primitives.size();++p)
        expectedPages+=asset.primitives[p].geometry.nodes.size();
    if(expectedPages!=count)
        return fail(error,"STRATA archive page count differs from source");

    uint64_t previousEnd=dataOffset;
    std::vector<Entry*> order; // file order, for compact stored sizes
    order.reserve(count);
    for(uint32_t i=0;i<count;++i){
        uint32_t p=0,n=0,indices=0,vertices=0;
        uint64_t offset=0,hash=0;
        if(!get32(file,p)||!get32(file,n)||!get32(file,indices)||
           !get32(file,vertices)||!get64(file,offset)||
           !get64(file,hash)||p>=asset.primitives.size() ||
           n>=asset.primitives[p].geometry.nodes.size() ||
           indices!=asset.primitives[p].geometry.nodes[n].indexCount ||
           (next->meshPages ? (!vertices || vertices>indices) : vertices!=0) ||
           (next->compact ? offset<previousEnd : offset!=previousEnd) ||
           offset>size)
            return fail(error,"STRATA archive directory is corrupt");
        Entry entry{indices,vertices,offset,hash};
        entry.stored=entry.bytes();
        if(!next->compact && entry.bytes()>size-offset)
            return fail(error,"STRATA archive directory is corrupt");
        const auto [slot,added]=next->entries.emplace(Key{p,n},entry);
        if(!added)return fail(error,"STRATA archive directory is corrupt");
        order.push_back(&slot->second);
        previousEnd=next->compact ? offset+2 : offset+entry.bytes();
    }
    if(next->compact){
        // Pages are contiguous: each ends where the next begins.
        if(order.empty() || order.front()->offset!=dataOffset)
            return fail(error,"STRATA archive directory is corrupt");
        for(size_t i=0;i<order.size();++i){
            const uint64_t end=i+1<order.size() ? order[i+1]->offset : size;
            Entry& entry=*order[i];
            entry.stored=end-entry.offset;
            if(entry.stored<2 ||
               entry.stored>compactRawBytes(entry.vertices,entry.count)+1)
                return fail(error,"STRATA archive directory is corrupt");
        }
        previousEnd=size;
        Grid& grid=next->grid;
        uint64_t reserved=0;
        if(!getDouble(file,grid.pos[0]) || !getDouble(file,grid.pos[1]) ||
           !getDouble(file,grid.pos[2]) || !getDouble(file,grid.posStep) ||
           !getDouble(file,grid.uv[0]) || !getDouble(file,grid.uv[1]) ||
           !getDouble(file,grid.uvStep) || !get64(file,reserved) ||
           !(grid.posStep>0) || !(grid.uvStep>0) || reserved)
            return fail(error,"STRATA archive quantisation grid is invalid");
    }
    if(next->entries.size()!=expectedPages || previousEnd!=size)
        return fail(error,"STRATA archive payload length mismatch");
    // A whole sibling group must fit the verified CPU staging cache.
    uint64_t maxSiblingBytes=0;
    for(uint32_t p=0;p<asset.primitives.size();++p){
        const auto& nodes=asset.primitives[p].geometry.nodes;
        for(const auto& parent:nodes){
            uint64_t total=0;
            for(uint32_t child=0;child<parent.childCount;++child)
                total+=next->entries.at(Key{p,parent.firstChild+child}).bytes();
            maxSiblingBytes=std::max(maxSiblingBytes,total);
        }
    }
    if(readyBudgetBytes<maxSiblingBytes)
        return fail(error,"STRATA disk staging budget smaller than sibling group");

    // No per-source thread. Requests are serviced by the process-wide
    // bounded pool; each archive schedules at most one job at a time.
    state_=std::move(next);
    return true;
#endif
}

bool DiskIndexPages::readRoot(uint32_t primitive,uint32_t node,
                              MeshPage& result,std::string* error) {
    if(error)error->clear();
    if(!state_)return fail(error,"STRATA disk archive not open");
    const auto it=state_->entries.find({primitive,node});
    if(it==state_->entries.end())
        return fail(error,"STRATA root page not in archive");
    MeshPage data;
    if(!readPage(state_->path,it->second,data,state_->codec())){
        std::lock_guard lock(state_->mutex);
        ++state_->counters.failedReads;
        return fail(error,"STRATA pinned root page failed integrity check");
    }
    {
        std::lock_guard lock(state_->mutex);
        ++state_->counters.completedReads;
        state_->counters.bytesRead+=data.bytes();
    }
    result=std::move(data);
    return true;
}
bool DiskIndexPages::readRoot(uint32_t primitive,uint32_t node,
                              std::vector<uint32_t>& result,
                              std::string* error) {
    if(state_ && state_->meshPages)
        return fail(error,"STRATA mesh-page root needs its vertex records");
    MeshPage page;
    if(!readRoot(primitive,node,page,error))return false;
    result=std::move(page.indices);
    return true;
}

void DiskIndexPages::retainRequested(
        const std::vector<std::pair<uint32_t,uint32_t>>& wanted) {
    if(!state_)return;
    const auto shared=state_;
    size_t released=0;
    {
        std::lock_guard lock(shared->mutex);
        shared->desired=std::set<Key>(wanted.begin(),wanted.end());
        // An executing read may finish later. The worker checks desired
        // again before publishing its verified result into the CPU cache.
        for(auto it=shared->queue.begin();it!=shared->queue.end();){
            if(!shared->desired.count(*it)){
                shared->pending.erase(*it);
                it=shared->queue.erase(it);
            }else ++it;
        }
        for(auto it=shared->pages.begin();it!=shared->pages.end();){
            if(!shared->desired.count(it->first)){
                released+=it->second.bytes();
                shared->readyBytes-=it->second.bytes();
                it=shared->pages.erase(it);
            }else ++it;
        }
        // The executing job may be waiting for shared CPU-ready memory for
        // a page nobody wants any more: abort that wait (observed by the
        // acquire predicate) instead of letting it occupy the worker.
        if(shared->hasActive && !shared->desired.count(shared->activeKey))
            shared->abortActive.store(true,std::memory_order_release);
        (void)scheduleLocked(shared);
    }
    if(released)releaseSharedDiskReady(released);
    wakeSharedDiskIo(); // wake waiters to re-check memory and abortActive
}

bool DiskIndexPages::request(uint32_t primitive,uint32_t node) {
    if(!state_)return false;
    auto shared=state_;
    const Key key{primitive,node};
    std::lock_guard lock(shared->mutex);
    const auto it=shared->entries.find(key);
    if(shared->stop||it==shared->entries.end()||!shared->desired.count(key))
        return false;
    if(shared->pages.count(key)||shared->pending.count(key))return true;
    if(const auto failure=shared->failures.find(key);
       failure!=shared->failures.end()){
        // Backoff before retrying; permanent after kMaxReadAttempts.
        if(failure->second.cooldown==kPermanentFailure)return false;
        if(failure->second.cooldown){
            --failure->second.cooldown;
            return false;
        }
    }
    if(shared->pending.size()>=shared->queuedLimit){
        ++shared->counters.queueRefused;
        return false;
    }
    shared->pending.insert(key);
    shared->queue.push_back(key);
    ++shared->counters.requests;
    if(!scheduleLocked(shared)){
        shared->pending.erase(key);
        shared->queue.pop_back();
        return false;
    }
    return true;
}

bool DiskIndexPages::ready(uint32_t primitive,uint32_t node,
                           std::vector<uint32_t>& out) const {
    if(!state_)return false;
    auto& s=*state_;
    std::lock_guard lock(s.mutex);
    const auto it=s.pages.find({primitive,node});
    if(s.meshPages || it==s.pages.end())return false;
    out=it->second.indices;
    return true;
}
bool DiskIndexPages::ready(uint32_t primitive,uint32_t node,MeshPage& out) const {
    if(!state_)return false;
    auto& s=*state_;
    std::lock_guard lock(s.mutex);
    const auto it=s.pages.find({primitive,node});
    if(!s.meshPages || it==s.pages.end())return false;
    out=it->second;
    return true;
}
bool DiskIndexPages::meshPages() const {
    if(!state_)return false;
    std::lock_guard lock(state_->mutex);
    return state_->meshPages;
}
uint32_t DiskIndexPages::pageVertices(uint32_t primitive,uint32_t node) const {
    if(!state_)return 0;
    std::lock_guard lock(state_->mutex);
    const auto it=state_->entries.find({primitive,node});
    return it==state_->entries.end() ? 0 : it->second.vertices;
}
void DiskIndexPages::consume(uint32_t primitive,uint32_t node) {
    if(!state_)return;
    auto shared=state_;
    size_t bytes=0;
    {
        std::lock_guard lock(shared->mutex);
        const auto it=shared->pages.find({primitive,node});
        if(it==shared->pages.end())return;
        bytes=it->second.bytes();
        shared->readyBytes-=bytes;
        shared->pages.erase(it);
        (void)scheduleLocked(shared); // room available for a queued sibling
    }
    releaseSharedDiskReady(bytes);
}
bool DiskIndexPages::failed(uint32_t primitive,uint32_t node) const {
    if(!state_)return true;
    auto& s=*state_;
    std::lock_guard lock(s.mutex);
    // True while the last read failed and no retry is in flight (backoff
    // or permanent failure). A successful retry clears it.
    const Key key{primitive,node};
    return s.failures.count(key)!=0 && !s.pending.count(key);
}
DiskPageStats DiskIndexPages::stats() const {
    if(!state_)return {};
    auto& s=*state_;
    std::lock_guard lock(s.mutex);
    auto result=s.counters;
    result.queued=s.pending.size();
    result.readyBytes=s.readyBytes;
    return result;
}
bool DiskIndexPages::valid() const {return bool(state_);}
void DiskIndexPages::close() {
    auto shared=std::move(state_);
    if(!shared)return;
    size_t released=0;
    {
        std::lock_guard lock(shared->mutex);
        shared->stop=true;
        shared->cancelled.store(true,std::memory_order_release);
        shared->abortActive.store(true,std::memory_order_release);
        shared->desired.clear();
        shared->queue.clear();
        shared->pending.clear();
        for(const auto& [key,page]:shared->pages)
            released+=page.bytes();
        shared->pages.clear();
        shared->readyBytes=0;
    }
    if(released)releaseSharedDiskReady(released);
    wakeSharedDiskIo();
    // The executor job owns State with shared_ptr; close never detaches a
    // thread that accesses this DiskIndexPages object or its ModelAsset.
    // Any queued task sees cancelled and exits without publishing.
}
bool SceneStaging::writeDiskArchives(const std::string& directory, const std::string& key,
                                     const Model& prepared, std::string* error) const {
    const auto* asset=find(key);
    if(directory.empty() || !asset || prepared.vertices.empty()){
        if(error)*error="mesh export needs a directory, staged source and prepared vertices";
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(directory,ec);
    if(ec){if(error)*error=ec.message();return false;}
    const auto name=DiskIndexPages::meshArchiveFilename(key,prepared.vertices);
    return DiskIndexPages::writeArchive((std::filesystem::path(directory)/name).string(),
        *asset,error,prepared.vertices,MeshPageCodec::Compact);
}

bool SceneStaging::writeDiskArchives(
        const std::string& directory,
        std::vector<std::string>* failures) const {
    if(failures)failures->clear();
    if(directory.empty())return false;
    std::error_code ec;
    std::filesystem::create_directories(directory,ec);
    if(ec)return false;
    bool success=true;
    for(const auto& [key,asset]:assets_) {
        const auto path=(std::filesystem::path(directory) /
            DiskIndexPages::archiveFilename(key)).string();
        std::string reason;
        if(!DiskIndexPages::writeArchive(path,asset,&reason)) {
            success=false;
            if(failures)
                failures->push_back(key+": "+reason);
        }
    }
    return success;
}
} // namespace aiverse::render::strata
