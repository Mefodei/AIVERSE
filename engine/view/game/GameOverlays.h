// Overlay system of the unit view: data-driven helper elements on screen and in the world (build grids,
// range rings, rally lines, damage numbers, bars, HUD labels...). Definitions come from
// GameOverlayData (rules.json / game.json "overlays" + the built-in defaults); this class evaluates
// their conditions against the scene, the read-only simulation and the input state the client gives
// (OverlayContext), and draws them:
//   world pass (GameView::draw)          hairlines / flat fills through Renderer3D, textured, additive and
//                                       always-on-top geometry through a small batched renderer of its
//                                       own (GameOverlayShaders.h, GLSL + MSL)
//   screen pass (GameView::drawOverlays) text, bars, screen-space shapes through the ImGui draw list
//   minimap marks                       minimapMarks(), rasterized by the client's minimap
// Presentation only: never writes into the simulation. Per-frame buffers are reused (no allocations in
// the hot loops once they have grown). Quality tiers cap the work of game overlays on weak GPUs
// (built-in overlays are never capped, so games without the block look exactly as before).
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <utility>
#include "../../render/Renderer3D.h"
#include "../../render/NativePresentationRetirement.h"
#include "../../render/TextureCache.h"
#include "../../sim/Simulation.h"
#include "engine/nav/MapGrid.h"
#include "GameOverlayData.h"
#include "ViewCanvas.h"

namespace aiverse::game {

struct GameScene;
struct SceneObject;
class GameView;

struct OverlayPing { render::float3 pos; uint8_t player = 0; };

// Input state of the local player for one frame (client / editor fill it before drawing).
struct OverlayContext {
    Simulation* sim = nullptr;            // live match, read only (null: editor scene, previews)
    uint8_t player = 0;                   // local player slot (0: spectator / editor)
    bool hasCursor = false;
    render::float3 cursor;                // cursor on the ground (world)
    int placeType = -1;                   // structure being placed (-1: not placing)
    render::float3 placeAt;               // its snapped centre
    bool placeOk = true;                  // placement valid there
    const bool* keys = nullptr;           // held keys, indexed by platform::Key
    int keyCount = 0;
    const char* mode = "normal";          // client input mode: normal, attack, patrol, place, rally, ability, claim
    bool paused = false, over = false;
    const std::vector<OverlayPing>* pings = nullptr;     // pings that happened this frame
    const std::vector<SimEvent>* orders = nullptr;   // local orders submitted since the preceding frame
    const Json* areas = nullptr;          // map "areas" (name -> [x, z, w, h]) when there is no live match
    const std::vector<std::string>* preview = nullptr;   // editor: overlay ids drawn regardless of `when`
};

struct OverlayMinimapMark { float x = 0, z = 0, radius = 1; uint32_t rgba = 0; bool ring = true; };

enum class OverlayQuality : uint8_t { Low, Medium, High };

class GameOverlays {
public:
    class PreparedFrame;
    // Capture before drawWorld; discard pending renderer queues before rollback.
    // Candidate CPU state and a replacement VB publish only at commit.
    std::shared_ptr<PreparedFrame> beginFramePreparation();
    void commitFramePreparation(const std::shared_ptr<PreparedFrame>&) noexcept;
    // Definitions (no GPU: tests and tools evaluate overlays without a device).
    void init(const Rules& rules, const Json& rulesOverlays, const Json& gameOverlays, const std::string& contentBase);
    // Publish a CPU-prepared overlay definition snapshot without reparsing it
    // after the view has begun replacing live GPU presentation resources.
    void initPrepared(const Rules& rules, OverlaySet prepared, const std::string& contentBase);
    // Stage all icon textures, shader, pipelines and fallback white texture
    // before publication. Failure leaves the previous GPU owner intact.
    void initGpu(gfx::Device& dev);
    bool shutdownAfterGpuIdle(gfx::Device& dev);
    // Pre-render frame boundary only, after previous overlay draws submitted.
    bool collectRetiredGpuResources(gfx::Device& dev) {
        return retiredBuffers_.collect(dev);
    }
    size_t pendingGpuRetirements() const noexcept {
        return retiredBuffers_.pending();
    }
    // Caller has already established a full GPU idle barrier.
    void shutdown(gfx::Device& dev);
    bool gpuReady() const noexcept {
        if(!dev_ || !shader_.valid() || !white_.valid())return false;
        for(const auto& pipe:pipes_)if(!pipe.valid())return false;
        return true;
    }
    void setContext(const OverlayContext& c) { ctx_ = c; }
    const OverlayContext& context() const { return ctx_; }
    // Default: from the renderer's material quality (AIVERSE_OVERLAYS=low|medium|high overrides).
    void setQuality(OverlayQuality q) { quality_ = q; qualityForced_ = true; }
    OverlayQuality quality() const { return quality_; }
    render::GpuOwnedMemoryStats ownedGpuMemoryStats() const {
        if (!dev_) return {};
        render::GpuOwnedMemoryCounter c(*dev_);
        c.buffer(vb_);c.texture(white_);
        const auto own=c.stats(), cache=textures_.ownedGpuMemoryStats();
        render::GpuOwnedMemoryStats total=own;
        total.textureKnownBytes=render::GpuOwnedMemoryCounter::saturatingAdd(own.textureKnownBytes,cache.textureKnownBytes);
        total.bufferKnownBytes=render::GpuOwnedMemoryCounter::saturatingAdd(own.bufferKnownBytes,cache.bufferKnownBytes);
        total.textures+=cache.textures;total.buffers+=cache.buffers;
        total.unknownTextures+=cache.unknownTextures;total.unknownBuffers+=cache.unknownBuffers;
        total.multiVersionBuffers+=cache.multiVersionBuffers;
        return total;
    }
    const OverlaySet& set() const { return set_; }
    // Mesh outlines follow the built-in "selection" / "hover" overlays: a game that disables one loses its outline too.
    bool outlineSelected() const { return outlineSelected_; }
    bool outlineHovered() const { return outlineHovered_; }
    const std::vector<OverlayMinimapMark>& minimapMarks() const { return marks_; }

