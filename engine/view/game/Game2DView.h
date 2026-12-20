// 2D presentation for the generic unit view: sprite-sheet units/buildings and tile maps, drawn with
// render::SpriteBatch inside Renderer3D's main pass. Used by GameView for every type with a
// "sprite" block (rules.json) and for maps with a "tiles" layer; everything else keeps the 3D
// shapes and terrain, so 2D and 3D objects can share one map.
//
// Sprite sheet layout: one row per facing (row 0 = facing east/+X, then clockwise on screen:
// south-east, south, ...), one column per animation frame; actions name column ranges.
// "mirror": true stores only the rows from north clockwise to south (facings/2 + 1 rows) and
// draws the west side flipped.
#pragma once
#include <cstdint>
#include <algorithm>
#include <map>
#include <optional>
#include <memory>
#include <string>
#include <vector>
#include "../../render/Renderer3D.h"
#include "../../render/SpriteBatch.h"
#include "../../render/TextureCache.h"
#include "../../game/GameData.h"
#include "engine/nav/MapGrid.h"
#include "../../game/Tiles.h"
#include "GameSpriteShadow.h"
#include "EntityFx.h"

namespace aiverse::render {struct SpriteDeformation;}
namespace aiverse::game {

struct SceneObject;

enum SpriteAction : uint8_t { kActIdle, kActMove, kActAttack, kActWork, kActBuild, kActDie, kActCount };

struct SpriteLook {
    enum Mode : uint8_t { Billboard, Upright, Ground };
    struct Anim { int start = 0, count = 1; float fps = 8; bool loop = true; bool defined = false; };
    bool valid = false;
    std::string sheet;
    render::TextureRef tex;
    int frameW = 32, frameH = 32, facings = 1;
    bool mirror = false, team = true, nearest = true;
    Mode mode = Billboard;
    bool rotate = false;                    // ground mode: the quad turns with the object (image top = its facing)
    float anchorX = 0.5f, anchorY = 1.0f;   // pivot in the frame (0..1 from the top-left)
    float width = 1, height = 1;            // world size (cells)
    float offsetRight = 0, offsetFront = 0; // anchor point relative to the object centre (screen right / towards the camera)
    float depthBias = 0;                    // pull towards the camera so terrain does not cut the sprite
    float lift = 0;                         // air units: drawn above the ground, shadow stays
    float corpseTime = 4;                   // seconds the last die frame stays (then fades)
    bool structure = false;
    std::shared_ptr<const render::SpriteDeformation> deformation;
    std::optional<render::mat4> meshFrame;
    SpriteShadowSpec shadow;                // blob / cast shadow, lit (GameSpriteShadow.h)
    Anim anims[kActCount];
};

// Two generations can appear together while a sprite disappears. Expire
// samples in packed source order to preserve draw order and the corpse cap.
// SIMD: exempt — ordered identity traversal and sparse structural removals.
// GPU-TWIN: exempt — view-only lifetime decisions before sprite submission.
class SpriteHistory {
public:
    struct Sample { uint16_t type; uint8_t owner; render::float3 pos, facing; bool visible; uint32_t frame; };

    void put(uint64_t key, Sample sample) {
        samples_[key] = sample;
    }

    template<class Emit> void expire(uint32_t frame, Emit emit) {
        // Sort only disappearing identities, never the active sprite batch.
        std::vector<uint64_t> expired;
        for (const auto& [key, sample] : samples_)
            if (sample.frame != frame) expired.push_back(key);
        std::sort(expired.begin(), expired.end());
        for (uint64_t key : expired) {
            emit(samples_.at(key));
            samples_.erase(key);
        }
    }

    bool empty() const { return samples_.empty(); }
    void clear() { samples_.clear(); }

    friend void swap(SpriteHistory& a, SpriteHistory& b) noexcept {
        static_assert(std::is_nothrow_swappable_v<decltype(samples_)>);
        using std::swap;
        swap(a.samples_, b.samples_);
    }

private:
    view::SceneRows<Sample> samples_;
};

class Rts2DView {
public:
    class PreparedFrame;
    std::shared_ptr<PreparedFrame> beginFramePreparation();
    void commitFramePreparation(const std::shared_ptr<PreparedFrame>&) noexcept;
    bool collectRetiredFrames(gfx::Device& dev) {
        const bool primary=batch_.collectRetired(dev);
        const bool secondary=secondaryBatch_.collectRetired(dev);
        const bool tiles=tileRetirement_.collect(dev);
        return primary && secondary && tiles;
    }

