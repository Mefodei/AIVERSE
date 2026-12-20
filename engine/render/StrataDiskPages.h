#pragma once
// STRATA Stage 15.3: independently stored, checksum-verified index pages.
// Offline writer creates a deterministic .strataidx archive. Runtime keeps
// a bounded worker queue; no file reads occur in per-frame demand gathering.
// Does NOT own or modify ModelAsset, gfx::Device, ECS or Renderer3D.
#include "StrataModelAdapter.h"
#include <cstddef>
#include <span>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::render::strata {

struct DiskPageStats {
    uint64_t completedReads=0, failedReads=0, bytesRead=0;
    uint64_t requests=0, queueRefused=0, queued=0, readyBytes=0;
};

// One streamed node of a mesh-page archive: the node's own vertex records,
// in first-use order, and triangle indices local to those records. Vertex
// and index payloads both live on disk; nothing refers to the source VB.
struct MeshPage {
    std::vector<ModelVertex> vertices;
    std::vector<uint32_t> indices;
    size_t bytes() const {
        return vertices.size()*sizeof(ModelVertex)+indices.size()*sizeof(uint32_t);
    }
};
// Pure helper shared by the writer and tests: gather the unique vertices of
// one node (absolute source indices) and rebase its triangles onto them.
bool buildMeshPage(std::span<const uint32_t> indices,
                   std::span<const ModelVertex> vertices, MeshPage& out);

// How mesh pages are stored on disk. Raw keeps the 60-byte records as they
// are (archive version 2). Compact (version 3) is lossy but crack free:
// positions and UVs snap to one grid shared by every page of the archive
// (24 and 20 bits over the asset's extent), so a vertex that two pages share
// decodes to the same floats; normals and tangent directions are 2x16-bit
// octahedral (renormalised); tangent w, colour, joints and weights are kept
// exactly. Fields are delta coded, split into byte planes and, where the
// build carries the zstd encoder (DiskIndexPages::compactCompression()),
// compressed per page. Checksums cover the decoded records.
enum class MeshPageCodec : uint8_t { Raw, Compact };
#define AIVERSE_STRATA_COMPACT_PAGES 1

// One archive contains exactly one immutable ModelAsset source. Metadata and
// source signature are validated at open; pages use FNV-1a (not CRC/security
// signatures). The process-wide executor bounds threads and total ready bytes.
// Native threading is unavailable on Emscripten/WebGL2.
class DiskIndexPages final {
public:
    DiskIndexPages();
    ~DiskIndexPages();
    DiskIndexPages(const DiskIndexPages&)=delete;
    DiskIndexPages& operator=(const DiskIndexPages&)=delete;

    // Offline/importer, synchronous, atomic temp-file rename. With source
    // vertices the archive stores mesh pages (version 2): every node carries
    // its vertex records and local indices, so neither the source vertex
    // buffer nor its index buffer has to be resident at run time.
    static bool writeArchive(const std::string& path, const ModelAsset& asset,
                             std::string* error=nullptr,
                             std::span<const ModelVertex> vertices={},
                             MeshPageCodec codec=MeshPageCodec::Raw);
    // True when Compact pages are also zstd compressed by this build's
    // writer (host tool/test builds, or AIVERSE_ZSTD_ENCODER=ON). Every
    // build reads both forms.
    static bool compactCompression();
    // Runtime. Fails on missing/stale/corrupt manifest or unsupported target.
    bool open(const std::string& path, const ModelAsset& asset,
              size_t readyBudgetBytes=4u*1024u*1024u,
              size_t maxRequests=512, std::string* error=nullptr);
    // Pinned root pages are synchronously read ONCE at scene load. Not a
    // render-frame API; caller must not invoke this in an active encoder.
    bool readRoot(uint32_t primitive, uint32_t node,
                  std::vector<uint32_t>& result, std::string* error=nullptr);
    bool readRoot(uint32_t primitive, uint32_t node,
                  MeshPage& result, std::string* error=nullptr);
    // Nonblocking frame-thread APIs. request() schedules IO, ready() copies
    // verified bytes if available, consume() frees cache after GPU publication.
    // Drop obsolete queued/ready pages when camera demands change. A
    // currently executing IO read is allowed to finish, then discarded if
    // no longer wanted. Prevents old views from filling the staging cache.
    void retainRequested(
        const std::vector<std::pair<uint32_t,uint32_t>>& wanted);
    bool request(uint32_t primitive, uint32_t node);
    bool ready(uint32_t primitive, uint32_t node,
               std::vector<uint32_t>& out) const;
    // Mesh-page archives only; index-only archives never fill vertices.
    bool ready(uint32_t primitive, uint32_t node, MeshPage& out) const;
    // True when the open archive stores vertex records with every page.
    bool meshPages() const;
    // Vertex records of one page from the verified directory (0 for an
    // index-only archive or an unknown node). No file IO.
    uint32_t pageVertices(uint32_t primitive, uint32_t node) const;
    void consume(uint32_t primitive, uint32_t node);
    bool failed(uint32_t primitive, uint32_t node) const;
    DiskPageStats stats() const;
    bool valid() const;
    void close(); // cancels queue and shared-worker jobs; call before asset unload.

    // Safe deterministic filesystem name from original source key; no path
    // traversal or direct use of model-provided path fragments.
    // Shared by offline cook and scene load. Zero keeps index-only pages.
    static size_t vertexBudgetBytes(double perSourceMB);
    static std::string meshArchiveFilename(const std::string& key, std::span<const ModelVertex> vertices);
    static std::string archiveFilename(const std::string& sourceKey);
private:
    struct State;
    // Single flight per source: repeated requests cannot occupy every shared
    // worker. Called with State::mutex already locked.
    static bool scheduleLocked(const std::shared_ptr<State>& state);
    static void serviceOne(const std::shared_ptr<State>& state);
    std::shared_ptr<State> state_;
};
} // namespace aiverse::render::strata