    struct PlanPrimitive {
        render::float3 a, b, c;
        uint32_t color;
        bool triangle;
    };
    // Capture the ground pass of a private CPU preview using the same shape emitter as drawWorld.
    std::vector<PlanPrimitive> groundPlan(const GameScene&, const MapGrid&, double time, Json* screen = nullptr);
    void drawWorld(render::Renderer3D& r, const GameScene& s, double time, const std::vector<uint8_t>* vision, const MapGrid& grid, const GameView& view);
    void drawScreen(const render::Camera& cam, const GameScene& s, float w, float h, float ox, float oy, void* drawList, const GameView& view);
    // view.draw batches of the view scripts (window points), in layer order; textures through this TextureCache.
    void drawCanvas(const std::vector<ViewDrawBatch>& batches, float ox, float oy, void* drawList);

    // ---- evaluation (drawWorld calls prepare; tests call it directly)
    void prepare(const GameScene& s, double time, const std::vector<uint8_t>* vision, const MapGrid& grid, float zoom);
    bool test(const OvCondition& c, const SceneObject* o) const;   // o: anchored entity (null: global scope)
    bool matches(const OvFilter& f, const SceneObject& o) const;
    bool cellTest(OvPred p, int x, int y) const;
    uint8_t relation(uint8_t owner) const;                          // OvRelation of an owner slot
    uint32_t entityFlags(const SceneObject& o) const;
    size_t popupCount() const { return popups_.size(); }

private:
    std::vector<PlanPrimitive>* plan_ = nullptr;
    void appendPlan(PlanPrimitive primitive);
    struct Inst {
        render::float3 pos;              // world point (y = ground)
        int obj = -1;                    // scene object index
        uint16_t type = kNoType;
        uint8_t owner = 0;
        bool ok = true;                  // ghost: placement valid
        float alpha = 1, age = 0;        // fade; event popups: seconds alive
        int popup = -1;
        uint32_t pathBegin = 0, pathCount = 0;
        bool hasTo = false;
        render::float3 to;
        float rect[4] = {0, 0, 0, 0};    // area anchors
        float sx = 0, sy = 0;            // screen anchors (points)
    };
    struct Popup {
        uint16_t def = 0;
        render::float3 pos;
        double born = 0;
        int64_t value = 0;
        float amount = 0;
        int16_t res = -1;
        uint8_t owner = 0, player = 0;
        uint16_t type = kNoType, kind = 0;
        bool critical = false;
        std::vector<std::pair<uint16_t, Real>> bounty;
        float jx = 0, jz = 0;
    };
    struct DefState { double since = -1, lastTrue = -1; bool on = false; };
    struct BatchVertex { render::float3 pos; float u, v; uint32_t rgba; };
    struct Bucket { gfx::TextureHandle tex; uint8_t pipe = 0; std::vector<BatchVertex> verts; };