    // `defaults`: rules/game.json "sprites" block (shadow mode, lit)
    bool init(gfx::Device& dev, const Rules& rules, const std::string& contentBase, const SpriteDefaults& defaults = {}, bool deferTypes = false);
    void loadType(uint16_t type);
    void shutdown(gfx::Device& dev);
    // Retryable recovery for partial initialization or host teardown.
    // Returns false and keeps all GPU resources owned when idle cannot
    // be established; never call shutdown() on an in-flight device.
    bool shutdownAfterGpuIdle(gfx::Device& dev);
    // Used by the owning host to retain failed staged instances until an idle
    // barrier permits teardown. Does not prove that the device is still alive.
    bool ownsGpuResources() const noexcept { return resourceDevice_ != nullptr; }
    bool hasSprite(uint16_t type) const { return type < looks_.size() && looks_[type].valid; }
    const SpriteLook& look(uint16_t type) const { return looks_[type]; }

    // ---- per frame (GameView::draw)
    // `grid`: ground for projected decals (blob shadows, ground-mode sprites); `r`: sun + shadow tier
    void beginFrame(const render::Camera& cam, double time, const render::Renderer3D& r, const MapGrid* grid, float levelHeight);
    // fx: view.entity_fx (sprite width / height scale, opacity); null = none
    void addObject(const SceneObject& o, float groundY, const EntityFxValues* fx = nullptr, const std::shared_ptr<const render::SpriteDeformation>* overrideMesh = nullptr);
    void endFrame(const MapGrid& grid);          // death animations of objects that disappeared
    // queues tiles + sprites into the renderer's main pass (`grid` must outlive the frame)
    void submit(render::Renderer3D& r, const MapGrid& grid, float levelHeight);
    // Secondary camera: resubmit the already evaluated sprite queue and
    // uploaded tile mesh. Never beginFrame/addObject/endFrame/refreshTiles.
    // Rebuild per-camera billboards from immutable same-frame sprite packets.
    void submitPrepared(render::Renderer3D& r);

    // world point at the top centre of the drawn sprite (health bars)
    render::float3 barPoint(const SceneObject& o, float groundY) const;
    // screen-space hit test against the drawn sprite quad
    bool hit(const render::Camera& cam, const SceneObject& o, float groundY, float sx, float sy, float w, float h) const;

