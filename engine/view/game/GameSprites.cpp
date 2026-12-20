// Sprite-sheet units and buildings (Rts2DView, sprite part): looks from the "sprite" blocks of
// rules.json, facings, per-action animation, team colour, shadows (projected blobs + sun-shadow
// casters, GameSpriteShadow.h), lighting, death animations.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include "Game2DView.h"
#include "engine/render/SpriteDeformation.h"
#include "GameView.h"
#include "ObjectDeformationCache.h"
#include "engine/game/DeformationMotion.h"
#include "GameTerrainSurface.h"

namespace aiverse::game {

using namespace render;

namespace {
constexpr float kPi = 3.14159265358979f;
const char* kActionNames[kActCount] = {"idle", "move", "attack", "work", "build", "die"};
float f(const Json& j, float def) { return j.isNumber() ? float(j.fx().toDouble()) : def; }

struct Basis { float3 right, up, fwd, gRight, gFront; };
Basis basisOf(const Camera& cam) {
    Basis b;
    b.fwd = normalize(cam.target - cam.eye());
    b.right = {std::cos(cam.yaw), 0, -std::sin(cam.yaw)};
    b.up = cross(b.right, b.fwd);
    b.gRight = b.right;
    b.gFront = {std::sin(cam.yaw), 0, std::cos(cam.yaw)};   // on the ground, towards the camera
    return b;
}

// Sutherland-Hodgman of `p` (n points) by a convex polygon of either winding; returns the size.
int clipConvex(const float2* p, int n, const float2* c, int m, float2* out) {
    float area = 0;
    for (int i = 0; i < m; ++i) area += c[i].x * c[(i + 1) % m].y - c[(i + 1) % m].x * c[i].y;
    const float sgn = area >= 0 ? 1.0f : -1.0f;
    float2 a[kMaxSpriteShape], b[kMaxSpriteShape];
    int k = std::min(n, kMaxSpriteShape);
    for (int i = 0; i < k; ++i) a[i] = p[i];
    for (int e = 0; e < m && k > 0; ++e) {
        const float2 e0 = c[e], e1 = c[(e + 1) % m];
        auto side = [&](float2 q) { return sgn * ((e1.x - e0.x) * (q.y - e0.y) - (e1.y - e0.y) * (q.x - e0.x)); };   // >= 0 inside
        int j = 0;
        for (int i = 0; i < k; ++i) {
            const float2 q0 = a[i], q1 = a[(i + 1) % k];
            const float s0 = side(q0), s1 = side(q1);
            if (s0 >= 0 && j < kMaxSpriteShape) b[j++] = q0;
            if ((s0 >= 0) != (s1 >= 0) && j < kMaxSpriteShape) { const float t = s0 / (s0 - s1); b[j++] = {q0.x + (q1.x - q0.x) * t, q0.y + (q1.y - q0.y) * t}; }
        }
        k = j;
        for (int i = 0; i < k; ++i) a[i] = b[i];
    }
    for (int i = 0; i < k; ++i) out[i] = a[i];
    return k;
}

void spriteCorners(const SpriteLook& L, const Basis& B, float3 ground, float3 (&c)[4], float& key) {
    if(L.meshFrame){
        for(int i=0;i<4;++i){
            const float u=(i==1||i==2)?1.f:0.f,v=i>=2?1.f:0.f;
            c[i]=L.meshFrame->transformPoint({(u-L.anchorX)*L.width,(L.anchorY-v)*L.height,0});
        }
        key=-dot(ground,B.up);
        return;
    }
    float3 R = B.right, U = B.up;
    if (L.mode == SpriteLook::Upright) U = {0, 1, 0};
    if (L.mode == SpriteLook::Ground) { R = B.gRight; U = -B.gFront; ground.y += 0.02f; }
    key = -dot(ground, B.up);   // painter order: higher on screen first
    float3 p = ground + B.gRight * L.offsetRight + B.gFront * L.offsetFront + B.up * L.lift;
    float3 tl = p - R * (L.anchorX * L.width) + U * (L.anchorY * L.height) - B.fwd * L.depthBias;
    c[0] = tl;
    c[1] = tl + R * L.width;
    c[2] = c[1] - U * L.height;
    c[3] = tl - U * L.height;
}
} // namespace

bool Rts2DView::init(gfx::Device& dev, const Rules& rules, const std::string& base,
                     const SpriteDefaults& defaults, bool deferTypes) {
    // A prior failed idle barrier leaves this instance owning its GPU handles.
    // The host must call shutdownAfterGpuIdle() before retrying initialization.
    if (ready_ || rules_ || resourceDevice_)
        throw std::logic_error("Rts2DView init: already initialized or recovery pending");
    // Set device ownership before the first allocation; even if init throws,
    // the retained owner can later retry cleanup against the correct device.
    resourceDevice_ = &dev;
    try {
        rules_ = &rules;
        base_ = base;
        defaults_ = defaults;
        textures_.init(dev);
        if (!batch_.init(dev)) {
            std::fprintf(stderr, "[sprites] pipeline: %s\n", dev.lastError().c_str());
            if (!shutdownAfterGpuIdle(dev))
                throw std::runtime_error("Rts2DView init: GPU idle barrier failed");
            return false;
        }
        if (!secondaryBatch_.init(dev)) {
            if (!shutdownAfterGpuIdle(dev))
                throw std::runtime_error("Rts2DView init: GPU idle barrier failed");
            return false;
        }
        // Soft round shadow blob, generated: no file needed.
        const int S = 32;
        std::vector<uint32_t> px(size_t(S * S));
        for (int y = 0; y < S; ++y)
            for (int x = 0; x < S; ++x) {
                float dx = (x + 0.5f) / S * 2 - 1, dy = (y + 0.5f) / S * 2 - 1;
                float a = std::clamp(1.0f - std::sqrt(dx * dx + dy * dy), 0.0f, 1.0f);
                px[size_t(y * S + x)] =
                    rgba(255, 255, 255, uint8_t(std::min(1.0f, a * 1.6f) * 255));
            }
        shadowTex_ = textures_.addGenerated("builtin:shadow", S, S, px, false);
        looks_.assign(rules.types.size(), {});
        loadedTypes_.assign(rules.types.size(), false);
        if (!deferTypes)
            for (size_t i = 0; i < rules.types.size(); ++i) loadType(uint16_t(i));
        ready_ = true;
        return true;
    } catch (...) {
        // This also protects failures from the first batch or texture loader.
        // A second idle attempt can succeed after a transient device stall.
        if (!shutdownAfterGpuIdle(dev))
            throw std::runtime_error("Rts2DView init rollback: GPU idle barrier failed; recovery pending");
        throw;
    }
}

void Rts2DView::loadType(uint16_t type) {
    if (!rules_ || type >= loadedTypes_.size() || loadedTypes_[type]) return;
    const Json& s = rules_->types[type].view["sprite"];
    if (s.isObject()) loadLook(looks_[type], rules_->types[type], s);
    loadedTypes_[type] = true;
}

class Rts2DView::PreparedFrame final {
    friend class Rts2DView;
    Rts2DView* owner=nullptr;
    render::SpriteMesh previousTiles;
    std::shared_ptr<render::SpriteBatch::PreparedFrame> batch;
    std::function<void()> restore;
    bool committed=false;
public:
    ~PreparedFrame() noexcept {
        if(committed || !owner)return;
        if(owner->tileMesh_.vb!=previousTiles.vb && owner->tileMesh_.vb.valid())
            try {owner->resourceDevice_->destroyBuffer(owner->tileMesh_.vb);}catch(...) {}
        owner->tileMesh_=previousTiles;
        restore();owner->preparingFrame_=owner->frameTilesReplaced_=false;
    }
};
std::shared_ptr<Rts2DView::PreparedFrame> Rts2DView::beginFramePreparation() {
    if(preparingFrame_)throw std::logic_error("nested sprite view frame preparation");
    auto frame=std::make_shared<PreparedFrame>();
    frame->restore=[this,
        preparedSprites=preparedSprites_,
        replayingPrepared=replayingPrepared_,
        secondaryGeometryValid=secondaryGeometryValid_,
        emittingBatch=emittingBatch_,
        cam=cam_,
        camRight=camRight_,
        camUp=camUp_,
        camFwd=camFwd_,
        groundRight=groundRight_,
        groundFront=groundFront_,
        time=time_,
        frame=frame_,
        quality=quality_,
        casterRight=casterRight_,
        surface=surface_,
        surfTris=surfTris_,
        cpuMs=cpuMs_,
        seen=seen_,
        corpses=corpses_,
        layer=layer_,
        atlas=atlas_,
        fieldCells=fieldCells_,
        fieldState=fieldState_,
        preparedGpuFrame=preparedGpuFrame_]() mutable noexcept {
        using std::swap;
        swap(preparedSprites_,preparedSprites);
        swap(replayingPrepared_,replayingPrepared);
        swap(secondaryGeometryValid_,secondaryGeometryValid);
        swap(emittingBatch_,emittingBatch);
        swap(cam_,cam);
        swap(camRight_,camRight);
        swap(camUp_,camUp);
        swap(camFwd_,camFwd);
        swap(groundRight_,groundRight);
        swap(groundFront_,groundFront);
        swap(time_,time);
        swap(frame_,frame);
        swap(quality_,quality);
        swap(casterRight_,casterRight);
        swap(surface_,surface);
        swap(surfTris_,surfTris);
        swap(cpuMs_,cpuMs);
        swap(seen_,seen);
        swap(corpses_,corpses);
        swap(layer_,layer);
        swap(atlas_,atlas);
        swap(fieldCells_,fieldCells);
        swap(fieldState_,fieldState);
        swap(preparedGpuFrame_,preparedGpuFrame);
    };
    frame->batch=batch_.beginFramePreparation();
    frame->owner=this;frame->previousTiles=tileMesh_;
    preparingFrame_=true;frameTilesReplaced_=false;
    return frame;
}
void Rts2DView::commitFramePreparation(const std::shared_ptr<PreparedFrame>& frame) noexcept {
    if(!frame || frame->owner!=this || frame->committed)return;
    batch_.commitFramePreparation(frame->batch);
    if(tileMesh_.vb!=frame->previousTiles.vb)
        tileRetirement_.retireBuffer(*resourceDevice_,frame->previousTiles.vb);
    frame->committed=true;preparingFrame_=frameTilesReplaced_=false;
}

bool Rts2DView::shutdownAfterGpuIdle(gfx::Device& dev) {
    if (resourceDevice_ && resourceDevice_ != &dev)
        throw std::logic_error("Rts2DView shutdown: wrong GPU device");
    if (!resourceDevice_) return true;
    if (!dev.waitForResourceIdle()) return false;
    shutdown(dev);
    return true;
}

void Rts2DView::shutdown(gfx::Device& dev) {
    if (resourceDevice_ && resourceDevice_ != &dev)
        throw std::logic_error("Rts2DView shutdown: wrong GPU device");
    if (!resourceDevice_) return;
    if(!tileRetirement_.completeForShutdown(dev))
        throw std::runtime_error("sprite tile retirement requires GPU idle");
    // Also clean partially initialized resources after an init failure.
    batch_.destroyMesh(dev, tileMesh_);
    batch_.shutdown();
    secondaryBatch_.shutdown();
    preparedSprites_.clear();
    secondaryGeometryValid_ = false;
    emittingBatch_ = nullptr;
    textures_.shutdown();
    looks_.clear(); loadedTypes_.clear(); seen_.clear(); corpses_.clear();
    shadowTex_={}; rules_=nullptr;
    resourceDevice_=nullptr;
    ready_ = false;
}

void Rts2DView::loadLook(SpriteLook& L, const UnitType& t, const Json& s) {
    L.sheet = s.getStr("sheet");
    if (L.sheet.empty()) return;
    L.nearest = s.getStr("filter", "nearest") != "linear";
    // atlased sprites are drawn from their pages (trimmed / rotated / meshed frames: spriteShape)
    L.tex = textures_.resolveSprite(L.sheet, L.nearest, base_, int(s["frame"][0].integer(0)), int(s["frame"][1].integer(0)));
    if (!L.tex.valid()) return;
    L.frameW = int(s["frame"][0].integer(L.tex.width));
    L.frameH = int(s["frame"][1].integer(L.frameW));
    L.facings = std::max<int>(1, int(s.getInt("facings", 1)));
    L.mirror = s.getBool("mirror", false) && L.facings % 4 == 0;
    L.team = s.getStr("team", "magenta") != "none";
    std::string mode = s.getStr("mode", "billboard");
    L.mode = mode == "ground" ? SpriteLook::Ground : mode == "upright" ? SpriteLook::Upright : SpriteLook::Billboard;
    const bool flat = L.mode == SpriteLook::Ground;
    if(!flat && s["deformation"].isObject()){
        try{L.deformation=std::make_shared<SpriteDeformation>(makeSpriteDeformation(s["deformation"]));}
        catch(const std::invalid_argument&){L.deformation.reset();} // malformed optional look falls back to the original
    }
    // A standalone deformed image uses its full height, including non-square panels.
    if(L.deformation&&!s.has("frame")&&!s.has("actions")&&L.facings==1)L.frameH=L.tex.height;
    L.rotate = flat && s.getBool("rotate", false);   // vehicles seen from above: one drawing, any heading
    L.anchorX = f(s["anchor"][0], 0.5f);
    L.anchorY = f(s["anchor"][1], flat ? 0.5f : 1.0f);
    float aspect = float(L.frameH) / float(std::max(1, L.frameW));
    if (s.has("pixelsPerCell")) {
        float ppc = std::max(1.0f, f(s["pixelsPerCell"], 32));
        L.width = L.frameW / ppc; L.height = L.frameH / ppc;
    } else if (s["size"].isArray()) {
        L.width = f(s["size"][0], 1); L.height = f(s["size"][1], L.width * aspect);
    } else {
        L.width = f(s["size"], t.structure ? float(t.footprintW) : 1.0f);
        L.height = L.width * aspect;
    }
    float scale = f(s["scale"], 1.0f);
    L.width *= scale; L.height *= scale;
    // upright drawings of buildings stand on the front edge of their footprint
    L.offsetRight = f(s["offset"][0], 0);
    L.offsetFront = f(s["offset"][1], t.structure && !flat ? t.footprintH * 0.5f : 0.0f);
    L.depthBias = f(s["depthBias"], flat ? 0.0f : L.height * 0.5f + 0.3f);
    L.lift = f(s["lift"], (t.layer & kLayerAir) ? 1.2f : 0.0f);
    L.corpseTime = f(s["corpseTime"], 4);
    L.structure = t.structure;
    L.shadow = parseSpriteShadow(s, defaults_, t.structure, flat, L.width, L.height, t.footprintW, t.footprintH);
    const Json& acts = s["actions"];
    for (int a = 0; a < kActCount; ++a) {
        const Json& j = acts[kActionNames[a]];
        SpriteLook::Anim& an = L.anims[a];
        if (j.isArray()) { an.start = int(j[0].integer()); an.count = int(j[1].integer(1)); an.fps = f(j[2], 8); an.defined = true; }
        else if (j.isObject()) { an.start = int(j.getInt("start")); an.count = int(j.getInt("count", 1)); an.fps = f(j["fps"], 8); an.loop = j.getBool("loop", a != kActDie); an.defined = true; }
        if (a == kActDie) an.loop = false;
        an.count = std::max(1, an.count);
    }
    if (!L.anims[kActIdle].defined) L.anims[kActIdle] = {0, 1, 0, true, true};
    L.valid = true;
}

int Rts2DView::facingIndex(const SpriteLook& L, float3 facing, bool& flip) const {
    flip = false;
    const int N = L.facings;
    if (N <= 1) return 0;
    float sx = dot(facing, groundRight_), sy = dot(facing, groundFront_);   // screen right / down
    float a = std::atan2(sy, sx);
    int fi = int(std::lround(a / (2 * kPi / N)));
    fi = ((fi % N) + N) % N;
    if (!L.mirror) return fi;
    const int north = 3 * N / 4;
    int k = ((fi - north) % N + N) % N;
    if (k <= N / 2) return k;
    flip = true;
    int m = ((N / 2 - fi) % N + N) % N;
    return ((m - north) % N + N) % N;
}

void Rts2DView::beginFrame(const Camera& cam, double time, const Renderer3D& r, const MapGrid* grid, float levelHeight) {
    cam_ = cam;
    Basis b = basisOf(cam);
    camRight_ = b.right; camUp_ = b.up; camFwd_ = b.fwd; groundRight_ = b.gRight; groundFront_ = b.gFront;
    quality_ = r.shadowQuality();
    casterRight_ = casterRight(b.gRight, b.gFront, r.lighting.sunDir);
    surface_ = {grid, levelHeight, hasTiles()};
    time_ = time;
    ++frame_;
    batch_.begin();
    preparedGpuFrame_=false;
    preparedSprites_.clear();
    secondaryGeometryValid_ = false;
    emittingBatch_ = &batch_;
    replayingPrepared_ = false;
}

void Rts2DView::corners(const SpriteLook& L, float3 ground, float3 (&c)[4], float& key) const {
    Basis b{camRight_, camUp_, camFwd_, groundRight_, groundFront_};
    spriteCorners(L, b, ground, c, key);
}

float Rts2DView::groundAt(float x, float z) const {
    if (!surface_.grid || surface_.grid->w == 0) return 0;
    const MapGrid& g = *surface_.grid;
    if (!surface_.tiles) return terrain::heightAt(g, surface_.levelHeight, x, z);
    const size_t i = size_t(g.index(std::clamp(int(std::floor(x)), 0, g.w - 1), std::clamp(int(std::floor(z)), 0, g.h - 1)));
    return float(g.level[i]) * surface_.levelHeight + float(g.height[i]) / 16.0f;
}

void Rts2DView::decal(const TextureRef& tex, float4 uv, float3 o, float3 aU, float lenU, float3 aV, float lenV,
                      uint32_t color, uint32_t team, int layer, float key, uint32_t flags) {
    if (!tex.valid() || lenU <= 0 || lenV <= 0) return;
    float3 q[4] = {o, o + aU * lenU, o + aU * lenU + aV * lenV, o + aV * lenV};
    if (!surface_.grid) {   // no ground known: flat quad (as before)
        for (auto& p : q) p.y += 0.02f;
        emittingBatch_->quad(tex, q, uv, color, team, layer, key);
        return;
    }
    float minX = q[0].x, maxX = q[0].x, minZ = q[0].z, maxZ = q[0].z;
    for (auto& p : q) { minX = std::min(minX, p.x); maxX = std::max(maxX, p.x); minZ = std::min(minZ, p.z); maxZ = std::max(maxZ, p.z); }
    surfTris_.clear();
    surfaceTriangles(surface_, minX, minZ, maxX, maxZ, surfTris_);
    if (tex.sprite) {   // atlased sprite: its shape (trimmed content / mesh) on the ground
        decalShape(tex, uv, o, aU, lenU, aV, lenV, color, team, layer, key, flags);
        return;
    }
    auto vert = [&](float3 p) {
        const float3 d{p.x - o.x, 0, p.z - o.z};
        const float lu = dot(d, aU) / lenU, lv = dot(d, aV) / lenV;
        SpriteVertex v;
        v.pos = p;
        v.uv = {tex.u(uv.x + (uv.z - uv.x) * lu), tex.v(uv.y + (uv.w - uv.y) * lv)};
        v.color = color; v.team = team;
        v.rpos = {p.x, p.y, p.z, 0};
        return v;
    };
    if (surfTris_.size() >= 3) {   // one plane under the whole rect (flat ground, tiles): a single quad
        const float3 p0 = surfTris_[0], n = cross(surfTris_[1] - p0, surfTris_[2] - p0);
        bool planar = std::fabs(n.y) > 1e-6f;
        for (size_t i = 3; planar && i < surfTris_.size(); ++i) planar = std::fabs(dot(surfTris_[i] - p0, n)) <= 1e-5f * std::fabs(n.y);
        if (planar) {
            SpriteVertex v[4];
            for (int k = 0; k < 4; ++k) {
                float3 p = q[k];
                p.y = p0.y - (n.x * (p.x - p0.x) + n.z * (p.z - p0.z)) / n.y;
                v[k] = vert(p);
            }
            emittingBatch_->quadEx(tex.tex, v, layer, key, flags | kSpriteDecal);
            return;
        }
    }
    for (size_t i = 0; i + 2 < surfTris_.size(); i += 3) {
        const float3 tri[3] = {surfTris_[i], surfTris_[i + 1], surfTris_[i + 2]};
        float3 poly[8];
        const int n = clipToRect(tri, o, aU, lenU, aV, lenV, poly);
        for (int k = 1; k + 1 < n; ++k) {
            const SpriteVertex v0 = vert(poly[0]), v1 = vert(poly[k]), v2 = vert(poly[k + 1]);
            const SpriteVertex v[4] = {v0, v1, v2, v2};   // triangle = quad with a repeated corner
            emittingBatch_->quadEx(tex.tex, v, layer, key, flags | kSpriteDecal);
        }
    }
}

void Rts2DView::decalShape(const TextureRef& tex, float4 uv, float3 o, float3 aU, float lenU, float3 aV, float lenV,
                           uint32_t color, uint32_t team, int layer, float key, uint32_t flags) {
    SpriteShape sh;
    if (!spriteShape(tex, uv, sh)) return;
    auto at = [&](float2 ab) { return o + aU * (lenU * ab.x) + aV * (lenV * ab.y); };
    auto vert = [&](float3 p, float2 ab) {
        SpriteVertex v;
        v.pos = p; v.uv = sh.uv(ab); v.color = color; v.team = team; v.rpos = {p.x, p.y, p.z, 0};
        return v;
    };
    auto planeY = [](const float3& p0, const float3& n, float x, float z) { return p0.y - (n.x * (x - p0.x) + n.z * (z - p0.z)) / n.y; };
    SpriteVertex v[kMaxSpriteShape];
    if (surfTris_.size() >= 3) {   // one plane under the whole rect: the shape as one polygon
        const float3 p0 = surfTris_[0], n = cross(surfTris_[1] - p0, surfTris_[2] - p0);
        bool planar = std::fabs(n.y) > 1e-6f;
        for (size_t i = 3; planar && i < surfTris_.size(); ++i) planar = std::fabs(dot(surfTris_[i] - p0, n)) <= 1e-5f * std::fabs(n.y);
        if (planar) {
            for (int k = 0; k < sh.count; ++k) {
                float3 p = at(sh.ab[k]);
                p.y = planeY(p0, n, p.x, p.z);
                v[k] = vert(p, sh.ab[k]);
            }
            emittingBatch_->polygon(sh.tex, v, sh.count, layer, key, flags | kSpriteDecal);
            return;
        }
    }
    // uneven ground: every surface triangle cut to the rect, then to the shape
    for (size_t i = 0; i + 2 < surfTris_.size(); i += 3) {
        const float3 tri[3] = {surfTris_[i], surfTris_[i + 1], surfTris_[i + 2]};
        const float3 n = cross(tri[1] - tri[0], tri[2] - tri[0]);
        if (std::fabs(n.y) <= 1e-6f) continue;
        float3 poly[8];
        const int np = clipToRect(tri, o, aU, lenU, aV, lenV, poly);
        if (np < 3) continue;
        float2 ab[8], cut[kMaxSpriteShape];
        for (int k = 0; k < np; ++k) {
            const float3 d{poly[k].x - o.x, 0, poly[k].z - o.z};
            ab[k] = {dot(d, aU) / lenU, dot(d, aV) / lenV};
        }
        const int nc = clipConvex(ab, np, sh.ab, sh.count, cut);
        for (int k = 0; k < nc; ++k) {
            float3 p = at(cut[k]);
            p.y = planeY(tri[0], n, p.x, p.z);
            v[k] = vert(p, cut[k]);
        }
        emittingBatch_->polygon(sh.tex, v, nc, layer, key, flags | kSpriteDecal);
    }
}

void Rts2DView::emit(const SpriteLook& L, float3 ground, float3 facing, int act, double t0, uint32_t team, uint32_t tint, bool corpse, float fade, const SpriteLook* sourceLook,float hp) {
    if (!replayingPrepared_)
        preparedSprites_.push_back({sourceLook, L.width, L.height, ground, facing, act, t0, team, tint, corpse, fade, hp, L.deformation,L.meshFrame});
    const SpriteLook::Anim& an = L.anims[act];
    int k = an.fps > 0 ? int(std::floor((time_ - t0) * an.fps)) : 0;
    k = an.loop ? ((k % an.count) + an.count) % an.count : std::clamp(k, 0, an.count - 1);
    bool flip;
    int row = facingIndex(L, facing, flip);
    if(L.meshFrame)flip=false; // the physical frame already rotates the control points
    const float fw = float(L.frameW) / float(L.tex.width), fh = float(L.frameH) / float(L.tex.height);
    float u0 = float(an.start + k) * fw, v0 = float(row) * fh;
    float4 uv{u0, v0, u0 + fw, v0 + fh};
    if (flip) std::swap(uv.x, uv.z);
    float3 c[4];
    float key;
    corners(L, ground, c, key);
    if (fade < 1) tint = (tint & 0x00ffffffu) | (uint32_t(float(tint >> 24) * std::max(0.0f, fade)) << 24);
    int layer = corpse ? 1 : L.mode == SpriteLook::Ground ? 1 : L.lift > 0 ? 3 : 2;
    const uint32_t litFlag = L.shadow.lit ? uint32_t(kSpriteLit) : 0u;
    const ShadowDraw sd = shadowDrawFor(L.shadow.mode, quality_, L.structure);
    if (L.mode == SpriteLook::Ground && L.rotate && L.facings <= 1 && (facing.x != 0 || facing.z != 0)) {
        // the image's top edge points where the object faces; its right edge is the object's right on screen
        const float fl = std::sqrt(facing.x * facing.x + facing.z * facing.z);
        const float3 aV{-facing.x / fl, 0, -facing.z / fl}, aU{-facing.z / fl, 0, facing.x / fl};
        float3 o = ground - aU * (L.anchorX * L.width) - aV * (L.anchorY * L.height);
        o.y += 0.02f;
        decal(L.tex, uv, o, aU, L.width, aV, L.height, tint, team, layer, key, litFlag);
    } else if (L.mode == SpriteLook::Ground) {
        decal(L.tex, uv, c[0], groundRight_, L.width, groundFront_, L.height, tint, team, layer, key, litFlag);
    } else {
        // upright caster quad: foot on the ground, facing the camera yaw (turned to the sun if needed);
        // also the receive points of the drawn sprite (same uv per corner)
        const float3 up{0, 1, 0};
        const float offR = L.shadow.offsetRight + L.offsetRight;
        const float offF = L.shadow.offsetFront + L.offsetFront;
        const float hc = L.shadow.castHeight;
        // the caster stands on the lowest ground under its foot line: the sprite is placed at the
        // height of the object centre, and a foot hovering over lower ground would detach the shadow
        auto casterAt = [&](float front, float3 (&q)[4]) {
            float3 base = ground + groundRight_ * offR + groundFront_ * front;
            const float3 l = base - casterRight_ * (L.anchorX * L.width), r = l + casterRight_ * L.width;
            base.y = std::min({ground.y, groundAt(l.x, l.z), groundAt(base.x, base.z), groundAt(r.x, r.z)}) + L.lift;
            const float3 tl = base - casterRight_ * (L.anchorX * L.width) + up * (L.anchorY * hc);
            q[0] = tl; q[1] = tl + casterRight_ * L.width; q[2] = q[1] - up * hc; q[3] = tl - up * hc;
        };
        // buildings: the soft-shadow filter fades the shadow in over ~its radius from the foot line,
        // which a flat drawing (unlike a 3D box) doesn't hide - set the front caster back a little so
        // the fade lies under the drawing and the shadow meets its foot
        const float lead = L.shadow.castDepth > 0 ? -0.25f : 0.0f;
        float3 cc[4];
        if(L.meshFrame)std::copy_n(c,4,cc);else casterAt(offF + lead, cc);
        // the drawn shape: the whole frame, or an atlased frame's trimmed content / mesh (spriteShape)
        SpriteShape sh;
        if (!spriteShape(L.tex, uv, sh)) sh.count = 0;
        const bool casts=sd.cast && fade>=1 && quality_!=ShadowQuality::Off;
        float3 back[4];
        if(casts && L.shadow.castDepth>0){if(L.meshFrame)std::copy_n(c,4,back);else casterAt(offF+lead-L.shadow.castDepth,back);}
        const auto submit=[&](const float2* src,const float2* dst,int count){
            if(count<3)return;
            SpriteVertex v[kMaxSpriteShape];
            float3 cp[kMaxSpriteShape];
            float2 st[kMaxSpriteShape];
            for(int i=0;i<count;++i){
                const auto rp=bilinear(cc,dst[i]);
                st[i]=sh.uv(src[i]);
                v[i]={bilinear(c,dst[i]),st[i],tint,team,{rp.x,rp.y,rp.z,0.15f}};
                cp[i]=rp;
            }
            emittingBatch_->polygon(sh.tex,v,count,layer,key,litFlag);
            if(!casts)return;
            emittingBatch_->casterPolygon(sh.tex,cp,st,count);
            if(L.shadow.castDepth>0){
                for(int i=0;i<count;++i)cp[i]=bilinear(back,dst[i]);
                emittingBatch_->casterPolygon(sh.tex,cp,st,count);
            }
        };
        const float amount=L.deformation?L.deformation->amount(hp):0.f;
        if(!amount||sh.count<3){
            submit(sh.ab,sh.ab,sh.count);
        }else{
            // Clip in source space before displacing. Interpolate the same
            // three offsets for every cut edge, including rotated atlas frames.
            const auto& mesh=*L.deformation;
            if(!L.tex.sprite){
                // One existing batch quad per cell. Its 0–2 diagonal matches the
                // preview triangles. No repeated clipping for full frames.
                for(int y=0;y<mesh.rows;++y)for(int x=0;x<mesh.columns;++x){
                    const int a=y*(mesh.columns+1)+x;
                    const int ids[]={a,a+1,a+mesh.columns+2,a+mesh.columns+1};
                    float2 src[4],dst[4];
                    for(int i=0;i<4;++i){
                        const auto& p=mesh.points[ids[i]];
                        src[i]={flip?1-p.uv.x:p.uv.x,p.uv.y};
                        dst[i]={src[i].x+amount*(flip?-p.offset.x:p.offset.x),src[i].y+amount*p.offset.y};
                    }
                    submit(src,dst,4);
                }
            }else mesh.triangles([&](int a,int b,int d){
                const int ids[]={a,b,d};
                float2 tri[3],delta[3];
                for(int i=0;i<3;++i){
                    const auto& p=mesh.points[ids[i]];
                    tri[i]={flip?1-p.uv.x:p.uv.x,p.uv.y};
                    delta[i]={flip?-p.offset.x:p.offset.x,p.offset.y};
                }
                float2 clipped[kMaxSpriteShape],dst[kMaxSpriteShape];
                const int n=clipConvex(tri,3,sh.ab,sh.count,clipped);
                if(n<3)return;
                const auto* src=clipped;
                for(int i=0;i<n;++i){
                    const float u=(src[i].x-tri[0].x)*mesh.columns*(flip?-1.f:1.f);
                    const float v=(src[i].y-tri[0].y)*mesh.rows;
                    const float w1=b==a+1?u-v:u;
                    const float w2=b==a+1?v:v-u;
                    const float w0=1-w1-w2;
                    dst[i]={src[i].x+amount*(w0*delta[0].x+w1*delta[1].x+w2*delta[2].x),
                            src[i].y+amount*(w0*delta[0].y+w1*delta[1].y+w2*delta[2].y)};
                }
                submit(src,dst,n);
            });
        }
    }
    if (L.shadow.mode != SpriteShadowMode::None && !corpse) {
        // blob + the contact darkening the lighting system gives 3D objects (GameLights: its flat
        // decal is skipped for sprites), folded into one projected decal
        const float contact = L.structure ? (quality_ == ShadowQuality::Off ? 0.45f : 0.3f)
                                          : (quality_ == ShadowQuality::Off ? 0.5f : quality_ == ShadowQuality::Low ? 0.38f : 0.2f);
        const float w = L.shadow.blobW, h = L.shadow.blobH;
        const float3 o = ground - groundRight_ * (w * 0.5f) - groundFront_ * (h * 0.5f);
        const float a = std::clamp(1.0f - (1.0f - L.shadow.blobAlpha * sd.blobK) * (1.0f - contact), 0.0f, 1.0f);
        decal(shadowTex_, {0, 0, 1, 1}, o, groundRight_, w, groundFront_, h, rgba(0, 0, 0, uint8_t(a * 255)), 0, 0, key, 0);
    }
}

void Rts2DView::addObject(const SceneObject& o, float groundY, const EntityFxValues* fx, const std::shared_ptr<const SpriteDeformation>* overrideMesh) {
    struct Acc {   // AIVERSE_SPRITE_STATS
        double& ms; std::chrono::steady_clock::time_point t;
        ~Acc() { ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(); }
    } acc{cpuMs_, std::chrono::steady_clock::now()};
    if (!hasSprite(o.modelType())) return;
    const SpriteLook& L = looks_[o.modelType()];
    const float3 ground{o.pos.x, groundY, o.pos.z};
    if (o.entity.valid()) seen_.put(o.entity.packed(), {o.modelType(), o.colorOwner(), ground, o.facing, o.visible, frame_});
    if (!o.visible) return;
    float4 tc = GameView::playerColor(o.colorOwner());
    uint32_t team = L.team ? rgbaf({tc.x, tc.y, tc.z, 1}) : 0;
    uint32_t tint = rgba(255, 255, 255);
    int act = o.action < kActCount ? int(o.action) : int(kActIdle);
    if (o.build < 1.0f) {
        act = kActBuild;
        if (!L.anims[kActBuild].defined) tint = rgba(200, 200, 200, uint8_t(120 + 135 * std::clamp(o.build, 0.0f, 1.0f)));
    }
    if (!L.anims[act].defined) act = act == kActWork && L.anims[kActAttack].defined ? kActAttack : kActIdle;
    double t0 = act == kActBuild && L.anims[kActBuild].defined && !L.anims[kActBuild].loop
                    ? time_ - double(std::clamp(o.build, 0.0f, 1.0f)) * L.anims[kActBuild].count / std::max(0.01f, L.anims[kActBuild].fps)
                    : -double(o.entity.index % 97) * 0.37;   // desynchronise identical units
    if(o.parented&&rules_&&dynamicDeformationMesh(rules_->types[o.modelType()].view["sprite"]["deformation"])){
        SpriteLook custom=L;
        custom.meshFrame=o.parentFrame;
        if(overrideMesh)custom.deformation=*overrideMesh;
        const float alpha=std::clamp(o.fade,0.f,1.f)*(fx?std::clamp(fx->opacity(),0.f,1.f):1.f);
        if(alpha>0)emit(custom,o.pos,o.facing,act,t0,team,tint,false,alpha,&L,o.hp);
        return;
    }
    if(overrideMesh&&L.mode!=SpriteLook::Ground){
        SpriteLook custom=L;
        custom.deformation=*overrideMesh;
        if(fx){custom.width*=fx->scale(0);custom.height*=fx->scale(1);}
        const float alpha=std::clamp(o.fade,0.f,1.f)*(fx?std::clamp(fx->opacity(),0.f,1.f):1.f);
        if(alpha>0&&custom.width>0&&custom.height>0)
            emit(custom,ground,o.facing,act,t0,team,tint,false,alpha,&L,o.hp);
        return;
    }
    if (fx) {   // view.entity_fx: width (x) / height (y) scale, opacity
        const float a = std::clamp(fx->opacity(), 0.0f, 1.0f) * std::clamp(o.fade, 0.0f, 1.0f);
        if (a <= 0 || fx->scale(0) <= 0 || fx->scale(1) <= 0) return;
        if (fx->scale(0) != 1 || fx->scale(1) != 1) {
            SpriteLook S = L;
            S.width *= fx->scale(0); S.height *= fx->scale(1);
            emit(S, ground, o.facing, act, t0, team, tint, false, a, &L,o.hp);
            return;
        }
        emit(L, ground, o.facing, act, t0, team, tint, false, a, &L,o.hp);
        return;
    }
    emit(L, ground, o.facing, act, t0, team, tint, false, std::clamp(o.fade, 0.0f, 1.0f), &L,o.hp);   // route end fade
}

void Rts2DView::endFrame(const MapGrid&) {
    seen_.expire(frame_, [&](const SpriteHistory::Sample& s) {
        if (s.visible && hasSprite(s.type) && looks_[s.type].anims[kActDie].defined) corpses_.push_back({s.type, s.owner, s.pos, s.facing, time_});
    });
    for (auto it = corpses_.begin(); it != corpses_.end();) {
        const SpriteLook& L = looks_[it->type];
        const auto& an = L.anims[kActDie];
        double len = an.count / std::max(0.01, double(an.fps)), age = time_ - it->start;
        if (age > len + L.corpseTime + 1.0) { it = corpses_.erase(it); continue; }
        float fade = age < len + L.corpseTime ? 1.0f : float(1.0 - (age - len - L.corpseTime));
        float4 tc = GameView::playerColor(it->owner);
        emit(L, it->pos, it->facing, kActDie, it->start, L.team ? rgbaf({tc.x, tc.y, tc.z, 1}) : 0, rgba(255, 255, 255), true, fade, &L,0.f);
        ++it;
    }
    if (corpses_.size() > 256) corpses_.erase(corpses_.begin(), corpses_.begin() + 64);
}

// Light at which a lit sprite shows its painted colours: flat ground under the default day sun
// (Renderer3D's Lighting defaults), so presets / night / dusk tint sprites like the terrain.
static float3 referenceLight() {
    const Lighting d;
    const float3 L = normalize(d.sunDir);
    const float3 sky{d.skyColor.x * d.skyColor.x, d.skyColor.y * d.skyColor.y, d.skyColor.z * d.skyColor.z};
    const float3 sun{d.sunColor.x * d.sunColor.x, d.sunColor.y * d.sunColor.y, d.sunColor.z * d.sunColor.z};
    return sky + sun * (d.sunIntensity * std::max(L.y, 0.0f));
}

void Rts2DView::submit(Renderer3D& r, const MapGrid& grid, float lh) {
    if (!ready_) return;
    if(preparingFrame_) {
        refreshTiles(*resourceDevice_,grid,lh);
        batch_.prepareFrameUploads(*resourceDevice_);
        preparedGpuFrame_=true;
    }
    const bool prepared=preparedGpuFrame_;
    // AIVERSE_SPRITE_STATS=1: quads / shadow casters / CPU time of the sprite queueing, every 60 frames
    static const bool printStats = std::getenv("AIVERSE_SPRITE_STATS") != nullptr;
    if (printStats && frame_ % 60 == 0) {
        std::fprintf(stderr, "[sprites] quads %zu casters %zu cpu %.2f ms/frame\n", batch_.size(), batch_.casterCount(), cpuMs_ / 60.0);
        cpuMs_ = 0;
    }
    if (batch_.casterCount() > 0 && r.shadowQuality() != ShadowQuality::Off)
        r.drawCustomShadow([this, &r](gfx::Device& dev) { batch_.flushCasters(dev, r.lightViewProj()); });
    // A 2D owner exists even in a wholly 3D game. Do not enqueue an
    // opaque callback for an absent tile surface: it is not geometry and
    // would falsely invalidate complete-scene Hybrid AO coverage.
    // Keep a pending tile refresh or an existing mesh on the normal path.
    const bool tileSurface=hasTiles()||tileMesh_.vb.valid();
    // Real sprite/tile geometry has no certified triangle/alpha AO provider
    // yet, including corpse sprites after the last live sprite despawns.
    if(tileSurface||batch_.size()!=0)r.rejectAutomaticOpaqueAoSource();
    // tile ground precedes open water.
    if(tileSurface)r.drawCustomOpaque([this, &r, &grid, lh, prepared](gfx::Device& dev) {
        if(!prepared)refreshTiles(dev, grid, lh);
        r.lights.bind(2,1);
        SpriteLighting lighting;
        lighting.bind=[&r]{ r.bindLitFrame(); };
        lighting.ref=referenceLight();
        lighting.receiveShadows=r.shadowQuality()>=ShadowQuality::Medium;
        if (tileMesh_.vb.valid() && atlas_.valid()) batch_.drawMesh(dev, tileMesh_, atlas_.tex, r.viewProj(), defaults_.lit ? &lighting : nullptr);
    });
    if(batch_.size()!=0)r.drawCustom([this, &r, &grid, lh, prepared](gfx::Device& dev) {
        if(!prepared)refreshTiles(dev, grid, lh);
        r.lights.bind(2, 1);   // unlit sprites: day/night tint + light map (lighting agent); the lit path rebinds its frame
        SpriteLighting lighting;
        lighting.bind = [&r] { r.bindLitFrame(); };
        lighting.ref = referenceLight();
        // receiving sun shadows costs a PCF lookup per sprite pixel: Medium and up
        lighting.receiveShadows = r.shadowQuality() >= ShadowQuality::Medium;

        batch_.flush(dev, r.viewProj(), &lighting);
    });
}

// LENS: re-encode the current sprite batch for another camera.
// This is a render-only path: no animated sprite state, corpse transitions,
// terrain tile rebuilds or visibility updates run a second time.
void Rts2DView::submitPrepared(Renderer3D& r) {
    if(!ready_)return;
    // Rebuild draw-only quads for this camera. No ECS state, corpse lifetime,
    // animation clocks or producer callbacks are modified.
    const Basis b=basisOf(r.camera());
    const float3 casterAxis=casterRight(b.gRight,b.gFront,r.lighting.sunDir);
    const auto equal3=[](float3 a,float3 b) {
        return a.x==b.x && a.y==b.y && a.z==b.z;
    };
    const bool reusable=secondaryGeometryValid_ &&
        secondaryQuality_==r.shadowQuality() &&
        equal3(secondaryRight_,b.right) && equal3(secondaryUp_,b.up) &&
        equal3(secondaryFwd_,b.fwd) &&
        equal3(secondaryGroundRight_,b.gRight) &&
        equal3(secondaryGroundFront_,b.gFront) &&
        equal3(secondaryCasterRight_,casterAxis);
    if (!reusable) {
        secondaryBatch_.begin();
        const auto previousCam=cam_;
        const auto previousRight=camRight_,previousUp=camUp_,previousFwd=camFwd_;
        const auto previousGroundRight=groundRight_,previousGroundFront=groundFront_;
        const auto previousCasterRight=casterRight_;
        const auto previousQuality=quality_;
        // Restore primary camera state even if sprite geometry allocation or
        // a texture/atlas callback throws. The temporary state is never
        // allowed to leak into a subsequent primary or secondary view.
        struct RestoreCamera {
            Rts2DView& self;
            Camera cam;
            float3 right, up, fwd, groundRight, groundFront, casterRight;
            ShadowQuality quality;
            ~RestoreCamera() noexcept {
                self.emittingBatch_=&self.batch_;
                self.replayingPrepared_=false;
                self.cam_=cam;
                self.camRight_=right; self.camUp_=up; self.camFwd_=fwd;
                self.groundRight_=groundRight; self.groundFront_=groundFront;
                self.casterRight_=casterRight; self.quality_=quality;
            }
        } restore{*this,previousCam,previousRight,previousUp,previousFwd,
                  previousGroundRight,previousGroundFront,previousCasterRight,previousQuality};
        cam_=r.camera();
        // Use the already computed basis from this secondary camera.
        camRight_=b.right; camUp_=b.up; camFwd_=b.fwd;
        groundRight_=b.gRight; groundFront_=b.gFront;
        casterRight_=casterAxis;
        quality_=r.shadowQuality();
        replayingPrepared_=true;
        emittingBatch_=&secondaryBatch_;
        for(const auto& packet:preparedSprites_) {
            if(!packet.look)continue;
            if(!packet.meshFrame&&packet.width==packet.look->width && packet.height==packet.look->height && packet.deformation==packet.look->deformation) {
                emit(*packet.look,packet.ground,packet.facing,packet.action,
                     packet.startTime,packet.team,packet.tint,packet.corpse,packet.fade,packet.look,packet.hp);
            } else {
                // Keep the exact immutable override sampled for the primary camera.
                // Construct this inexpensive temporary only when necessary.
                SpriteLook scaled=*packet.look;
                scaled.meshFrame=packet.meshFrame;
                scaled.deformation=packet.deformation;
                scaled.width=packet.width;
                scaled.height=packet.height;
                emit(scaled,packet.ground,packet.facing,packet.action,
                     packet.startTime,packet.team,packet.tint,packet.corpse,packet.fade,packet.look,packet.hp);
            }
        }
        // Primary state is restored by RestoreCamera at scope exit.
        secondaryRight_=b.right; secondaryUp_=b.up; secondaryFwd_=b.fwd;
        secondaryGroundRight_=b.gRight; secondaryGroundFront_=b.gFront;
        secondaryCasterRight_=casterAxis; secondaryQuality_=r.shadowQuality();
        secondaryGeometryValid_=true;
    }
    if(secondaryBatch_.casterCount()>0 && r.shadowQuality()!=ShadowQuality::Off)
        r.drawCustomShadow([this,&r](gfx::Device& dev) {
            secondaryBatch_.flushCasters(dev,r.lightViewProj());
        });
    const bool tileSurface=hasTiles()||tileMesh_.vb.valid();
    if(tileSurface||secondaryBatch_.size()!=0)r.rejectAutomaticOpaqueAoSource();
    if(tileSurface)r.drawCustomOpaque([this,&r](gfx::Device& dev) {
        r.lights.bind(2,1);
        SpriteLighting light;
        light.bind=[&r]{r.bindLitFrame();};
        light.ref=referenceLight();
        light.receiveShadows=r.shadowQuality()>=ShadowQuality::Medium;
        if(tileMesh_.vb.valid()&&atlas_.valid())
            batch_.drawMesh(dev,tileMesh_,atlas_.tex,r.viewProj(),
                            defaults_.lit?&light:nullptr);
    });
    if(secondaryBatch_.size()!=0)r.drawCustom([this,&r](gfx::Device& dev) {
        r.lights.bind(2,1);
        SpriteLighting light;
        light.bind=[&r]{r.bindLitFrame();};
        light.ref=referenceLight();
        light.receiveShadows=r.shadowQuality()>=ShadowQuality::Medium;
        secondaryBatch_.flush(dev,r.viewProj(),&light);
    });
}

float3 Rts2DView::barPoint(const SceneObject& o, float groundY) const {
    const SpriteLook& L = looks_[o.modelType()];
    float3 c[4];
    float key;
    corners(L, {o.pos.x, groundY, o.pos.z}, c, key);
    return (c[0] + c[1]) * 0.5f;
}

bool Rts2DView::hit(const Camera& cam, const SceneObject& o, float groundY, float sx, float sy, float w, float h) const {
    if (!hasSprite(o.modelType())) return false;
    const SpriteLook& L = looks_[o.modelType()];
    float3 c[4];
    float key;
    if(o.parented&&rules_&&dynamicDeformationMesh(rules_->types[o.modelType()].view["sprite"]["deformation"])){
        SpriteLook custom=L;
        custom.meshFrame=o.parentFrame;
        spriteCorners(custom,basisOf(cam),o.pos,c,key);
    }else spriteCorners(L, basisOf(cam), {o.pos.x, groundY, o.pos.z}, c, key);
    float2 s[4];
    for (int i = 0; i < 4; ++i) if (!cam.worldToScreen(c[i], w, h, s[i])) return false;
    // A non-folding grid is fully described by its perimeter for point picking.
    if(L.mode!=SpriteLook::Ground&&rules_&&
       rules_->types[o.modelType()].view["sprite"]["deformation"].getBool("collision",true)){
        const auto mesh=o.deformation?bakeSpriteOverride(*o.deformation):L.deformation;
        if(mesh){
            bool flip=false;
            if(!o.parented||!dynamicDeformationMesh(rules_->types[o.modelType()].view["sprite"]["deformation"]))
                facingIndex(L,o.facing,flip);
            const float amount=mesh->amount(o.hp);
            auto project=[&](int i,int j,float2& out){
                const auto& p=mesh->points[size_t(j*(mesh->columns+1)+i)];
                const float u=p.uv.x+p.offset.x*amount;
                return cam.worldToScreen(bilinear(c,{flip?1-u:u,p.uv.y+p.offset.y*amount}),w,h,out);
            };
            float2 last;
            if(!project(0,0,last))return false;
            bool inside=false;
            auto edge=[&](int i,int j){
                float2 next;
                if(!project(i,j,next))return false;
                if((last.y>sy)!=(next.y>sy)&&sx<last.x+(sy-last.y)*(next.x-last.x)/(next.y-last.y))
                    inside=!inside;
                last=next;return true;
            };
            for(int i=1;i<=mesh->columns;++i)if(!edge(i,0))return false;
            for(int j=1;j<=mesh->rows;++j)if(!edge(mesh->columns,j))return false;
            for(int i=mesh->columns-1;i>=0;--i)if(!edge(i,mesh->rows))return false;
            for(int j=mesh->rows-1;j>=0;--j)if(!edge(0,j))return false;
            return inside;
        }
    }
    // the drawn frame has transparent margins: accept the inner 70%
    float2 m{(s[0].x + s[2].x) * 0.5f, (s[0].y + s[2].y) * 0.5f};
    for (auto& p : s) p = {m.x + (p.x - m.x) * 0.7f, m.y + (p.y - m.y) * 0.7f};
    bool pos = false, neg = false;
    for (int i = 0; i < 4; ++i) {
        float2 a = s[i], b = s[(i + 1) % 4];
        float cr = (b.x - a.x) * (sy - a.y) - (b.y - a.y) * (sx - a.x);
        pos |= cr > 0; neg |= cr < 0;
    }
    return !(pos && neg);
}

} // namespace aiverse::game