    // GameOverlays.cpp
    void processEvents(const GameScene& s);
    void spawnPreviewPopups();
    bool gather(const OverlayDef& d, size_t di, bool screenPass);
    bool defVisible(const OverlayDef& d, size_t di, bool cond, float& alpha);
    bool previewed(const OverlayDef& d) const;
    float radiusFor(const OverlayDef& d, const Inst& in) const;
    render::float4 colorFor(const OverlayDef& d, const Inst& in, int pred) const;
    float animAlpha(const OverlayDef& d, const Inst& in) const;
    float valueOf(const OverlayDef& d, const SceneObject& o) const;
    const std::string& format(const OverlayDef& d, const Inst& in);
    size_t instCap(const OverlayDef& d) const;
    size_t cellCap(const OverlayDef& d) const;
    bool resolveTo(const OverlayDef& d, const Inst& in, render::float3& out) const;
    // GameOverlaysDraw.cpp: world geometry
    void emit(const OverlayDef& d, size_t di, const Inst& in, Json* icons = nullptr);
    float groundY(const OverlayDef& d, float x, float z, float anchorGround) const;
    void seg(const OverlayDef& d, render::float3 a, render::float3 b, uint32_t col);
    void tri(const OverlayDef& d, render::float3 a, render::float3 b, render::float3 c, uint32_t col, gfx::TextureHandle tex = {},
             const float* uv = nullptr);
    void polyline(const OverlayDef& d, const render::float3* pts, size_t n, bool closed, uint32_t col, float anchorGround, bool follow);
    void ring(const OverlayDef& d, const Inst& in, float radius, uint32_t col, uint32_t fill);
    void rectShape(const OverlayDef& d, const Inst& in, float x0, float z0, float x1, float z1, uint32_t col, uint32_t fill);
    void grid(const OverlayDef& d, const Inst& in);
    void cells(const OverlayDef& d, const Inst& in);
    void icon(const OverlayDef& d, size_t di, const Inst& in, float size, uint32_t col);
    void arrowHead(const OverlayDef& d, render::float3 a, render::float3 b, uint32_t col, float anchorGround);
    Bucket& bucket(gfx::TextureHandle tex, uint8_t pipe);
    void flush(render::Renderer3D& r);
    // GameOverlaysDraw.cpp: screen elements
    template<class Visit> void visitScreen(const GameScene&, Visit&&);
    void drawScreenInst(const OverlayDef& d, size_t di, const Inst& in, float sx, float sy, void* dl, Json* preview = nullptr);

    const Rules* rules_ = nullptr;
    gfx::Device* dev_ = nullptr;
    std::string base_;
    render::TextureCache textures_;
    std::vector<render::TextureRef> images_;   // per def
    OverlaySet set_;
    bool outlineSelected_ = true, outlineHovered_ = true;
    std::vector<DefState> state_;
    std::vector<uint16_t> screenEntityDefs_, screenOtherDefs_, worldDefs_;
    OverlayContext ctx_;
    OverlayQuality quality_ = OverlayQuality::High;
    bool qualityForced_ = false;

    bool preparingFrame_ = false, frameReplacedBuffer_ = false;

    // frame state (prepare)
    const GameScene* scene_ = nullptr;
    const MapGrid* grid_ = nullptr;
    const std::vector<uint8_t>* vision_ = nullptr;
    const GameView* view_ = nullptr;
    render::Renderer3D* r_ = nullptr;
    double time_ = 0, lastPreview_ = -1;
    float zoom_ = 30;
    float lift_ = 0.05f;                      // current element: style lift (+ popup rise)
    render::float3 camTarget_, camRight_{1, 0, 0}, camUp_{0, 1, 0};
    std::vector<int> selected_;
    int hovered_ = -1;
    struct Base { float x, z, r; };
    std::vector<Base> bases_;
    uint32_t lastTick_ = ~0u;
    std::vector<Popup> popups_;
    // Resource identity comes from the gather event. Only its last visible amount survives.
    render::detail::MotionFrame<uint64_t, float> carry_;
    std::vector<Inst> insts_;
    std::vector<render::float3> pathPts_, tmpPts_;
    std::string text_;
    std::vector<std::string> canvasWarned_;
    std::vector<OverlayMinimapMark> marks_;

    // batched renderer
    std::vector<Bucket> buckets_;
    std::vector<BatchVertex> upload_;
    gfx::ShaderHandle shader_;
    gfx::PipelineHandle pipes_[4];             // bit 0: additive, bit 1: always on top
    gfx::BufferHandle vb_;
    render::NativePresentationRetirement retiredBuffers_;
    size_t vbBytes_ = 0;
    gfx::TextureHandle white_;
};

} // namespace aiverse::game