    // ---- tiles (GameTileView.cpp)
    void setTiles(const Json& tiles);             // map "tiles" block (null: no tile map)
    bool hasTiles() const { return tileset_ != nullptr; }
    // Geometry-only GameView still executes the sprite owner at frame end.
    // Neither an empty live actor list nor absence of a tileset is enough:
    // queued sprites and retained corpse/tile geometry also must be absent.
    bool sunVsmEmptySource() const {
        return !hasTiles()&&!tileMesh_.vb.valid()&&seen_.empty()&&corpses_.empty()&&
            preparedSprites_.empty()&&batch_.size()==0&&batch_.casterCount()==0;
    }
    render::GpuOwnedMemoryStats ownedGpuMemoryStats(const gfx::Device& dev) const {
        render::GpuOwnedMemoryCounter c(dev);
        c.buffer(tileMesh_.vb);
        auto total=c.stats(),batch=batch_.ownedGpuMemoryStats(),cache=textures_.ownedGpuMemoryStats();
        const auto add=[&](const render::GpuOwnedMemoryStats& v) {
            total.textureKnownBytes=render::GpuOwnedMemoryCounter::saturatingAdd(total.textureKnownBytes,v.textureKnownBytes);
            total.bufferKnownBytes=render::GpuOwnedMemoryCounter::saturatingAdd(total.bufferKnownBytes,v.bufferKnownBytes);
            total.textures+=v.textures;total.buffers+=v.buffers;
            total.unknownTextures+=v.unknownTextures;total.unknownBuffers+=v.unknownBuffers;
            total.multiVersionBuffers+=v.multiVersionBuffers;
        };
        add(batch);add(cache);return total;
    }
    void buildTiles(gfx::Device& dev, const MapGrid& grid, float levelHeight);
    void refreshTiles(gfx::Device& dev, const MapGrid& grid, float levelHeight); // depleted fields

private:
    struct PreparedSprite {
        // Borrowed from the fixed-size looks_ table, never from a local scaled copy.
        // Valid until the next shutdown/init; captures are consumed in this frame.
        const SpriteLook* look = nullptr;
        float width = 1, height = 1;
        render::float3 ground, facing;
        int action = 0;
        double startTime = 0;
        uint32_t team = 0, tint = 0;
        bool corpse = false;
        float fade = 1, hp = 1;
        std::shared_ptr<const render::SpriteDeformation> deformation;
        std::optional<render::mat4> meshFrame;
    };
    struct Corpse { uint16_t type; uint8_t owner; render::float3 pos, facing; double start; };
    void loadLook(SpriteLook& L, const UnitType& t, const Json& s);
    void emit(const SpriteLook& L, render::float3 ground, render::float3 facing, int act, double t0, uint32_t team, uint32_t tint, bool loopHold, float fade, const SpriteLook* sourceLook,float hp);
    void corners(const SpriteLook& L, render::float3 ground, render::float3 (&c)[4], float& sortKey) const;
    int facingIndex(const SpriteLook& L, render::float3 facing, bool& flip) const;
    float groundAt(float x, float z) const;   // the ground decals are cut from (surface_)
    // projected decal: the rect origin + [0,lenU] * aU + [0,lenV] * aV (XZ) cut from the ground
    void decal(const render::TextureRef& tex, render::float4 uv, render::float3 origin, render::float3 aU, float lenU, render::float3 aV, float lenV,
               uint32_t color, uint32_t team, int layer, float key, uint32_t flags);
    void decalShape(const render::TextureRef& tex, render::float4 uv, render::float3 origin, render::float3 aU, float lenU, render::float3 aV, float lenV,
               uint32_t color, uint32_t team, int layer, float key, uint32_t flags);

    bool preparingFrame_=false, frameTilesReplaced_=false, preparedGpuFrame_=false;
    render::NativePresentationRetirement tileRetirement_;
    std::string base_;
    render::TextureCache textures_;
    render::SpriteBatch batch_;
    render::SpriteBatch secondaryBatch_;
    render::SpriteBatch* emittingBatch_ = nullptr;
    std::vector<PreparedSprite> preparedSprites_;
    bool replayingPrepared_ = false;
    // Reuse the most recent secondary geometry when another camera differs
    // only by translation/projection. The last renderer still supplies its
    // own view-projection, light map, and post-processing.
    bool secondaryGeometryValid_ = false;
    render::float3 secondaryRight_{}, secondaryUp_{}, secondaryFwd_{};
    render::float3 secondaryGroundRight_{}, secondaryGroundFront_{}, secondaryCasterRight_{};
    render::ShadowQuality secondaryQuality_ = render::ShadowQuality::Off;
    render::TextureRef shadowTex_;
    std::vector<SpriteLook> looks_;
    std::vector<bool> loadedTypes_;
    const Rules* rules_ = nullptr;
    // Borrowed GPU device identity, retained through failed init for later recovery.
    gfx::Device* resourceDevice_ = nullptr;
    bool ready_ = false;

    render::Camera cam_;
    render::float3 camRight_, camUp_, camFwd_, groundRight_, groundFront_;
    double time_ = 0;
    uint32_t frame_ = 0;
    SpriteDefaults defaults_;
    render::ShadowQuality quality_ = render::ShadowQuality::Off;
    render::float3 casterRight_;            // caster quad axis this frame (GameSpriteShadow casterRight)
    GroundSurface surface_;
    std::vector<render::float3> surfTris_;
    double cpuMs_ = 0;                      // AIVERSE_SPRITE_STATS
    SpriteHistory seen_;
    std::vector<Corpse> corpses_;

    // tiles
    std::unique_ptr<Tileset> tileset_;
    std::string tilesetPath_;
    Json tilesJson_;
    TileLayer layer_;
    render::TextureRef atlas_;
    render::SpriteMesh tileMesh_;
    std::vector<uint32_t> fieldCells_;     // cells of field terrains (watched for depletion)
    std::vector<uint8_t> fieldState_;
    int depletedOf(int terrain) const;
};

} // namespace aiverse::game
