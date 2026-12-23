// Forward renderer for unit scenes: lit meshes with real-time sun shadows, plus immediate-mode
// colored lines/triangles for overlays (selection, roads, fog). Built only on the RHI, so it runs on
// every backend unchanged.
//
// Frame:  beginScene(camera) -> drawMesh()/line()/... -> render(pass)  [shadow pass + main pass;
//         the main pass is left open so the caller can draw UI, then calls device.endPass()]
#pragma once
#include "Geometry.h"
#include "SunShadowAudience.h"
#include "SunShadowFit.h"
#include "SunVsmResidentRasterPolicy.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <array>
#include <array>
#include <span>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <utility>
#include <string>
#include <vector>
#include <deque>
#include "../gfx/Gfx.h"
#include "../gfx/VirtualTextureFeedbackPass.h"
#include "Lights.h"
#include "QualityGovernor.h"
#include "PlanarMirror.h"
#include "ReflectionProbes.h"
#include "Math3D.h"
#include "NereidFlowBinding.h"
#include "NereidRangeBounds.h"
#include "NereidWaveLodPolicy.h"
#include "NereidMobileLite.h"
#include "NereidCapturePolicy.h"
#include "SceneCaptureCachePolicy.h"
#include "NereidRippleAtlas.h"
#include "NereidRippleGpuCull.h"
#include "NereidRippleGpuSelection.h"
#include "NereidRippleScheduler.h"
#include "NereidRippleFeedback.h"
#include "NereidWaterGovernor.h"
#include "PrismaMotionTextureInput.h"
#include "MotionFrame.h"
#include "LumaWeaveAoMotionRaster.h"
#include "HybridAoReceiverRegion.h"
#include "StaticSurfaceHistory.h"
#include "CheckedSurfaceReceiverFrame.h"
#include "PrismaGpuRetirement.h"
#include "Model.h"
#include "MacroScreenDemand.h"
#include "MacroAnalytic.h"
#include "MacroSelectedCommands.h"
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
#include "engine/markup/MarkupOpaqueCapture.h"
#include "engine/markup/MarkupReactiveCoverage.h"
#endif
#include "MacroSurfaceRayRasterBudget.h"
#include "MacroTemporalReceivers.h"
#include "MacroFocus.h"
#include "MacroTileScratchPool.h"
#include "ModelVirtualTextureSampling.h"
#include "GpuMaterialResourceTable.h"
#include "ModelStaticEligibility.h"
#include "CpuMdiAdaptivePolicy.h"
#include "AutoCpuBatchPolicy.h"
#include "StaticCrossModelBatchPolicy.h"
#include "PersistentGpuSceneUpload.h"
#include "GpuSceneCulling.h"
#include "GpuSceneDrawCommands.h"
#include "GpuTwoPassOcclusion.h"
#include "RenderDeviceLifetime.h"
#include "GpuProgramRetirement.h"
#include "WindRigShader.h"
#include <memory>
#include <utility>
#include <map>
#include <tuple>
#include <array>
#include <unordered_map>

namespace aiverse::game { class TerrainRenderer; class GameGroundFx; class GameOverlays; class GamePaintLayers; }
namespace aiverse::roads { class RoadView; }
namespace aiverse::render {
namespace macro { struct TileReplayContext; struct TileModelUniforms; struct SurfaceRayShaderSource; class SurfaceRaySourceCache; }
namespace rt { struct RtDrawObject; class RtSceneTables; }
class Renderer3D;
class SunShadowReceiverFeedback;
struct SunVsmSecondaryDemand;
struct SunVsmWorldBounds;
class VirtualShadowLightRegistry;
class LocalShadowReceiverFeedback;
class LocalVsmCasterPages;
class LumaWeaveRegistry;
struct LumaGpuInputPacket;
struct LumaVsmGpuPacket;
class SunVsmCasterPages;
class SunVsmPagePublication;
class SunVsmCasterRoster;
struct SunVsmCasterDraw;
namespace hybrid { struct HybridAoGeometrySnapshot; struct HybridAoGpuGeometrySnapshot;
    struct HybridAoAutomaticCaptureSettings; struct HybridAoAutomaticCaptureStats; class HybridAoRendererCapture; }
struct RtFrameResources;                // RtReflections.h (RT reflections, stage 4)
namespace strata {
    struct ModelAsset;
    class GpuMetadataScene;
    class GpuClusterCulling;
    class StrataMetalIcbProbe;
    struct StrataMetalRendererRequest;
    struct GpuSceneInstance;
    struct GpuSelectionSubmission;
    struct GpuPassConfig;
    class PortableSource;
    class ResidentViewPacket;
}

class GiMainGpuBridge;
class RtScene;                          // hardware ray tracing scene (RtScene.h)
class RtDeform;                         // RT pose buffers of deforming geometry (RtDeform.h)
enum class RtDebugView : uint8_t;       // RtScene.h
struct RtSourceItem;                    // RtScene.h
class GiMainCpuBridge; // optional per-scene CPU-bounced-light producer

struct Mesh {
    gfx::BufferHandle vb, ib;
    uint32_t indexCount = 0;
    float3 boundsMin, boundsMax;
};

struct MeshVertex { float3 pos; float3 nrm; uint32_t rgba; };

inline uint32_t rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) { return uint32_t(r) | (uint32_t(g) << 8) | (uint32_t(b) << 16) | (uint32_t(a) << 24); }
inline uint32_t rgbaf(float4 c) {
    auto q = [](float v) { return uint8_t(v <= 0 ? 0 : v >= 1 ? 255 : v * 255.0f + 0.5f); };
    return rgba(q(c.x), q(c.y), q(c.z), q(c.w));
}

// CPU-side mesh assembly: primitives with transforms and per-vertex colors, merged into one mesh.
class MeshBuilder {
public:
    MeshBuilder& color(uint32_t c) { color_ = c; return *this; }
    MeshBuilder& transform(const mat4& m) { xf_ = m; return *this; }
    MeshBuilder& box(float3 center, float3 size);
    MeshBuilder& cylinder(float3 base, float radius, float height, int segments = 16, bool caps = true, float topRadius = -1);
    MeshBuilder& cone(float3 base, float radius, float height, int segments = 16);
    MeshBuilder& sphere(float3 center, float radius, int rings = 8, int segments = 14);
    MeshBuilder& disc(float3 center, float radius, int segments = 24); // facing +Y
    MeshBuilder& quad(float3 a, float3 b, float3 c, float3 d);          // CCW seen from the front
    // Large meshes (terrain) use 32-bit indices automatically.
    Mesh upload(gfx::Device& dev) const;
    bool empty() const { return idx_.empty(); }
    size_t vertexCount() const { return verts_.size(); }
    void clear() { verts_.clear(); idx_.clear(); }
    const std::vector<MeshVertex>& vertices() const { return verts_; }
    const std::vector<uint32_t>& indices() const { return idx_; }

    // raw access for terrain-like meshes
    uint32_t addVertex(float3 p, float3 n, uint32_t c) { verts_.push_back({p, n, c}); return uint32_t(verts_.size() - 1); }
    void addTriangle(uint32_t a, uint32_t b, uint32_t c) { idx_.push_back(a); idx_.push_back(b); idx_.push_back(c); }

private:
    uint32_t add(float3 p, float3 n);
    void face(uint32_t a, uint32_t b, uint32_t c, float3 n);
    std::vector<MeshVertex> verts_;
    std::vector<uint32_t> idx_;
    uint32_t color_ = 0xffffffffu;
    mat4 xf_;
};

struct ColorVertex { float3 pos; uint32_t rgba; };

struct Lighting {
    float3 sunDir{0.55f, 1.0f, 0.35f};    // towards the sun
    float sunIntensity = 1.05f;
    float3 sunColor{1.0f, 0.93f, 0.80f};
    float3 skyColor{0.50f, 0.58f, 0.70f};
    float3 groundColor{0.33f, 0.29f, 0.23f};
    float3 fogColor{0.62f, 0.70f, 0.80f};
    float fogDensity = 0.0025f;
    float shadowSoftness = 0.22f;          // maximum penumbra radius in world units; medium/high harden at contact
    bool shadowContactHardening = true;    // medium/high: sharper contacts; false keeps a fixed radius
    bool tonemap = true;                   // false: lit shaders clamp instead of the ACES fit (flat / unlit art styles)
    bool srgbModels = false;               // true: model shaders encode their output with the exact sRGB curve (as a
                                           // linear-colour-space Unity project) instead of the engine's sqrt (gamma 2)
    // traced terrain shadows (trace tier): how far the sun ray is marched over the height field and
    // how fast the penumbra widens with the distance to the occluder (tangent of the half angle)
    float terrainShadowDistance = 96.0f;
    float terrainShadowSoftness = 0.05f;
    // Gradient sky dome (Renderer3D::drawSkyDome, game.json lighting.skyDome): drawn first in the main pass behind all
    // geometry instead of the flat clear colour. Horizon = fogColor (distant geometry fades into it), zenith above it,
    // additive sun glow lobes and an optional sun disc. Colours are display values like fogColor. Off by default.
    bool skyDome = false;
    float3 zenithColor{0.39f, 0.568f, 0.67f};
    float zenithHeight = 0.73f;            // sin(elevation) where the zenith colour is reached (smoothstep from 0)
    float3 sunGlowColor{1.0f, 0.702f, 0.318f};
    float sunGlow = 1.0f;                  // glow intensity (0 = none); the day/night driver fades it at night
    bool sunDisc = true;
    // Seasonal snow coat on PBR models (0 = none .. 1 = full winter): upward faces and green foliage whiten, broken by
    // a world-space noise. The game view sets it from the PHYSIS snow cover (terrain.cover "level": "physis",
    // "models"); draws with kDrawNoSnowCoat keep their colour.
    float snowCoat = 0.0f;
};

// Height field of the drawn terrain for traced shadows (Renderer3D::setHeightField): a 16-bit
// height map (RGBA8: R high byte, G low byte) over the rectangle [origin, origin + extent] in world xz.
struct HeightField {
    gfx::TextureHandle tex;
    float originX = 0, originZ = 0, extentX = 1, extentZ = 1;
    float heightMin = 0, heightRange = 0;   // range <= 0: nothing bound
};

enum class ShadowQuality { Off, Low, Medium, High };
// Model materials: Low = Blinn-Phong with material factors and base colour texture only;
// Medium = GGX + metallic-roughness, normal and emissive maps; High = + occlusion maps.
enum class MaterialQuality { Low, Medium, High };

struct NodePose;
class BakedLighting;   // baked lightmaps + light probes of a map (BakedLighting.h, agent-lightbake)
enum class BakedQuality { Off, Low, High };

// Post-processing hook (engine/render/Prisma.h; PostFx.h is legacy-compatible). With an active hook, render() draws
// the scene into the hook's offscreen target instead of `screenPass`; resolvePrisma() then runs the
// effect chain into `screenPass` and leaves that pass open (UI and overlays drawn after it are not
// post-processed). Without a hook, or with no active effect, nothing changes and it costs nothing.
struct PostFrame { mat4 viewProj; float3 cameraPos; Lighting lighting; int width = 0, height = 0;
                   gfx::TextureHandle sunShadow; mat4 lightViewProj;
                   // Projection metadata for optional linear view-depth post FX.
                   // Ortho projection uses explicit -200..1000 clip bounds.
                   float depthNear = 0.5f, depthFar = 1000.0f;
                   bool orthographic = false;
                   // NDC projection jitter that an earlier temporal resolve (PrismaScreenLighting legacy TAA)
                   // already removed from the scene colour; viewProj still contains it, the scene depth too.
                   // Passes that add new pixels after that resolve (physical sky) unjitter by it. {0,0}: none.
                   float2 resolvedJitter{0, 0};
                   // The forward model SSR (Shaders.h ssrTrace, Renderer3D modelReflections) already traced the
                   // opaque PBR model pixels of this frame with their own roughness and split-sum weight: a
                   // screen-space reflection pass must not add a second reflection on them.
                   bool forwardModelReflections = false;
                   // Only the encoded main view, never an auxiliary pass.
                   macro::TemporalStamp macroTemporal{};
                   macro::RigidTemporalFrame macroRigidMotion{};
                   // Current-frame native replay, not an accepted temporal history.
                   macro::TemporalReceiverFrame macroReceivers{};
                   // Lens-only hint from the actual main-view detail counters.
                   macro::MacroFocusFrame macroFocus{};
                   // Project camera-relative positions without first multiplying by the world translation.
                   mat4 relativeViewProj{};
                   bool hasRelativeViewProj=false;
                 }; // sunShadow: empty when shadows are off
class PostProcess {
public:
    virtual ~PostProcess() = default;
    virtual bool active() const = 0;
    virtual bool linearScene() const { return false; }
    // Optional native HDR scene owner negotiation. Request applies to the
    // next scenePass only; the published handle must be that actual scene
    // colour with storage usage. Default wrappers/providers stay inert.
    virtual void requestMacroTileComposition(bool) {}
    virtual gfx::TextureHandle macroTileCompositionTarget() const { return {}; }
    // Optional CPU scheduling history owned by the active presentation view.
    // No stable view owner means stateless scheduling, never shared history.
    virtual macro::ScreenTileHistory* macroTileHistory() {return nullptr;}
    // Optional view-owned completed GPU timing policy. Default providers
    // remain stateless and cannot raise the authored analytic budget.
    virtual macro::SurfaceRayBudgetLimits macroSurfaceRayBudgetLimits(uint64_t sites,uint32_t,uint32_t,bool){
        return macro::fixedSurfaceRayLimits(sites);
    }
    // Optional bounded, current-frame receiver replay. Owner keeps scratch
    // alive through the real submission fence; no history allocation here.
    virtual bool wantsMacroReceiverReplay() const {return false;}
    virtual macro::TemporalReceiverTargets macroReceiverReplayTargets(
            int,int,gfx::TextureHandle) {return {};}
    virtual macro::TemporalReceiverTargets macroReceiverNativeTargets(
            int,int,gfx::TextureHandle) {return {};}
    // Optional authored ray of the screen-space reflections (world length, world thickness, screen
    // steps): the renderer's forward water/model SSR then follows the same recipe as the post pass.
    virtual bool screenReflectionRay(float& maxDistance, float& thickness, int& steps) const {
        (void)maxDistance; (void)thickness; (void)steps; return false;
    }
    // True only while the post chain is accumulating a reprojection-validated HDR history.
    // Shadow sample scrambling must never be enabled without a temporal resolve pass.
    virtual bool temporalShadowResolve() const { return false; }
    // True while the post chain resolves the final HDR colour temporally (canonical temporal resolve):
    // stochastic screen-space terms (SSR ray offsets) may then vary per frame and be averaged.
    virtual bool temporalColorResolve() const { return false; }
    // Optional sky for an auxiliary view (planar mirrors outdoors): composite the post chain's own sky
    // (PRISMA physical sky: atmosphere, clouds, sun) over `sceneColor` where `sceneDepth` is empty, into
    // `target` (same size; scratchDepth = a depth target of that size). `view` describes that view.
    virtual bool drawSkyInto(gfx::Device& dev, const PostFrame& view, gfx::TextureHandle sceneColor,
                             gfx::TextureHandle sceneDepth, gfx::TextureHandle target, gfx::TextureHandle scratchDepth) {
        (void)dev; (void)view; (void)sceneColor; (void)sceneDepth; (void)target; (void)scratchDepth; return false;
    }
    // World boxes outside which no receiver can get light from this producer (a bounded light grid, the
    // rooms it is declared for): the renderer draws only models overlapping one of them into the receiver
    // passes. Empty = no bound. Box = {min, max}.
    virtual void receiverBounds(std::vector<std::pair<float3, float3>>& boxes) const { boxes.clear(); }
    // Independent lighting owners must not silently add the same local light twice.
    virtual bool supportsLegacyLocalSurfaceLighting()const{return false;}
    // Legacy direct ownership is independent of sun visibility. A wrapper
    // owning local direct light can refuse the legacy virtual receiver even
    // before negotiating this frame's auxiliary targets.
    virtual bool allowsLegacyLocalVsmDirect()const{return true;}
    // Only a certified material-only auxiliary producer can coexist with
    // the primary directional virtual colour pass.
    virtual bool allowsSunVsmMaterialReceivers()const{return false;}
    // Independent of last frame's negotiated receiver targets. A strict
    // provider certifies the current explicit scene and occluder revision.
    virtual CheckedSurfaceReceiverPlan planCheckedSurfaceReceivers(uint64_t)const{return {};}
    virtual void acceptCheckedSurfaceReceiverFrame(CheckedSurfaceReceiverPlan,bool) {}
    // Only a post owner implementing graph-current-only stamp rejection
    // can opt into this experimental temporal route. Other hosts stay baked.
    virtual bool acceptsMacroSurfaceRayTemporal() const { return false; }
    virtual bool wantsMaterialReceiverPass() const { return false; }
    virtual gfx::PassDesc materialReceiverPass(int,int) { return {}; }
    virtual void materialReceiverPublished(gfx::TextureHandle,int,int) {}
    // Optional HIGH-quality PBR normal+roughness receiver. Independent depth
    // attachment; producer must ensure it belongs to this same frame/view.
    virtual bool wantsSurfaceReceiverPass() const { return false; }
    virtual gfx::PassDesc surfaceReceiverPass(int,int) { return {}; }
    virtual void surfaceReceiverPublished(gfx::TextureHandle,int,int) {}
    // Optional shared surface G-buffer (SurfaceGBuffer.h: oct normal, roughness, metallic) written by
    // the opaque model pass as a second MRT colour. Requested per frame; without any request the
    // renderer allocates nothing and keeps every shader and pass unchanged. Delivered after the
    // opaque models and before resolve(); invalid handle = not written this frame.
    virtual bool wantsSurfaceGBuffer() const { return false; }
    virtual void acceptSurfaceGBuffer(gfx::TextureHandle, int, int) {}
    // Optional opaque-only indirect diffuse sideband, with renderer-owned
    // RGBA16F lobe and storage output (16 logical bytes per full-res pixel).
    // Zero disables. Called outside passes before mirrors/transparency/UI.
    // Outside GPU passes, after scene staging and before RT/MRT admission.
    virtual void prepareOpaqueAoGeometry(Renderer3D&) {}
    // Current-frame opt-in local shadow sidecar handoff outside encoders.
    virtual void acceptLocalVsmShadowPacket(Renderer3D&) {}
    virtual uint64_t opaqueIndirectDiffuseTargetBudget() const { return 0; }
    virtual hybrid::HybridAoReflectionReplayRequest opaqueAoReflectionReplayRequest() const {return {};}
    virtual void acceptOpaqueAoReplayReference(gfx::TextureHandle) {}
    virtual hybrid::HybridAoMotionRasterRequest opaqueAoMotionRasterRequest(int,int) const {return {};}
    // Borrowed CPU rows and same-pass identity texture are valid only until the
    // immediately following resolveOpaqueIndirectDiffuse callback returns.
    virtual void acceptOpaqueAoMotionRaster(gfx::TextureHandle,std::span<const hybrid::HybridAoRigidMotionRow>) {}
    virtual void resolveOpaqueIndirectDiffuse(gfx::Device&,gfx::TextureHandle,gfx::TextureHandle,
        gfx::TextureHandle,gfx::TextureHandle,gfx::TextureHandle,const mat4&,int,int) {}
    // Optional hardware ray-traced reflections (RtReflections.h). True only while the consumer can
    // use them on this device (ray tracing + bindless tables): the renderer then enables its RtScene,
    // the material tables and the specular G-buffer (two more MRT outputs, SurfaceGBuffer.h) and
    // publishes the frame's TLAS/tables before resolve(). acceptRayTracing is called every such
    // frame, with available=false and a reason when nothing can be traced.
    virtual bool wantsRayTracedReflections() const { return false; }
    // Geometry-only consumers (AO, GI) must not disable the forward SSR.
    virtual bool wantsRayTracingScene() const { return wantsRayTracedReflections(); }
    virtual bool wantsSpecularGBuffer() const { return wantsRayTracedReflections(); }
    virtual void acceptRayTracing(const RtFrameResources&) {}
    // Specular G-buffer of the same opaque pass: W (split-sum weight) and E (environment specular
    // radiance the model added). Invalid handles = not written this frame.
    virtual void acceptSpecularGBuffer(gfx::TextureHandle, gfx::TextureHandle, int, int) {}
    virtual gfx::PassDesc scenePass(const gfx::PassDesc& out, int w, int h) = 0;
    virtual void resolve(gfx::Device& dev, const gfx::PassDesc& out, const PostFrame& frame) = 0;
    // Optional read-only presentation bridge for object motion vectors.
    virtual bool wantsObjectMotionVectors() const { return false; }
    // Only post owners that can invalidate their camera/colour history
    // on a static-surface discontinuity explicitly admit this route.
    virtual bool supportsStaticSurfaceHistory()const{return false;}
    // True when this notification invalidated the receiver's history.
    virtual bool acceptStaticSurfaceHistory(std::span<const StaticSurfaceHistoryKey>,bool) {return false;}
    virtual gfx::TextureHandle objectMotionSceneDepth() const { return {}; }
    // Monotonic per-view camera-cut epoch. Default hook remains inert.
    virtual uint64_t objectMotionEpoch(uint64_t viewId) const { (void)viewId; return 0; }
    virtual bool objectMotionContext(uint64_t& viewId, mat4& previousViewProj) const {
        (void)viewId; (void)previousViewProj; return false;
    }
    virtual void acceptObjectMotionVectors(gfx::TextureHandle) {}
    // Typed bridge: newer producers declare full-size signed RGBA16F.
    // By default, forward to old implementations for compatibility.
    virtual void acceptObjectMotionVectors(MotionTextureInput input) {
        acceptObjectMotionVectors(input.texture);
    }
    // Optional borrowed current-frame reactive coverage (R=0..1).
    virtual void acceptMotionReactiveMask(gfx::TextureHandle) {}
    virtual void acceptMotionReactiveMask(MotionTextureInput input) {
        acceptMotionReactiveMask(input.texture);
    }
};

// Baked skinning sample (Animator::baseSample()): clip A blends to clip B by `mix`; clip -1 = bind pose.
struct BakedSample { int clipA = -1, clipB = -1; float timeA = 0, timeB = 0, mix = 1; bool loopA = true, loopB = true; };

// One model instance. Node matrices come from an animated pose (Animation.h) or the bind pose.
// Rigid parts and baked-skinned meshes of identical instances are drawn instanced (28 with 4 KB uniforms / up to 256 with large uniform buffers).
// Immutable rigid source cache. Rebuild after changing the model or its transform.
struct StaticModelCache {
    const Model* model=nullptr;
    mat4 world;
    float3 min,max;
    std::vector<mat4> transforms;
    std::vector<size_t> primitiveOffsets;
    bool displaced=false;
    void prepare(const Model& source,const mat4& transform);
};
// Optional Stage 16.3 GPU-authored indexed selection packet. All shading,
// transforms, visibility and final draw ownership remain Renderer3D's.
// GeometryScene supplies this ONLY for validated one-primitive Vulkan
// sources, and keeps the buffer/metadata alive through the render epoch.
// Failure to consume this packet falls back to the same Legacy ModelDraw.
enum class GpuIndexedPass : uint8_t {
    MainOpaque=0, SunShadow=1, PlanarReflection=2, SpotShadow=3
};
struct GpuIndexedSelectionPacket {
    gfx::BufferHandle commands{};
    gfx::BufferHandle vertex{}, index{};
    mat4 selectedWorld{};
    // Each GPU selection has its own camera. Shadow or reflection passes
    // must NEVER consume another camera's main-view cluster list.
    mat4 viewProjection{};
    GpuIndexedPass pass=GpuIndexedPass::MainOpaque;
    int viewWidth=0, viewHeight=0;
    uint64_t frameSerial=0, geometryRevision=0, materialRevision=0;
    uint32_t commandCapacity=0, sourceFirstIndex=0, sourceIndexCount=0;
    // Source-local primitive identity, NOT GPU atomic output order.
    uint32_t sourceMesh=0, sourcePrimitive=0, expectedMaterial=0;
    int32_t sourceBaseVertex=0;
    // Borrowed index metadata/selector for JUST-IN-TIME spot/reflection
    // dispatch before those camera-specific graphics encoders begin.
    // GeometryScene must outlive Renderer3D::render() as for source Model.
    gfx::BufferHandle metadata{};
    strata::GpuClusterCulling* selector=nullptr;
    uint32_t instanceToken=0;
    float errorThresholdPixels=2.f;
    // Scene-staged GPU temporal history identity; the source Culling owner
    // holds per-instance/pass triple-buffer masks. Auxiliary cameras use
    // the same source revision but DIFFERENT pass IDs (3/4).
    float lodHysteresisFraction=0.f;
    uint32_t temporalNodeCount=0;
    uint64_t temporalRevision=0;
    bool allowSpotShadow=false, allowReflection=false;
    bool exclusive=false;
    bool spatialBatch=false; // appended: requires exact selector-owned current-fence receipt
    bool valid() const {
        return exclusive && commands.valid() && vertex.valid() &&
               index.valid() && frameSerial && commandCapacity &&
               commandCapacity<=2048 && sourceIndexCount &&
               viewWidth>0 && viewHeight>0;
    }
    // Exact camera identity guard; sun / spot / reflection matrices must
    // NEVER share a cluster selection simply because they share geometry.
    bool matchesView(GpuIndexedPass expected,const mat4& projection,
                     int width,int height) const {
        if(!valid() || pass!=expected ||
           viewWidth!=width || viewHeight!=height)return false;
        for(unsigned i=0;i<16;++i)
            if(viewProjection.m[i]!=projection.m[i])return false;
        return true;
    }
};
struct ModelDraw {
    const StaticModelCache* staticCache=nullptr;
    GeometryPolicy geometry;
    const Model* model = nullptr;
    // Optional: ray tracing collects this model instead of `model` (same world, nodes, materials and
    // filters). For a model whose index stream changes from frame to frame (STRATA cluster cuts): its
    // uploaded, unchanging source, so the BLAS is not rebuilt on every change. Null: `model`.
    const Model* rayTracingModel = nullptr;
    // Optional stable entity identity; 0 means transient/immediate draw.
    // Attachments and multiple draws per entity need distinct IDs.
    uint64_t persistentId = 0;
    // Explicit revision/opt-in for immutable CPU render packets: zero disables
    // packet reuse. Increase when any caller-owned material/appearance state
    // changes in-place (including pointer-stable material vectors).
    uint64_t staticPacketRevision = 0;
    // Optional versioned material-owner contract (both must be nonzero).
    // Independent static objects sharing one immutable material set can
    // reuse its GPU-state signature across draws, without hashing every
    // material per instance. Owner ID is namespaced within a Model.
    // Advance materialOwnerRevision on any override changes, including
    // edits behind a stable pointer, texture content or shader graph edits.
    // Also advance Model::materialRevision for model-owned state changes.
    // Without this explicit contract the renderer retains exact GPU state
    // equality checks on every packet candidate.
    uint64_t materialOwnerKey = 0;
    uint64_t materialOwnerRevision = 0;
    mat4 world;                                    // model space -> world
    const std::vector<mat4>* nodeWorld = nullptr;  // pose, model space; null = bind pose
    const std::vector<Material>* materials = nullptr; // per-instance override (model->materials first, extra ones after)
    const std::vector<int>* nodeMaterial = nullptr;   // per node: index into materials for its meshes (-1 = own)
    float4 tint{1, 1, 1, 1};                       // rgb multiply (linear), a = opacity (< 1 draws blended)
    float3 team{1, 1, 1};                          // team colour, linear
    float flash = 0;                               // additive highlight (hit feedback)
    float teamGlow = 0;                            // emission = team colour (linear) * teamGlow on team-coloured surfaces
    int variant = -1;                              // KHR_materials_variants index
    uint32_t flags = 0;                            // DrawFlags (no cast / no receive shadow)
    const std::vector<NodePose>* pose = nullptr;   // morph weights (node weights when null)
    const BakedSample* baked = nullptr;            // skin from Model::baked instead of nodeWorld
    float dissolve = 0;                            // 0..1: burn away (spawn, death, construction)
    float4 outline{0, 0, 0, 0};                    // rgb (linear) + width in world units; a = 0: none
    // Appended to preserve existing positional aggregate ModelDraw callers.
    GpuIndexedSelectionPacket gpuIndexed{};
    // Stage16.4a: one independent packet per original material/primitive.
    // Appended to keep every preexisting ModelDraw aggregate initializer
    // backwards compatible. Copies into renderer-owned ModelItems by value.
    std::vector<GpuIndexedSelectionPacket> gpuIndexedPrimitives;
    // Stage16.4b: distinct sun-shadow camera selections. Spot shadows and
    // water reflections retain CPU/Legacy until their own view epochs
    // can be selected before render passes.
    std::vector<GpuIndexedSelectionPacket> gpuShadowPrimitives;
    // Main branch ShaderGraph/source material selector; append to keep
    // all prior positional ModelDraw initializers backward-compatible.
    int primitiveMaterialFilter = -1;
    // Optional per-material draw mask (index = Primitive::material, 0 = skip).
    // Used to draw only the parts of a model another path does not cover.
    const std::vector<uint8_t>* materialMask = nullptr;
    bool useVertexParameters = false;
    float4 vertexParameters{0, 0, 0, 0};
    // Bounded vertexOffset (metres), zero means unknown displacement.
    float maxVertexOffsetMetres = 0;
    // Host-chosen level of every node's MeshDef::lods chain (0 = base mesh,
    // n = lods[n-1], clamped). Skips projected-size selection and crossfade;
    // used by hosts with their own distance tiers (TerraWeave FloraView).
    // -1 = renderer picks by projected size.
    int lodLevel = -1;
    // Opt-in full ModelVertex (60 bytes) dynamic GPU stream for THIS instance.
    // Bind only on the same gfx::Device, after compute submission and before
    // render passes. Owner keeps resource alive through all colour/shadow draws.
    // Experimental Metal/Vulkan dedicated per-model buffers. Vulkan needs
    // immutable storage+vertex usage and a checked model-relative extent.
    // No pooled geometry, GPU ICB/MDI, instancing, LOD or legacy morph blending.
    gfx::BufferHandle vertexOverride{};
    uint32_t vertexOverrideCount = 0;
    // Visibility layers (bit set) of this draw. A camera draws it only when
    // (layers & Renderer3D::visibilityMask()) != 0; skipped draws also cast
    // no shadow in that view. Default layer 0 (bit 1).
    uint32_t layers = 1;
    // Explicit all-pass visibility for ephemeral rigid draws. Caller must
    // certify visibility in every view (including shadow/reflection).
    const std::vector<uint8_t>* nodeMask = nullptr;
    uint32_t flashColor = 0; // 0 = legacy warm highlight, otherwise packed RGB8 + 1
    // LOD-levels debug view (studio debug mode 10) only: the level this draw
    // shows when another owner selected its detail (e.g. a STRATA cluster
    // frontier, 0 = finest, fractional allowed). -1 = the renderer's own
    // MeshDef::lods choice. Never changes geometry, LOD choice or batching.
    float debugLodLevel = -1;
    // Explicit rigid owner selects the same authored mesh in every raster
    // pass even when automatic model LOD is off. See ModelHostRigidLod.h.
    bool hostSelectedRigidLod = false;
    // Stable per-instance identity ONLY for certified CPU STRATA receiver replay.
    // Does not enable ordinary motion, static packet or persistent GPU scene caches.
    uint64_t macroReceiverPersistentId = 0;
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    // Explicit ECS identity for debug ownership; never infer from cache/attachment IDs.
    std::optional<std::uint64_t> markupEntity{};
    std::optional<std::uint32_t> markupAuthoredToken{};
#endif
    // VSM-only static/dynamic classification; does not opt ordinary
    // rendering into a static cache, batching path or different LOD.
    bool sunVsmStaticCaster=false;
    // Optional distinct immutable publication identity, for owners that
    // replace Models and may recycle their GPU handle IDs/revision values.
    // Advance on every new actual source generation, never on a camera pan.
    uint64_t sunVsmSourceGeneration=0;
    // Explicit VSM-only certificate for the actual dedicated predeformed
    // vertexOverride stream. Advance revision on every content change,
    // including recycled buffers; keep bytes stable through GPU submission.
    // Bound is a conservative maximum absolute displacement on EACH local
    // axis from original primitive bounds, not a world-space radius.
    // Zero revision disables admission; zero displacement is permitted.
    uint64_t sunVsmVertexStreamRevision=0;
    float sunVsmVertexStreamLocalOffset=0;
    // Explicit certificate for GPU palette skinning, baked clips, morph deltas and WindRig.
    // Bounds cover all final deformed positions BEFORE the shader's instance
    // transform (model space for skinning, node-local for morph-only and wind).
    // Host owns conservative bounds and advances revision on animation
    // texture content changes/republication; exact pose values are compared.
    // WindRig may also certify hostSelectedRigidLod with the same exact
    // authored mesh selected in all passes, and bounds for THAT tier.
    // Zero disables the certificate. No static or pooled source admission.
    // With vertexOverride, both revisions certify morph-then-palette skinning.
    // Animation bounds cover final model-space skin positions; nodeWorld must
    // remain the same immutable current pose until synchronous capture.
    // Unskinned primitives in a mixed model retain the stream local offset.
    uint64_t sunVsmAnimationRevision=0;
    float3 sunVsmAnimationBoundsMin{},sunVsmAnimationBoundsMax{};
    // Explicit owner-issued finite alpha impostor certificate, including
    // exact current camera-facing world/UV and optional canonical canopy.
    bool sunVsmImpostorCaster=false;
    // Optional strict same-submission owner provenance. Neither field is a
    // content revision or part of the persistent VSM page cache key.
    uint64_t sunVsmVertexStreamFrame=0,sunVsmVertexStreamFence=0;
    uint64_t sunVsmVertexStreamGeometryRevision=0;
    // Immutable exact pose used to certify owner-issued skin bounds.
    std::shared_ptr<const std::vector<mat4>> sunVsmVertexStreamSkinPose;
    // Capture-only provenance: GeometryScene already enumerated the original
    // caster separately from this colour packet. Never a source certificate.
    bool cameraSceneGeometryPacket=false;
};

enum DrawFlags : uint32_t {
    kDrawUnlit = 1,
    kDrawNoCastShadow = 2,
    kDrawNoReceiveShadow = 4,
    // drawn blended because of its opacity (tint.w < 1) but still writing depth: a faded solid object (view.entity_fx)
    // stays in front of the ground layers drawn after the translucent pass (paint layers, ground canvas, sprites)
    kDrawFadeDepth = 8,
    kDrawActorReveal = 128, // local main-view cutaway; never changes sun shadows
    // transparent object (Unity's transparent queue, ZWrite Off): every primitive goes to the blended pass even when opaque,
    // sorted back to front one by one (ortho cameras: depth along the view direction), without depth write, so a nearer
    // part drawn earlier is painted over by a farther part drawn later; casts no shadow. Its depth is written afterwards
    // (colour mask off), so ground layers drawn after the translucent pass stay under it. Also per material: "transparent"
    kDrawTransparent = 16,
    // static scenery (does not move for the whole map): receives a baked lightmap and is part of the scene
    // the light baker captures (Renderer3D::setModelCapture). Dynamic objects get light probes instead.
    kDrawStatic = 32,
    kDrawKeepShadow = 64, // preserve opaque shadow casting while the camera image fades
    kDrawWaterSurface = 256, // opt-in NEREID water shader at arbitrary world Y; not a game flag
    kDrawNereidCascade = 512, // opt-in vertically flowing water; never a planar reflection source
    // Ray tracing source class Foliage (grass, flowers, dense small plants): traced only with
    // Renderer3D::setRayTracingFoliage(true). No effect on rasterization.
    kDrawRtFoliage = 1024,
    // excluded from the seasonal snow coat (Lighting::snowCoat): animals, characters, anything that shakes snow off
    kDrawNoSnowCoat = 2048,
};

struct ModelRenderStats {
    SunVsmResidentRasterStats sunVsmResidentRaster{};
    uint64_t rigidHeroTriangles = 0, rigidHeroDenials = 0;
    uint64_t nodes = 0, culledNodes = 0, lodNodes[4] = {};
    // Main-camera source nodes only; excludes shadow/reflection repetitions.
    uint64_t cameraLodNodes[4] = {};
    uint64_t cameraLodChains = 0, cameraNoLodChains = 0;
    uint64_t cameraLodBlocked = 0, cameraShadowLimitedLod = 0;
    uint64_t triangles = 0, instancedDraws = 0, drawnInstances = 0;
    uint64_t macroReceiverColourDraws=0,macroMaterialReceiverDraws=0,macroSurfaceReceiverDraws=0;
    uint64_t macroReceiverRefusals=0;
    uint64_t multiDrawSubmissions = 0, indirectCommands = 0;
    // Stage 16.3: main opaque, one-primitive Vulkan STRATA route only.
    uint64_t strataGpuCandidates=0, strataGpuSubmitted=0;
    uint64_t strataGpuRejected=0, strataGpuFallbackDraws=0;
    uint64_t strataMetalIcbPrepared=0,strataMetalIcbSubmitted=0,strataMetalIcbFallbacks=0;
    uint64_t strataGpuSunShadowSubmitted=0;
    uint64_t strataGpuSpotShadowSubmitted=0;
    uint64_t strataGpuReflectionSubmitted=0;
    uint64_t strataGpuSpotShadowPrepared=0;
    uint64_t strataGpuReflectionPrepared=0;
    // Submitted indexed MDI batches using an exact validated persistent
    // layout, without copying cached CPU commands into transient scratch.
    uint64_t mdiLayoutZeroCopySubmissions = 0;
    uint64_t mdiLayoutCopyAvoidedBytes = 0;
    // Exact-layout caching declined because the per-pass bounded cache is
    // full or this batch exceeds the maximum cached signature length.
    uint64_t mdiLayoutCacheBypassed = 0;
    // Indirect indexed command bytes *submitted to the RHI*. Metal/Vulkan
    // snapshot/dirty policies may avoid CPU copies; not GPU execution bytes.
    uint64_t mdiIndirectCommandBytes = 0;
    uint64_t mdiIndirectPrefixOverwrites = 0;
    // Backend-observed CPU operations taken before/after renderModels(0)
    // sun-shadow and the main-view renderModels(1) opaque pass. Aggregated
    // within one beginScene; reset with this ModelRenderStats struct.
    // These are deltas of monotonic counters, not GPU bytes/time. All other
    // model phases and reflection/auxiliary views are excluded.
    std::array<gfx::BufferUpdateStats, 2> mdiBackendPassTransfers{};
    std::array<uint64_t, 2> mdiBackendPassSamples{};
    // Opt-in Scene profile timings: shadow = 0, main-camera opaque = 1.
    // Timed only while profiling_ is enabled; these are synchronous CPU
    // durations and NEVER GPU execution times. Reset by beginScene().
    struct CpuMdiStageProfile {
        uint64_t passes = 0;           // eligible renderModels invocations
        uint64_t candidateScans = 0;   // MDI candidate groups inspected
        uint64_t indirectAttempts = 0; // reached exact command packing
        uint64_t submitted = 0;        // successful indirect API submissions
        uint64_t pipelineWarmups = 0;  // pipeline not yet ready, no MDI draw
        uint64_t underThreshold = 0;   // encoded command count too small
        uint64_t backendFallbacks = 0; // indirect failed, ordinary draws used
        double totalMs = 0.0;
        double selectionMs = 0.0;
        double groupingSortMs = 0.0;
        double candidateScanMs = 0.0;
        double commandPackingMs = 0.0;
        double pipelineSetupMs = 0.0;
        double bufferUploadMs = 0.0;
        double backendSubmitMs = 0.0;
    };
    std::array<CpuMdiStageProfile, 2> mdiCpuStages{};
    // CPU MDI groups spanning at least two different Model instances
    // using the SAME pooled vertex/index arena, after independent LOD and
    // per-view culling. These are successful submissions, not candidates.
    uint64_t staticCrossModelSubmissions = 0;
    uint64_t staticCrossModelCommands = 0;
    uint64_t staticCrossModelItems = 0;
    // Current-frame, per-pass page/material preflight. Groups are necessary
    // conditions; only actual indirect submissions count above.
    uint64_t staticCrossModelPreflightGroups = 0;
    uint64_t staticCrossModelPreflightReady = 0;
    uint64_t staticCrossModelPreflightRejected = 0;
    uint64_t staticCrossModelPreflightItems = 0;
    // Number of distinct permitted static page/material groups ordered
    // once per pass, rather than comparing full model/page state per item.
    uint64_t staticCrossModelRankedGroups = 0;
    // CPU ordering stats (not real draw calls); only large ranked prefixes
    // bucketized by exact page/material group contribute.
    uint64_t staticCrossModelBucketedItems = 0;
    uint64_t staticCrossModelBucketedGroups = 0;
    // Retained high-water workspace bytes, not per-frame allocation count.
    size_t staticCrossModelPreflightWorkspaceBytes = 0;
    uint64_t staticCrossModelAdaptiveSkippedPasses = 0;
    uint64_t staticCrossModelAdaptiveProbePasses = 0;
    uint64_t staticCrossModelAdaptiveMeasuredAttempts = 0;
    uint64_t staticCrossModelAdaptiveSkippedGroups = 0;
    uint64_t staticCrossModelAdaptiveProbeGroups = 0;
    // A subset of CPU MDI submissions: different rigid meshes and materials
    // share shader/texture state, with per-command base/PBR factors in U3.
    uint64_t mdiPaletteSubmissions = 0, mdiPaletteCommands = 0;
    // GPU-state grouping work across all model passes in a single scene.
    // Reused covers per-item or same-(model,material)-pointer cache hits;
    // resolved counts new GPU-state hashes/representative comparisons.
    uint64_t materialGroupsReused = 0, materialGroupsResolved = 0;
    // Per-frame diagnostic counters: only the model pass, not custom
    // renderers. Eligible scans are distinct from actual GPU submissions.
    uint64_t mdiScans = 0, mdiShort = 0, mdiBelowThreshold = 0;
    uint64_t mdiIneligible = 0, mdiFailed = 0;
    // Exclusive reason per ineligible MDI scan attempt (not per entity).
    uint64_t mdiIneligibleGeometry = 0, mdiIneligibleLighting = 0;
    uint64_t mdiIneligibleMaterial = 0, mdiIneligibleDeform = 0;
    uint64_t mdiIneligibleAlpha = 0;
    uint64_t mdiGeometryBreaks = 0, mdiMaterialBreaks = 0;
    uint64_t mdiStateBreaks = 0;
};

// Immutable draw parameters for simple geometry emitted by any scene host.
// Mesh GPU handles remain borrowed; the host owns their GPU retirement.
struct CameraGeometryCommand {
    enum class Kind : uint8_t { Mesh, Line, Triangle, Water, Selection };
    Kind kind=Kind::Mesh;
    const Mesh* mesh=nullptr;
    mat4 world{};
    float4 tint{1,1,1,1};
    uint32_t flags=0;
    float specular=.25f,emissive=0.f;
    float3 a{},b{},c{};
    uint32_t rgba=0xffffffffu;
    // The water and selection variants must preserve their additional
    // shader/outline parameters instead of being flattened to DrawMesh.
    std::array<float4,16> ripples{},wakes{};
    float4 wind{},hydraulics{},rapidColor{};
    uint32_t firstIndex=0,indexCount=0;
    float4 selection{};
    NereidFlowBinding waterFlow{};
    NereidRangeBounds waterBounds{};
    NereidRippleSelectionQuery rippleSelection{};
    float waterDiscMorph=0.f;
};

class Renderer3D {
public:
    void setGpuDeviceLease(RenderDeviceLifetime::Lease lease) {
        gpuDeviceLease_=std::move(lease);
    }
    bool init(gfx::Device& dev);
    void shutdown();
    // Call only at a host frame boundary, outside any active graphics pass.
    // A Pending or Failed token never authorizes GPU program destruction.
    size_t pendingProgramRetirements() const noexcept {
        return programRetirement_?programRetirement_->pendingBatches():0;
    }
    bool collectRetiredPrograms() {
        if(!programRetirement_ || !dev_)return true;
        checkGpuDevice(*dev_);
        return programRetirement_->collect();
    }
    size_t pendingTargetRetirements() const noexcept {
        return targetRetirement_?targetRetirement_->pendingPairs():0;
    }
    uint64_t targetRetirementOrphanPairs() const noexcept {
        return (targetRetirement_?targetRetirement_->orphanedPairs():0) +
            unleasedTargetOrphans_;
    }
    // Exceptional use before shared target owner initialization: a failed
    // true-idle barrier never authorizes deleting still-in-flight textures.
    uint64_t unleasedTargetIdleFailures() const noexcept {
        return unleasedTargetIdleFailures_;
    }
    uint64_t targetRetirementEnqueueFailures() const noexcept {
        return targetRetirement_?targetRetirement_->enqueueFailures():0;
    }
    bool collectRetiredTargets() {
        if(!targetRetirement_ || !dev_)return true;
        checkGpuDevice(*dev_);
        return targetRetirement_->collect();
    }
    uint64_t programRetirementOrphanBatches() const noexcept {
        return programRetirement_?programRetirement_->orphanBatches():0;
    }
    // Optional fixed scene bounds for interior/model viewers; clear to use unit ground fitting.
    void setShadowBounds(float3 lo, float3 hi) { shadowBoundsMin_=lo; shadowBoundsMax_=hi; hasShadowBounds_=true; }
    void clearShadowBounds() { hasShadowBounds_=false; }
    // Optional small-world directional-shadow projection. Defaults retain
    // the historic large-world margin and receiver bias. No shader ABI change.
    // maxFilterTexels > 0 caps the sun PCF/PCSS radius (search and filter) at that many map texels.
    // A centimetre-scale local map has sub-millimetre texels: the world-unit shadowSoftness then
    // spans hundreds of texels, and its fixed tap disk prints offset copies of each blade shadow
    // (blocky chevrons and dark wedges). 0 keeps the world-unit radius.
    bool setShadowPrecision(float lateralMetres,float nearMetres,float farMetres,float biasTexels,float maxFilterTexels=0.f) {
        if(!std::isfinite(lateralMetres)||!std::isfinite(nearMetres)||!std::isfinite(farMetres)||
           !std::isfinite(biasTexels)||!std::isfinite(maxFilterTexels)||lateralMetres<.01f||lateralMetres>100.f||
           nearMetres<.01f||nearMetres>100.f||farMetres<.01f||farMetres>100.f||
           biasTexels<.1f||biasTexels>4.f||(maxFilterTexels!=0.f&&(maxFilterTexels<1.5f||maxFilterTexels>64.f)))return false;
        shadowLateralPadding_=lateralMetres;shadowNearPadding_=nearMetres;
        shadowFarPadding_=farMetres;shadowNormalBiasTexels_=biasTexels;shadowMaxFilterTexels_=maxFilterTexels;return true;
    }
    // Conventional directional map only. Keep the legacy precision setter's
    // 100-unit guard. A distant caster may need a much longer depth interval
    // without increasing lateral texel size or rescaling the entire scene.
    bool setSunShadowFit(const SunShadowFit& fit) {
        if (!SunShadowFit::validBox(fit.lo,fit.hi) ||
            !fit.validDepth() ||
            !setShadowPrecision(fit.padding,std::min(fit.sunward,100.f),fit.behind,
                                fit.normalBias,fit.filterTexels)) return false;
        shadowNearPadding_=fit.sunward;
        setShadowBounds(fit.lo,fit.hi);
        return true;
    }
    float shadowWorldTexelMetres()const noexcept{return shadowTexelWorld_;}
    // Scoped capture override: one shared light frustum for every face of a
    // cubemap (or any view set) so shadows meet at the face seams.
    struct ShadowBoundsState { bool set=false; float3 lo{}, hi{}; };
    ShadowBoundsState shadowBoundsState() const { return {hasShadowBounds_, shadowBoundsMin_, shadowBoundsMax_}; }
    void restoreShadowBounds(const ShadowBoundsState& s) { shadowBoundsMin_=s.lo; shadowBoundsMax_=s.hi; hasShadowBounds_=s.set; }
    // Opt-in diagnostic reference only. Request after beginScene, for a
    // primary view with explicit scene shadow bounds and resolved PRISMA depth.
    // The host's nonzero epoch distinguishes scene replacement. Does not
    // activate virtual shading, allocate a depth atlas or certify casters.
    void requestSunVsmReceiverFeedback(uint64_t worldEpoch) { sunVsmFeedbackEpoch_=worldEpoch; }
    // Set before opening a VSM request; the current reference route only
    // admits unrestricted audiences. Feedback and pages remain per view.
    bool setSunVsmAudience(const SunVsmAudience&);
    const SunVsmAudience& sunVsmAudience()const noexcept{return sunVsmAudience_;}
    // Publish only an admitted primary binding. The host token identifies
    // its exact immutable presentation/source cohort, not a camera counter.
    std::weak_ptr<const SunVsmPagePublication> publishSunVsmForViews(uint64_t ownerPublication);
    // Caller certifies that the consumer submits the very same complete
    // caster cohort (including omitted regions). Receiver-only, no writes.
    bool requestBorrowedSunVsmLighting(std::weak_ptr<const SunVsmPagePublication>,
        const SunVsmAudience&,uint64_t ownerPublication,uint64_t worldEpoch);
    // Same renderer/fence only. Host certifies complete replay submission;
    // renderer independently captures and compares exact caster identities.
    bool requestCheckedBorrowedSunVsmLighting(std::weak_ptr<const SunVsmPagePublication>,
        const SunVsmAudience&,uint64_t ownerPublication,uint64_t worldEpoch,uint64_t alphaEpoch=0);
    // Optional bounded, immutable copy of host-collected secondary demand.
    // Set after primary caster request and before submitting geometry.
    bool setSunVsmSecondaryDemand(const SunVsmSecondaryDemand&);
    // Independent, receiver-only producer owned by the camera host. Does
    // not certify casters, borrow pages or alter the primary feedback owner.
    bool requestSecondarySunVsmFeedback(std::shared_ptr<SunShadowReceiverFeedback>,
        const SunVsmAudience&,const SunVsmWorldBounds&,uint64_t worldEpoch);
    const SunShadowReceiverFeedback* sunVsmReceiverFeedback() const { return sunVsmReceiverFeedback_.get(); }
    // Explicit primary-view local VSM discovery. Actual submitted opt-in
    // lights are registered automatically at render; conventional lighting
    // is unchanged until the local depth/receiver consumer is admitted.
    void requestLocalVsmReceiverFeedback(uint64_t worldEpoch,size_t faceBudget=16){
        localVsmFeedbackEpoch_=worldEpoch;localVsmFaceBudget_=std::min(faceBudget,size_t(16));
    }
    const VirtualShadowLightRegistry* localVsmLightRegistry()const{return localVsmRegistry_.get();}
    const LocalShadowReceiverFeedback* localVsmReceiverFeedback()const{return localVsmFeedback_.get();}
    // Opt in before scene draws. If directional VSM is also desired, request
    // it first with the same world/alpha epoch and total page-job budget.
    // Configure before either caster owner is created. Includes capacity
    // reserved for both directional domains, even if split is inactive.
    bool configureVirtualShadowPagePools(int totalPages,int directionalPerDomain,int localPages);
    bool requestLocalVsmCasterPages(uint64_t worldEpoch,uint64_t alphaEpoch=0,
        size_t faceBudget=16,int totalPageJobs=kSunVsmMaxPageJobs);
    // Explicit alternative full 3D direct-light route for opaque Mesh
    // and qualified ordinary rigid PBR ModelDraw receivers. At most eight submitted lights; other materials keep the
    // ordinary light map. Requires active post depth feedback. Request sun
    // lighting first for the combined route (32 fragment texture slots).
    bool requestLocalVsmSurfaceLighting(uint64_t worldEpoch,uint64_t alphaEpoch=0,
        size_t faceBudget=16,int totalPageJobs=kSunVsmMaxPageJobs);
    struct LocalVsmSurfaceStats{
        bool requested=false,admitted=false;
        uint64_t bindingFence=0,meshDraws=0,pipelineFallbacks=0;
        uint64_t modelDraws=0,combinedMeshDraws=0,combinedModelDraws=0;
        uint64_t dynamicGiModelDraws=0,environmentModelDraws=0,predeformedModelDraws=0,animatedModelDraws=0,bakedModelDraws=0,animatedMaskModelDraws=0,windModelDraws=0;
        uint64_t animatedInstancedDraws=0,animatedInstanceMembers=0;
        size_t lights=0,mapLights=0;
    };
    const LocalVsmSurfaceStats& localVsmSurfaceStats()const{return localVsmSurfaceStats_;}
    // geometryRevision is an explicit host certificate that raster and
    // Luma fallback geometry represent the same complete caster domain.
    // Zero retains diagnostic raster only, never publishes a GPU sidecar.
    bool requestLocalVsmLumaCasterPages(const LumaWeaveRegistry& sources,
        uint64_t worldEpoch,uint64_t alphaEpoch=0,size_t faceBudget=16,
        int totalPageJobs=kSunVsmMaxPageJobs,uint64_t geometryRevision=0);
    bool buildLumaVsmGpuPacket(const LumaGpuInputPacket& sources,uint64_t geometryRevision,
        LumaVsmGpuPacket& out)const;
    const LocalVsmCasterPages* localVsmCasterPages()const{return localVsmCasterPages_.get();}
    // Diagnostic finite-world caster route. Call BEFORE drawModel/drawMesh,
    // after beginScene and setting explicit complete world shadow bounds.
    // The host certifies every relevant offscreen caster is submitted and
    // immutable mesh contents remain unchanged within this world epoch;
    // advance the epoch on resource replacement or untracked in-place writes.
    // Model geometry revisions must follow Model::markGeometryChanged().
    // Unadmitted caster domains refuse the entire VSM view.
    // Nonzero certifiedAlphaEpoch additionally certifies the current contents,
    // lifetime and sampler state of every submitted alpha-mask texture (including
    // R8 coverage); advance it on in-place writes or untracked sampler changes.
    // Zero retains the original whole-view refusal for masked casters.
    // splitStaticDynamic opts into two equal persistent depth pools; all
    // required texels must be resident in both. Default stays combined.
    // pageJobs is the total per-view cap across both pools (0..32). Zero
    // processes invalidation and pending completion but schedules no jobs.
    // Optional view-local complete envelope, independent of conventional
    // shadow fitting. Set after beginScene and before requesting VSM.
    // While collecting, an exact repeat is accepted without changing the
    // existing certificate, allowing a second shadow owner to join.
    bool setSunVsmSourceBounds(float3 lo,float3 hi);
    bool requestSunVsmCasterPages(uint64_t certifiedWorldEpoch,uint64_t certifiedAlphaEpoch=0,
                                  bool splitStaticDynamic=false,int pageJobs=kSunVsmMaxPageJobs);
    const SunVsmCasterPages* sunVsmCasterPages()const{return sunVsmCasterPages_.get();}
    // Presentation owners must refuse an active certificate when an
    // upstream source cannot be enumerated. Does not change normal draws.
    bool wantsSunVsmCasterSources()const noexcept{return sunVsmCasterCollecting_;}
    void rejectSunVsmCasterSource() noexcept;
    // Late dynamic presentation owners must fit the already certified
    // finite envelope; this query never changes the frame projection.
    bool sunVsmContainsSourceBounds(float3 lo,float3 hi)const noexcept;
    // Explicit current-frame native terrain record; does not certify all chunks
    // or admit custom colour callbacks. Missing coverage must still refuse.
    bool addSunVsmTerrainCasterSource(const SunVsmCasterDraw& record);
    // Explicit per-view experiment; set before terrain preflight/draw.
    // Requires a full resident unmorphed base cohort, otherwise no VSM proof.
    bool setSunVsmFixedTerrainBase(bool enabled);
    bool sunVsmFixedTerrainBase()const noexcept{return sunVsmFixedTerrainBase_;}
    bool sunVsmCheckedBorrowing()const noexcept{return sunVsmBorrowRequested_&&sunVsmBorrowChecked_;}
    // Explicit unavailable-source coverage, NOT a residency inference.
    // Call after requesting VSM, for every omitted source in the complete
    // authored domain. Bounds must cover its possible shadow geometry;
    // the stable source envelope must include them. Every intersecting
    // light-plane page falls back, at all levels and in both depth domains.
    // If any omitted source has unknown bounds, reject the entire view.
    bool excludeSunVsmCasterSource(float3 lo,float3 hi);
    // Experimental colour consumer. Same COMPLETE finite-world source
    // certificate as requestSunVsmCasterPages; call before any submissions.
    // Requires explicit direct CPU draw policy (GPU-authored/MDI off) and
    // an ordinary resolved single-sample primary scene pass. Default off.
    bool requestSunVsmLighting(uint64_t certifiedWorldEpoch,uint64_t certifiedAlphaEpoch=0,
                               bool splitStaticDynamic=false,int pageJobs=kSunVsmMaxPageJobs);
    struct SunVsmLightingStats {
        bool requested=false,admitted=false;
        uint64_t bindingFence=0;
        uint64_t meshDraws=0,modelDraws=0;
        uint64_t terrainDraws=0,conventionalTerrainDraws=0;
        uint64_t waterDraws=0,conventionalWaterDraws=0;
        uint64_t conventionalMeshDraws=0,conventionalModelDraws=0;
        uint64_t pipelineFallbacks=0,predeformedModelDraws=0,animatedModelDraws=0,bakedModelDraws=0,animatedMaskModelDraws=0,windModelDraws=0;
        uint64_t animatedInstancedDraws=0,animatedInstanceMembers=0;
        bool borrowedPages=false,secondaryFeedbackPreservedPrimary=false;
        bool borrowCohortChecked=false,borrowCohortMatched=false;
        uint8_t borrowCohortResult=1; // SunVsmCohortComparison::Unavailable
        size_t borrowCohortRecords=0,borrowCohortExclusions=0,borrowCohortCpuBytes=0;
        double borrowCohortCompareUs=0;
        size_t secondaryDemandViews=0,secondaryDemandRejected=0,secondaryDemandOutside=0;
        size_t secondaryDemandDuplicates=0,secondaryDemandOmitted=0;
        uint64_t residentStrataModelDraws=0; // actual exact indexed VSM receiver draws
        // Separate approximate directional experiment; never counted as
        // exact parity. Conventional includes refused/disabled VSM.
        uint64_t coarseResidentVirtualDraws=0,coarseResidentConventionalDraws=0;
    };
    const SunVsmLightingStats& sunVsmLightingStats()const{return sunVsmLightingStats_;}
    void setShadowQuality(ShadowQuality q);
    // Desktop/benchmark override of the High-tier map size (2048 default). Low/Medium keep their sizes.
    int shadowMapSize() const { return shadowSize_; }
    // Diagnostic-only asynchronous sun shadow DEPTH readback on backends
    // supporting gfx::Device::readDepthTextureAsync. Call after render()
    // and after the main colour pass is ended; never waits on the GPU.
    // A completed GPU failure arrives as an empty byte vector.
    // Does not expose or change shadow texture ownership.
    bool requestSunShadowDepthReadback(gfx::Device::DepthReadFn callback) const;
    // Diagnostic-only: same packed Depth32Float callback, but require the
    // far cascade actually rendered in this view (not a reused cached map).
    bool requestFarSunShadowDepthReadback(gfx::Device::DepthReadFn callback) const;
    // Diagnostic-only readback of the actual LDR planar water reflection
    // RTT (half-resolution). Not a main-screen screenshot or surrogate.
    // Call after render() and closing its main pass; the callback is async.
    bool requestPlanarReflectionColorReadback(gfx::Device::ColorReadFn callback) const;
    bool setShadowMapSize(int size) {
        highShadowSize_=size;
        setShadowQuality(quality_);
        // A failed allocation keeps the previous shadow texture alive;
        // report that the requested High resolution was not published.
        return quality_!=ShadowQuality::High ||
               (shadowMap_.valid() && shadowSize_==size);
    }
    // Far sun shadow cascade: a second orthographic depth map of radius farRadius (metres) centred
    // ahead of the eye. Model and lit-mesh shaders read it where the main map does not reach, so
    // forests, buildings and slopes keep cast shadows out to farRadius. 0 = off (default). Needs
    // kSunFarShadowSlot + 1 fragment texture slots (Metal, Vulkan); elsewhere it stays off.
    // Returns false when the device cannot hold it or the depth target could not be created.
    bool setSunShadowCascade(float farRadius, int size = 4096);
    float sunShadowCascadeRadius() const { return farShadowRadius_; }
    // True between beginScene and the end of the frame when the far map is fitted this frame.
    bool sunShadowCascadeActive() const { return farShadowActive_; }
    const mat4& farLightViewProj() const { return farLightViewProj_; }
    int farShadowMapSize() const { return farShadowSize_; }
    // Re-render the far map every N frames (1 = every frame). Between renders the shaders keep
    // reading the last map with the matrix it was drawn with; a sun direction change re-renders
    // at once. Far casters move little on screen, so 2..4 hides most of the pass cost.
    void setSunShadowCascadeRefresh(int frames) { farRefreshFrames_ = std::clamp(frames, 1, 16); }
    int sunShadowCascadeRefresh() const { return farRefreshFrames_; }
    static constexpr int kSunFarShadowSlot = 24;
    ShadowQuality shadowQuality() const { return quality_; }
    // Mobile GPUs: Medium / High filter the sun shadow with a fixed 8 / 12-tap disk instead of the
    // 64 / 128-tap stable disk (4 fetches each); the blocker search stays. Set by touch-device hosts.
    void setMobileShadowFilter(bool on) { mobileShadowFilter_ = on; }
    // GL hosts that set gfx::Device::setGlslPrelude("#define AIVERSE_HW_SHADOW ...") before init:
    // the lit shaders read the shadow map through a compare sampler (Shaders.h). Call before init.
    void setHardwareShadowCompare(bool on) { hwShadowCompare_ = on; }
    bool hardwareShadowCompare() const { return hwShadowCompare_; }
    // The sun shadow map for the lit shaders' slot (a compare view with hardwareShadowCompare).
    void bindShadowMap(int slot);
    bool mobileShadowFilter() const { return mobileShadowFilter_; }
    // Recheck at encoding time. A prepared view can outlive its lighting settings.
    bool mobileSingleCompare() const;
    // GLSL backends whose mobile shader path (single shadow compare, NEREID mobile water program) applies:
    // GLES3, and Vulkan on a mobile GPU family (GpuTier.h isMobileGpu). Vulkan on the Galaxy A05s ran the
    // desktop path (4-tap manual shadow filter, terrain shadow march) at a quarter of the GLES frame rate.
    static bool mobileGlslBackend(const gfx::Device& dev);
    static bool vsmBackend(const gfx::Device& dev);
    // True only when the optional program exists and the current quality permits it.
    bool nereidWaveLodActive() const { return mobileWaveLod_ && mobileBlendPipe_.valid() && mobileSingleCompare(); }
    const NereidWaveLodDecision& nereidWaveLodDecision() const { return waveLodDecision_; }
    bool nereidOpticsLodActive() const { return mobileOpticsLod_ && mobileBlendPipe_.valid() && mobileSingleCompare(); }
    // NereidMobileLite.h: lite open-water program built (requested and compiled) / NEREID water draws encoded with it
    // and with the full mobile program since startup (diagnostics, renderbench, logcat).
    bool nereidMobileLiteReady() const { return mobileLitePipe_.valid(); }
    uint64_t nereidMobileLiteDraws() const { return mobileLiteDraws_; }
    uint64_t nereidMobileLiteFallbackDraws() const { return mobileLiteFallbackDraws_; }
    const NereidWaveLodDecision& nereidOpticsLodDecision() const { return opticsLodDecision_; }
    const char* nereidOpticsLodStatusName() const {
        return nereidWaveLodStatus(opticsLodDecision_,mobileOpticsLod_&&mobileBlendPipe_.valid(),
                                   nereidOpticsLodActive());
    }
    const char* nereidWaveLodStatusName() const {
        return nereidWaveLodStatus(waveLodDecision_,mobileWaveLod_&&mobileBlendPipe_.valid(),
                                   nereidWaveLodActive());
    }
    // Mobile Low: hosts draw units without casting into the shadow map (contact blobs instead).
    // AIVERSE_UNIT_SHADOWS=1 keeps them casting.
    bool blobUnitShadows() const {
        static const bool keep = [] { const char* e = std::getenv("AIVERSE_UNIT_SHADOWS"); return e && *e == '1'; }();
        return mobileShadowFilter_ && quality_ == ShadowQuality::Low && !keep;
    }
    static ShadowQuality defaultQualityFor(const gfx::Device& dev, bool mobile);

    // Shader presentation clock only; never changes simulation/current velocity.
    // Negative resumes the steady clock. Set before beginScene on the render thread.
    void setPresentationTime(float seconds);
    void beginScene(const Camera3D& cam, int fbW, int fbH);
    // Per-scene source, installed AFTER beginScene. The callback must supply
    // immutable current-world geometry, including all relevant offscreen
    // occluders and evaluated deformation. No certification from draw lists.
    using OpaqueAoGeometryProvider=std::function<bool(uint64_t,hybrid::HybridAoGeometrySnapshot&)>;
    void setOpaqueAoGeometryProvider(OpaqueAoGeometryProvider source){cancelAutomaticOpaqueAoGeometry();opaqueAoGpuGeometryProvider_={};opaqueAoGeometryProvider_=std::move(source);}
    bool queryOpaqueAoGeometry(uint64_t token,hybrid::HybridAoGeometrySnapshot& out)const{
        return token&&opaqueAoGeometryProvider_&&opaqueAoGeometryProvider_(token,out);
    }
    // Mutually exclusive GPU geometry provider: returns current-submission
    // indexed streams after their deformation/streaming writes are encoded.
    using OpaqueAoGpuGeometryProvider=std::function<bool(uint64_t,hybrid::HybridAoGpuGeometrySnapshot&)>;
    void setOpaqueAoGpuGeometryProvider(OpaqueAoGpuGeometryProvider source){
        cancelAutomaticOpaqueAoGeometry();opaqueAoGeometryProvider_={};opaqueAoGpuGeometryProvider_=std::move(source);
    }
    bool queryOpaqueAoGpuGeometry(uint64_t token,hybrid::HybridAoGpuGeometrySnapshot& out)const{
        return token&&opaqueAoGpuGeometryProvider_&&opaqueAoGpuGeometryProvider_(token,out);
    }
    bool hasOpaqueAoGpuGeometryProvider()const{return bool(opaqueAoGpuGeometryProvider_);}
    // Opt-in automatic pre-culling capture, after beginScene and before draws.
    // Host certifies world coverage and the supported opaque AO policy.
    bool beginAutomaticOpaqueAoGeometry(const hybrid::HybridAoAutomaticCaptureSettings& settings);
    hybrid::HybridAoAutomaticCaptureStats automaticOpaqueAoStats()const;
    hybrid::HybridAoReceiverRegion automaticOpaqueAoReceiverRegion()const noexcept;
    void cancelAutomaticOpaqueAoGeometry() noexcept;
    // Camera layer mask for model draws of the current view (LENS
    // CameraComponent::visibilityMask). beginScene resets it to all layers;
    // set it after beginScene. Meshes, sprites and terrain ignore it.
    void setVisibilityMask(uint32_t mask) {
        if(mask!=visibilityMask_&&(sunVsmCasterRequested_||sunVsmFeedbackEpoch_||sunVsmBorrowRequested_)){
            rejectSunVsmCasterSource();sunVsmAudienceChanged_=true;
        }
        visibilityMask_=mask;
    }
    uint32_t visibilityMask() const { return visibilityMask_; }
    bool modelPacketDeviceMatches(const gfx::Device& dev)const noexcept{return dev_==&dev;}
    // Conservative graph-admission proof for the checked texture-free
    // rigid wind reference (canopy and both Horizon variants). No competing lightmap anim payload, GI sampler budget or
    // environment shader route. Native shader parity is separate.
    bool checkedTextureFreeVertexMotionAvailable()const noexcept{
        return dev_&&dev_->gpuHealthy()&&
            (dev_->info().backend==gfx::Backend::Metal||dev_->info().backend==gfx::Backend::Vulkan)&&
            dev_->maxFragmentTextureSlots()>=13&&int(matQuality_)>=0&&
            !bakedActive()&&!dynamicGiAtlas_.valid()&&!modelEnvironment_.valid()&&
            !rtScene_&&windDebugView_==wind::WindDebugView::Off;
    }
    bool checkedCanopyVertexMotionAvailable()const noexcept{return checkedTextureFreeVertexMotionAvailable();}
    // Prepass policy for checked ray-only MACRO relief on retained rigid
    // ModelDraws. Does not certify displaced colour/depth/receiver parity
    // or a future optional shader permutation's successful compilation.
    bool checkedMacroReliefVisibilityAvailable()const noexcept{
        return checkedTextureFreeVertexMotionAvailable()&&dev_->maxFragmentTextureSlots()>=14&&
            matQuality_!=MaterialQuality::Low&&!surfaceGBufferRequested_&&!reflectionProbesBound()&&
            !drawCallDebug_&&studioDebugMode_==0&&!rtReflectionsFrame_;
    }
    // Explicit, synchronous checked scene preflight of actual selected
    // rigid ModelItems. The callback certifies each selected material in
    // the sealed caster roster. Never retain the callback or the roster.
    bool prepareCheckedModelMacroReceivers(CheckedSurfaceReceiverPlan plan,
        const std::function<bool(const Model&,const Material&)>& retainedSource);
    void cancelCheckedModelMacroReceivers()noexcept;
    bool checkedModelMacroReceiversPrepared(CheckedSurfaceReceiverPlan plan)const noexcept{
        return plan.valid()&&checkedModelMacroPlan_==plan&&!checkedModelMacroItems_.empty();
    }
    // Two actual vertex graph texture sources, on the same live device.
    bool checkedPackedWindRigAvailable()const noexcept{
        return checkedTextureFreeVertexMotionAvailable()&&dev_->maxFragmentTextureSlots()>=15;
    }
    // Before render only: drop borrowed packets/callbacks of a failed host
    // preparation before destroying its private CPU owners. No RHI work.
    void discardSceneSubmission() noexcept;
    void drawMeshSnapshot(const Mesh& m, const mat4& model, float4 color, uint32_t flags = 0, float specular = 0.25f, float emissive = 0.0f);

    // Explicit per-view opt-in for CPU dynamic GI on ordinary PBR ModelDraws.
    // Call AFTER beginScene and BEFORE render. Shader Graph and GPU ICB paths
    // remain excluded; runtime never enables this for a view automatically.
    // The host retains the GI owner and its atlas until GPU completion.
    bool setDynamicGiOverlay(const GiMainCpuBridge& bridge);
    bool setDynamicGiOverlay(const GiMainGpuBridge& bridge);
    void clearDynamicGiOverlay() noexcept { dynamicGiAtlas_={}; }
    bool dynamicGiOverlayEnabled() const noexcept { return dynamicGiAtlas_.valid(); }
    // Generic custom terrain/foliage/mesh hook: call ONLY inside a valid
    // custom graphics draw, after its shader pipeline has been bound.
    // That shader must explicitly include GiDynamicShaders.h and declare
    // U6 + tex13 (GLSL) / buffer(7) + texture(13) (Metal). No implicit
    // material inference, no sampling during a shadow/depth-only pass.
    // The producer must stay alive through the GPU completion fence.
    bool bindDynamicGiForCustom() { return bindDynamicGiForCustomAt(13); }
    // Reserve the sampled atlas texture slot explicitly. Models use 13;
    // the stock high-terrain shaders already own 13 for cliff albedo,
    // so their Metal/Vulkan GI variant must use 21 instead.
    // Compact GLES3 terrain uses tex8 only when splat/baked/trace are off.
    bool bindDynamicGiForCustomAt(int textureSlot) {
        if(!dev_ || !dynamicGiAtlas_.valid() ||
           (textureSlot!=8 && textureSlot!=13 && textureSlot!=21))return false;
        dev_->setUniforms(6,dynamicGiUniforms_.data(),
                          dynamicGiUniforms_.size()*sizeof(float));
        dev_->setTexture(textureSlot,dynamicGiAtlas_);
        return true;
    }
    void drawMesh(const Mesh& m, const mat4& model, float4 color, uint32_t flags = 0, float specular = 0.25f, float emissive = 0.0f);
    // Bridge the current opaque immediate-mesh scene queue into VT feedback.
    // The caller supplies a compatible feedback pipeline and per-mesh
    // material binding. This does not cover ModelItem or custom renderers
    // (terrain) until their UV/material binding paths are integrated.
    using FeedbackMeshBinder = std::function<bool(
        gfx::Device&, const Mesh&, const mat4&)>;
    bool collectMeshFeedbackDraws(
        std::vector<gfx::VirtualTextureFeedbackDraw>& out,
        gfx::PipelineHandle pipeline,
        const FeedbackMeshBinder& bind) const {
        // Mesh VT feedback is optional: model and procedural producers can
        // submit feedback even when no immediate-mesh pipeline is installed.
        if (!pipeline.valid() || !bind) return true;
        for (const auto& item : items_) {
            if (!item.mesh || !item.mesh->vb.valid() ||
                !item.mesh->ib.valid() || !item.mesh->indexCount ||
                item.color.w < 0.99f) continue;
            const Mesh* mesh = item.mesh;
            const mat4 transform = item.model;
            gfx::VirtualTextureFeedbackDraw draw;
            draw.pipeline = pipeline;
            draw.vertexBuffer = mesh->vb;
            draw.indexBuffer = mesh->ib;
            draw.count = mesh->indexCount;
            draw.prepare = [bind,mesh,transform](gfx::Device& dev) {
                return bind(dev,*mesh,transform);
            };
            out.push_back(std::move(draw));
        }
        return true;
    }

    // Opt-in per-surface ripple normals. Positions are render-origin-relative
    // X/Z; z = propagating radius, w = signed amplitude. No new RHI buffers.
    void drawNereidRippleMesh(const Mesh& mesh,const mat4& model,float4 color,
                              float specular,float refraction,
                              const std::array<float4,16>& ripples,
                              uint32_t firstIndex=0,uint32_t indexCount=0,
                              const std::array<float4,16>& wakeShapes={},
                              float4 wind={},float4 hydraulics={},
                               float4 rapidColor={0.84f,0.93f,0.94f,1.f},
                               NereidFlowBinding flow={},NereidRangeBounds bounds={},
                               NereidRippleSelectionQuery rippleSelection={},float discMorph=0.f);
    // Editor Scene only: render selected geometry into a depth-tested mask
    // and composite its exterior silhouette in screen pixels.
    void setSceneSelectionOutline(bool enabled) { sceneSelectionOutline_ = enabled; }
    bool sceneSelectionOutlineEnabled() const { return sceneSelectionOutline_; }
    void drawSelectionMesh(const Mesh& m, const mat4& model,
                           float4 color, float4 selection);
    void line(float3 a, float3 b, uint32_t color);
    void triangle(float3 a, float3 b, float3 c, uint32_t color);    // flat, alpha-blended
    void quadXZ(float3 a, float3 b, float width, uint32_t color, float y = 0.02f);
    void circleXZ(float3 c, float radius, uint32_t color, int segments = 40, float y = 0.03f);
    enum class PipelineWarmStatus : uint8_t { Ready, Pending, Failed };
    // Strict authoring preflight distinguishes an asynchronous GPU compiler
    // still working from a rejected shader/pipeline. A rejected appearance
    // must retain its last-good Model/Material/AnimationGraph publication.
    // Which draw forms of the model to compile (defaults: every form the renderer can draw it in). A host
    // that draws a model one way only (a skinned character: not instanced, never LOD-faded or outlined, not
    // in the LumaWeave receiver passes) cuts its variant count (and first-launch compile time) several-fold.
    struct PipelineWarmForms {
        bool instanced = true, fades = true, outline = true, receiverPasses = true;
    };
    PipelineWarmStatus warmModelPipelinesChecked(
        const Model& model,const std::vector<Material>* materials=nullptr);
    PipelineWarmStatus warmModelPipelinesChecked(
        const Model& model,const std::vector<Material>* materials,const PipelineWarmForms& forms);
    // Pass variants warmModelPipelinesChecked compiles besides the current state: a model shader is a
    // different program inside the LumaWeave material / surface receiver passes, the surface G-buffer MRT
    // pass (with or without the specular targets) and with reflection probes bound. Without them those
    // programs compiled synchronously at first use (seconds of a frame, museum 2026-11-30). Variants seen
    // in a rendered frame are added automatically; reflectionProbes follows setReflectionProbes. A host
    // that knows its passes up front (loading screen) sets them before warming.
    struct PipelineWarmVariants {
        bool materialCapture = false, surfaceCapture = false, surfaceGBuffer = false, specularGBuffer = false;
        bool operator==(const PipelineWarmVariants&) const = default;
    };
    void setPipelineWarmVariants(const PipelineWarmVariants& v) { warmVariants_ = v; }
    const PipelineWarmVariants& pipelineWarmVariants() const { return warmVariants_; }
    // Poll only jobs already staged by a previous candidate. This lets
    // editor hot-reload hold the last-good appearance without reimporting
    // scratch Models/textures every time a GPU compiler is still Pending.
    bool hasPendingModelPipelineJobs() const noexcept;
    // Interactive hosts (walk mode, games): a model shader/pipeline first needed while rendering is compiled
    // asynchronously like the warm-up does and its draws are skipped until it is ready, instead of blocking
    // the frame on a source compile (seconds per variant on a cold Metal cache). Off by default: offline
    // captures and benchmarks keep complete frames.
    void setAsyncPipelineCompiles(bool on) noexcept { asyncPipelineCompiles_ = on; }
    bool asyncPipelineCompiles() const noexcept { return asyncPipelineCompiles_; }
    bool pollPendingModelPipelineJobs();
    struct GpuWarmStats {
        size_t shaderJobs=0,pipelineJobs=0,colorVariants=0;
        uint64_t colorPollAttempts=0,colorVariantsReady=0,colorVariantsFailed=0;
    };
    GpuWarmStats gpuWarmStats() const noexcept;
    bool warmModelPipelines(const Model& model, const std::vector<Material>* materials = nullptr);
    void drawModel(const ModelDraw& d);
    // Explicit native checked borrower route. Retain the immutable packet
    // and its original/sidecar through all CPU consumers and the GPU fence.
    // False means no source capture or colour submission; caller may draw
    // the original once. Exact leaf coverage only, not a coarse LOD path.
    bool submitCheckedSunVsmResidentPacket(const strata::ResidentViewPacket&,
        const Model& original,const mat4& world,uint32_t layers=1);
    // Diagnostic-only split raster route. The coarse receipt is NOT an
    // exact receiver proof. Original owns all shadows and auxiliary colour.
    // Conventional is the default; explicit DiagnosticDirectional samples
    // the checked borrowed atlas at the selected approximate surface only.
    // No automatic host; same packet/source/sidecar lifetime as exact route.
    bool submitDiagnosticSunVsmCoarseResidentPacket(const strata::ResidentViewPacket&,
        const Model& original,const mat4& world,uint32_t layers=1,
        SunVsmCoarseReceiverMode mode=SunVsmCoarseReceiverMode::Conventional);
    // Diagnostic-only per-ModelDraw Strata preflight (legacy draws untouched).
    // Only GeometryScene's opt-in native static scene calls this in Stage 10.
    // No render pass, GPU commands, source cache or ECS state is mutated.
    struct StrataPreviewStats {
        uint64_t modelDraws=0, attempted=0, ready=0, rejected=0;
        uint64_t selectedClusters=0, fullyCulled=0, skippedUnsafeDraws=0;
    };
    void previewStrataModel(const ModelDraw& d, const strata::ModelAsset& staged,
                           const strata::GpuMetadataScene& pooled,
                           const std::string& sourceKey);
    StrataPreviewStats strataPreviewStats() const { return strataPreviewStats_; }
    // Explicit diagnostic view capture after beginScene, outside encoders.
    // Main and current near sun view only; auxiliary callers must supply
    // their own exact camera/dimensions rather than reuse the main view.
    size_t strataMetalIcbOriginalCount()const{return modelItems_.size();}
    bool strataSpatialDiagnosticPass(const gfx::Device& device,
        GpuIndexedPass pass,float errorPixels,uint32_t capacity,
        strata::GpuPassConfig& out) const;
    // Experimental bounded per-item native Metal PBR route. The caller retains
    // the staged source, selector and probe through the last GPU fence.
    // Queue after drawModel and before render; the renderer packs its own
    // exact instance/material state. Acceptance gates are independent.
    bool queueStrataMetalIcbProbe(strata::StrataMetalIcbProbe& probe,
        const strata::GpuClusterCulling& selector,const strata::GpuMetadataScene& owner,
        const std::string& sourceKey,const Model& source,const strata::ModelAsset& asset,
        const strata::GpuSceneInstance& instance,const strata::GpuPassConfig& pass,
        const strata::GpuSelectionSubmission& selection,bool selectionVerified,
        bool rasterVerified,bool costVerified);
    // Optional VT sampling for built-in model material shaders. Resolver
    // returns the physical atlas/page-table domain for a given model and
    // material; it must only query existing GPU allocations (render thread).
    // Shader Graph materials keep their existing texture slot contract.
    using ModelVirtualTextureResolver = std::function<bool(
        const Model&, const Material&, ModelVirtualTextureBinding&)>;
    void setModelVirtualTextureResolver(ModelVirtualTextureResolver resolver) {
        modelVirtualTextureResolver_ = std::move(resolver);
    }
    void clearModelVirtualTextureResolver() {
        modelVirtualTextureResolver_ = {};
    }
    bool resolveModelVirtualTexture(const Model& model,
                                    const Material& material,
                                    ModelVirtualTextureBinding& out) const {
        out = {};
        // A custom resolver must not resurrect a retired or stale tracked
        // base slot through its external VT domain.
        if(material.baseTex>=0&&size_t(material.baseTex)<model.images.size()&&
           !resolveMaterialImage(model,material,&Material::baseTex))return false;
        if (!modelVirtualTextureResolver_ ||
            !modelVirtualTextureResolver_(model,material,out) ||
            !out.valid()) {
            out = {};
            return false;
        }
        return true;
    }

    // Opt-in CPU cache of per-node rigid bind transforms for stationary objects
    // with stable persistentId. Does NOT cache visibility, LOD, materials or draws.
    struct StaticModelCacheStats {
        uint64_t hits = 0, rebuilds = 0, declined = 0, evicted = 0;
        size_t live = 0;
    };
    StaticModelCacheStats staticModelCacheStats() const {
        auto stats = staticModelCacheStats_;
        stats.live = staticModelCaches_.size();
        return stats;
    }
    // Invariant model eligibility is classified once per geometry revision
    // instead of traversing node and primitive arrays for every instance.
    struct StaticEligibilityStats {
        uint64_t hits = 0, misses = 0, evicted = 0;
        size_t live = 0;
    };
    StaticEligibilityStats staticEligibilityStats() const {
        auto stats = staticEligibilityStats_;
        stats.live = staticModelEligibility_.size();
        return stats;
    }
    // Call before/after in-place model geometry or bind-hierarchy edits, or
    // after an asset reload retaining the same model pointer and GPU handles.
    void invalidateStaticModelCaches() {
        clearCpuMdiRollingHistory(); // a full scene reload starts a new comparison window
        staticModelCaches_.clear();
        staticRenderPackets_.clear();
        staticModelEligibility_.clear();
        staticMaterialOwners_.clear();
        cpuMdiPages_.clear(); // reset page-specific costs on whole-scene reload
        cpuMdiAdaptive_ = {};
        autoCpuBatch_ = {};
        staticCrossPreflight_.release(); // retire temporary scene identities/capacity
        clearIndirectLayoutCaches(); // release borrowed primitive/model references
        staticRenderPacketBytes_ = 0;
        staticMaterialOwnerBytes_ = 0;
    }
    // Targeted cache retirement for native ECS entity destruction/streaming.
    // Invoke on the renderer thread before Model resources are released and
    // before starting another draw submission; no GPU resources are owned here.
    void invalidateStaticModelCache(uint64_t persistentId);
    void invalidateModelCachesFor(const Model* model);
    // Known renderer-owned CPU roots. Never dereference a borrowed
    // previous-scene Material pointer. False means unresolved replay/raw
    // table references, so a complete native root certificate is forbidden.
    // Returned spans are valid only until the next renderer mutation.
    bool appendGraphImageRoots(const Model& model,std::vector<std::span<const Material>>& roots) const;
    // Explicit host contract: final CPU submission and all replay/provenance
    // consumers of the scene are finished. Invalidates the old scene only,
    // never destroys GPU resources or waits for GPU completion.
    // Non-mutating preflight for hosts with more than one renderer. All
    // participants must agree before any previous-scene state is discarded.
    bool canDetachCompletedGraphImageReplay() const noexcept;
    bool detachCompletedGraphImageReplay() noexcept;
    // Explicit end-of-view CPU reader barrier, after render, resolvePostFx
    // and endPass. Keeps the primary VSM page owner/publication alive.
    // No new render or replay of this view is allowed before beginScene.
    bool detachCompletedSunVsmViewReplay() noexcept;
    // Hierarchical wind masks (WindRigShader.h). Scene wind drives every
    // rigged draw that does not supply its own vertexParameters; the debug
    // view (editors only) recolours rigged materials by part/depth/weight.
    void setSceneWind(const wind::SceneWind& value) { sceneWind_ = value; }
    const wind::SceneWind& sceneWind() const { return sceneWind_; }
    void setWindRigDebugView(wind::WindDebugView view) {
        if (view != windDebugView_) windDebugMaterials_.clear();
        windDebugView_ = view;
    }
    wind::WindDebugView windRigDebugView() const { return windDebugView_; }
    // Drop one shared material-owner signature before its native source is
    // replaced or destroyed. Existing packets automatically rebuild when the
    // owner returns with a new signature serial; other owners are unaffected.
    void invalidateSharedMaterialState(const Model* model, uint64_t materialOwnerKey);
    struct StaticRenderPacketStats {
        uint64_t hits = 0, rebuilds = 0, declined = 0, evicted = 0;
        size_t live = 0, retainedBytes = 0;
    };
    struct SharedMaterialStateStats {
        uint64_t hits = 0, misses = 0, evicted = 0;
        size_t live = 0, retainedBytes = 0;
    };
    SharedMaterialStateStats sharedMaterialStateStats() const {
        auto stats = sharedMaterialStateStats_;
        stats.live = staticMaterialOwners_.size();
        stats.retainedBytes = staticMaterialOwnerBytes_;
        return stats;
    }
    StaticRenderPacketStats staticRenderPacketStats() const {
        auto s = staticRenderPacketStats_;
        s.live = staticRenderPackets_.size();
        s.retainedBytes = staticRenderPacketBytes_;
        return s;
    }
    // Frame-local provenance of Renderer3D's ACTUAL drawModel geometry/LOD
    // decisions, taken after a source model was submitted to this scene.
    // It is pre-render submission data, NOT proof an eventual draw passed
    // GPU occlusion or pipeline compilation. Never cache pointers across
    // beginScene, asset republish or Device resource retirement.
    struct ModelViewPrimitive {
        const Model* model=nullptr;
        uint32_t nodeIndex=0,meshIndex=0,primitiveIndex=0;
        uint64_t drawInvocation=0; // one renderer drawModel() instance
        uint32_t firstIndex=0,indexCount=0;
        gfx::BufferHandle vertexOverride{};
        uint32_t vertexOverrideCount=0;
        bool visible=false,colourCandidate=false;
        bool gpuLodConditional=false,lodFade=false,batched=false;
        bool alternativeMeshLod=false;
        bool skinning=false,baked=false,shaderVertexOffset=false;
        bool translucent=false; // real colour-pass tint/material/flag classification
        bool customGpuStream=false;
        // Stage 7BA: exact sampled Mask state used by the normal colour
        // draw. No raw Material* escapes the frame. A later model/material
        // hot-reload must NOT silently alter VIVID's alpha/depth source.
        bool maskedMaterial=false,maskVertexColors=true;
        gfx::TextureHandle maskBaseTexture{};
        float maskAlpha=1.f,maskCutoff=.5f,maskUvRotation=0.f;
        float2 maskUvOffset{0,0},maskUvScale{1,1};
        mat4 world{};
    };
    struct ModelViewProvenance {
        uint64_t frameSerial=0;
        bool hasModel=false;
        bool complete=false; // false if renderer source view is unsuitable
        std::vector<ModelViewPrimitive> primitives;
    };
    // Source-owned introspection; no cached parallel picking scene database.
    // Does not dereference async data or issue RHI operations.
    ModelViewProvenance modelViewProvenance(const Model& model) const;
    // Stage 7AW: opt-in, frame-local record of *encoded main-colour*
    // indexed commands, not an extrapolation from staged ModelItems.
    // Only one queried model is tracked, avoiding a per-world audit cost.
    enum class ModelSubmissionKind : uint8_t {
        Direct, DirectInstanced, IndexedIndirect, GpuIndirect, GpuIcb
    };
    struct ModelSubmittedPrimitive {
        ModelViewPrimitive source{};
        ModelSubmissionKind kind=ModelSubmissionKind::Direct;
        uint8_t phase=0; // 1 opaque main, 2 blended, 4 transparent depth
        gfx::PipelineHandle pipeline{};
    };
    struct ModelSubmissionProvenance {
        uint64_t frameSerial=0;
        bool mainPassEncoded=false;
        bool truncated=false;
        std::vector<ModelSubmittedPrimitive> commands;
    };
    // Stage 7BA: at most 1 selected model + 4 candidate blockers.
    // Opt-in bounded, frame-local diagnostics; no global scene registry.
    // The producer supplies candidate model identities before staging
    // draws. Every unique pointer is borrowed only through this frame.
    static constexpr std::size_t kMaxTrackedSubmissionModels=5u;
    void trackModelSubmissionsMany(
        std::span<const Model* const> models) noexcept {
        trackedModelCount_=0;
        for(auto& model:trackedModels_)model=nullptr;
        modelSubmitted_.clear();
        modelSubmissionTruncated_=
            modelDrawInvocation_!=0 || modelSubmissionMainEncoded_ ||
            models.empty() || models.size()>trackedModels_.size();
        if(modelSubmissionTruncated_)return;
        for(const auto* model:models) {
            if(!model) {
                modelSubmissionTruncated_=true;
                return;
            }
            for(std::size_t i=0;i<trackedModelCount_;++i)
                if(trackedModels_[i]==model) {
                    modelSubmissionTruncated_=true;
                    return;
                }
            trackedModels_[trackedModelCount_++]=model;
        }
    }
    // Compatible with existing 7AW single and 7AZ paired callers.
    void trackModelSubmissions(const Model* model,
                               const Model* occluder=nullptr) noexcept {
        const std::array<const Model*,2> models{{model,occluder}};
        trackModelSubmissionsMany(
            std::span<const Model* const>(models.data(),
                                        occluder?2u:1u));
    }
    ModelSubmissionProvenance modelSubmissionProvenance(
        const Model& model) const;
    // Diagnostic, opt-in persistent scene upload stats. This staging path is
    // not yet bound to model shaders or used for GPU culling.
    struct PersistentSceneStats {
        uint32_t live = 0, ranges = 0, records = 0;
        size_t bytes = 0;
        bool gpuFrustumDispatched = false;
    };
    PersistentSceneStats persistentSceneStats() const { return persistentStats_; }
    struct GpuModelDrawStats {
        uint32_t eligible = 0, submitted = 0;
        uint32_t dynamicRigidEligible = 0, gpuLodEligible = 0;
        uint32_t gpuEncodedSubmissions = 0, gpuEncodedCommands = 0;
        uint32_t gpuIcbCandidates = 0, gpuIcbPrepared = 0;
        uint32_t gpuIcbRejected = 0, gpuIcbExecuteFailed = 0;
        uint32_t uploadedRecords = 0, uploadRanges = 0;
        size_t uploadBytes = 0;
        uint32_t preflightGroups = 0, batchCacheHits = 0, batchCacheMisses = 0;
        bool adaptiveInstancing = false;
        bool compacted = false, prepared = false;
        // Counts only successful Metal ICB executions, not GPU staging.
        uint32_t perCommandVtExecutions = 0, mixedVtExecutions = 0;
        // Host-accepted ICB submissions; actual GPU completion is async.
        uint32_t perCommandPbrSubmissions = 0, mixedPbrSubmissions = 0;
        uint32_t shaderGraphIcbSubmissions = 0, mixedGraphSourceSubmissions = 0;
    };
    GpuModelDrawStats gpuModelDrawStats() const {
        const auto upload = gpuModelCommandsReady_ ?
            gpuModelCommands_.uploadStats(gpuModelFrame_, gpuModelSubmission_) :
            GpuSceneDrawCommands::UploadStats{};
        return {gpuModelEligible_, gpuModelDrawn_,
                gpuModelDynamicEligible_, gpuModelLodEligible_,
                gpuEncodedDrawCalls_, gpuEncodedCommands_,
                gpuIcbCandidates_, gpuIcbPrepared_,
                gpuIcbRejected_, gpuIcbExecuteFailed_,
                upload.records, upload.ranges, upload.bytes,
                gpuPreflightGroups_, gpuBatchCacheHits_, gpuBatchCacheMisses_,
                gpuAdaptiveInstancingFallback_,
                gpuModelCommandsReady_ && gpuModelCommands_.compactedReady(gpuModelFrame_, gpuModelSubmission_),
                gpuModelCommandsReady_,
                gpuIcbPerCommandVtExecuted_, gpuIcbMixedVtExecuted_,
                gpuIcbPerCommandPbrSubmitted_, gpuIcbMixedPbrSubmitted_,
                gpuIcbGraphSubmitted_, gpuIcbMixedGraphSubmitted_};
    }
    void render(const gfx::PassDesc& screenPass, PostProcess* post = nullptr); // shadow pass + opens the main pass and draws everything
    // With a post hook: ends the scene pass, runs the effects into screenPass (left open). No-op otherwise.
    // Call after everything that belongs to the 3D scene (particles), before UI.
    void resolvePrisma(); // canonical image processing resolve; leaves UI pass open
    // Frame sections (render .. resolvePrisma): the GPU pass label (Device::setGpuPassLabel) and the CPU
    // time of each section. A frame whose render + resolve CPU time exceeds AIVERSE_RENDER_SLOW_MS (default
    // 100) prints its section breakdown to stderr ("[render] slow frame ..."); last frame: renderSections().
    struct RenderSection { const char* name = ""; double ms = 0; };
    const std::vector<RenderSection>& renderSections() const { return renderSections_; }
    void section(const char* name);
private:
    void cpuSection(const char* name); // subdivide CPU timings without relabeling GPU encoders
    void closeSections();
    std::vector<RenderSection> renderSections_;
    const char* sectionName_ = nullptr;
    std::chrono::steady_clock::time_point sectionStart_{};
public:
    // One-shot consumer of real main depth, after its writer ends, only on
    // the offscreen post-process path. Callback must finish any compute pass.
    using SceneDepthConsumer=std::function<void(gfx::Device&,gfx::TextureHandle,const mat4&,float3)>;
    void consumeResolvedSceneDepth(SceneDepthConsumer fn){sceneDepthConsumer_=std::move(fn);}
    // Presentation-only camera cut / teleport / view replacement hooks.
    // Invalidating a view keeps GPU target allocations but discards all
    // previous transform and deformation history. No ECS mutation.
    void resetObjectMotionHistory(uint64_t viewId);
    void resetAllObjectMotionHistory();
    // Explicit view closure after GPU-idle synchronization. NEVER call while
    // submissions referencing the view textures can still be in flight.
    void releaseObjectMotionViewAfterGpuIdle(uint64_t viewId);
    // Optional non-blocking GPU-lifetime path. Fence tokens MUST be issued
    // by the backend for the last GPU submission that may use a texture.
    // Never use CPU frameSerial() or a guessed frame delay as completion.
    void setObjectMotionSubmittedFence(uint64_t lastSubmittedFence) {
        motionLastSubmittedFence_ = lastSubmittedFence;
    }
    void retireObjectMotionView(uint64_t viewId, uint64_t lastSubmittedFence = 0);
    // Call at the end of a host frame with ALL live presentation camera IDs.
    // Retire orphaned per-view motion targets behind backend submission fence
    // (or quarantine until confirmed idle if the backend supplies no token).
    // Cameras sharing pixel dimensions remain independent by ID.
    size_t retireUnregisteredObjectMotionViews(
        const std::vector<uint64_t>& liveViewIds);
    size_t collectCompletedObjectMotion(uint64_t completedGpuFence);
    // Valid only after the host has explicitly confirmed GPU idle.
    size_t drainObjectMotionAfterGpuIdle();
    struct ObjectMotionStats {
        uint64_t viewId = 0;
        uint32_t rigidInstances = 0;
        uint32_t rigidDraws = 0;
        uint32_t cutoutDraws = 0;
        uint32_t skinnedDraws = 0;
        uint32_t bakedDraws = 0;
        uint32_t reactiveDraws = 0;
        uint32_t reactiveAnimatedDraws = 0;
        uint32_t reactiveCallbacks = 0; // invoked by the current-frame mask pass
        uint32_t reactiveCallbacksDropped = 0; // scene/post/depth or pipeline unavailable
        uint32_t reactiveMeshDraws = 0; // includes unit water sheets
        uint32_t cutoutReactiveDraws = 0; // per-pixel alpha cutout on rigid/animated
        uint32_t dissolveReactiveDraws = 0; // current-deformed object-space discard
        uint32_t actorRevealReactiveDraws = 0; // camera-local aperture mask
        uint32_t lodReactiveDraws = 0;
        uint32_t rejected = 0;
        bool submitted = false; // actual object velocity draw, NEVER reactive-only
        bool velocitySeedOnly = false; // cut/first/resize, do not fabricate prior pose
        bool reactiveSubmitted = false; // independent current-frame mask encoded
    };
    const ObjectMotionStats& objectMotionStats() const { return objectMotionStats_; }
    struct MotionRetirementStats {
        size_t liveViews = 0;
        size_t fencedTextures = 0;
        size_t unfencedTextures = 0;
        uint64_t knownPendingBytes = 0;
        uint64_t lastGpuCompletedFence = 0;
    };
    MotionRetirementStats motionRetirementStats() const;
    // Read-only lower-bound of GPU resources owned DIRECTLY by Renderer3D.
    // Unique texture/buffer handles are counted once, including scene
    // capture aliases and per-view motion buffers; deferred motion is
    // reported separately. Excludes externally owned Model/Material assets,
    // External Model/Material assets and PRISMA are always excluded;
    // LightSystem, scene upload, culling and GPU-authored pools are included
    // via their exclusive owner telemetry, never through borrowed aliases.
    struct ResidentMemoryStats {
        uint64_t liveTextureKnownBytes = 0;
        uint64_t liveBufferKnownBytes = 0;
        uint64_t sceneCaptureKnownBytes = 0;
        uint64_t objectMotionKnownBytes = 0;
        uint64_t pendingMotionKnownBytes = 0;
        // Subowners not part of the direct Renderer3D handle list; each
        // owns disjoint allocations and must not include borrowed assets.
        uint64_t lightSystemKnownBytes = 0;
        uint64_t persistentUploadKnownBytes = 0;
        uint64_t persistentCullKnownBytes = 0;
        uint64_t gpuAuthoredKnownBytes = 0;
        size_t liveTextures = 0, liveBuffers = 0;
        size_t unknownTextures = 0, unknownBuffers = 0;
        size_t multiVersionBuffers = 0;
    };
    ResidentMemoryStats residentMemoryStats() const;
    // Generic presentation-only reactive-mask hook for water, particles and
    // user render modules. Register AFTER beginScene() and BEFORE resolvePrisma().
    // Called once with the reactive RGBA8 render pass already open. The callback
    // only submits draws (do not beginPass/endPass), writes R=coverage [0..1],
    // binds its own pipeline/buffers and may sample the READ-ONLY scene depth.
    // Prefer blending which preserves earlier coverage; keep all owned GPU
    // resources alive through resolvePrisma. Zero callbacks => no extra pass.
    using MotionReactiveDraw = std::function<void(gfx::Device&, gfx::TextureHandle sceneDepth,
                                                   int width, int height)>;
    void addMotionReactiveDraw(MotionReactiveDraw fn) {
        if (fn) motionReactiveDraws_.push_back(std::move(fn));
    }
    // Frame-scoped display-referred draws after PRISMA resolve and before UI.
    // Callback only submits to the open output pass, with original scene depth
    // available read-only. Width/height describe OUTPUT pixels (depth UV is normalized).
    // Returns false without an active postprocessor: the host must use its LDR path.
    using DisplayDraw = MotionReactiveDraw;
    bool addDisplayDraw(DisplayDraw fn) {
        if(!post_ || !resolvedDepthSource_.valid() || !fn)return false;
        displayDraws_.push_back(std::move(fn));return true;
    }
    void resolvePostFx() { resolvePrisma(); } // legacy API
    // Extra renderers (sprites, tiles) that draw with their own pipelines inside the main pass: run
    // after opaque and translucent meshes, before overlays (fog of war stays on top).
    // Cleared by beginScene.
    using CustomDraw = std::function<void(gfx::Device&)>;
    void drawCustom(CustomDraw fn) { custom_.push_back(std::move(fn)); }
    // Opt-in opaque scene colour for custom draws that refract what is behind them (LIQUA liquids): between
    // beginScene and render, asks this frame's main view to capture its opaque pass (the same capture NEREID water
    // uses). Inside drawCustom callbacks of that frame, opaqueCaptureColor() is that colour target (same size as
    // the main pass); an invalid handle when the capture could not be taken (draw without refraction then).
    void requestOpaqueCapture() { customCaptureDemand_ = true; }
    gfx::TextureHandle opaqueCaptureColor() const { return customCaptureTaken_ ? sceneColor_ : gfx::TextureHandle{}; }
    // Depth of the same capture, 0..1 as the main pass keeps it; valid together with the colour.
    gfx::TextureHandle opaqueCaptureDepth() const { return customCaptureTaken_ ? sceneDepth_ : gfx::TextureHandle{}; }
    // Inside a custom draw: bind what the lit shaders share (U1 frame, U2 + tex1 point lights, tex0
    // shadow map), so custom lit shaders built on AIVERSE_*_SHADOW / AIVERSE_*_LIGHTS get the same lighting.
    void bindLitFrame();
    // Custom material passes that share U1 and the sun shadow filter but
    // own U2 / texture slot 1 themselves. Call inside an active custom draw.
    // Snapshot exact U1 for a replayable opaque source. Keep a fixed
    // bounded byte buffer to avoid allocating a new frame uniform per draw.
    struct CustomSunFrame {
        std::array<uint8_t,4096> bytes{};
        size_t size=0;
        uint64_t fence=0;
        gfx::TextureHandle shadow{};
        bool hardwareCompare=false;
    };
    void bindCustomSunFrame(CustomSunFrame* snapshot=nullptr) {
        uploadFrameUniforms(false,snapshot);bindShadowMap(0);
    }
    bool rebindCustomSunFrame(const CustomSunFrame& snapshot);
    // Opaque custom renderers (terrain): run first in the main pass, before meshes and models, so
    // translucent meshes (water) blend over them. Same lifetime rules as drawCustom.
    // Optional per-view native surface callbacks for LumaWeave:
    // - Material: RGBA16F (linear diffuse base RGB, metallic A)
    // - Surface:  RGBA16F (signed world normal XYZ, roughness A)
    // Both callbacks must draw the EXACT same frontmost opaque geometry and
    // depth as their main scene submission; they never execute on default
    // PostProcess paths that did not request the corresponding receiver pass.
    // Call after beginScene; callbacks are cleared automatically next beginScene.
    void drawCustomMaterialReceiver(CustomDraw fn) {
        customMaterialReceiver_.push_back(std::move(fn));
    }
    void drawCustomSurfaceReceiver(CustomDraw fn) {
        customSurfaceReceiver_.push_back(std::move(fn));
    }
    // Audited custom producer, not a global customSourcesCertified bypass.
    // Always queue the ordinary draw. During automatic AO the indexed
    // sources must describe its complete opaque domain. Replay writes
    // identical HDR colour, oct normal and indirect diffuse in the existing
    // three-attachment depth-equal, read-only-depth pass.
    using CustomAoReplay=std::function<bool(gfx::Device&)>;
    void drawCustomOpaqueAo(CustomDraw draw,std::span<const RtSourceItem> sources,
                            CustomAoReplay replay);
    // Audited non-occluding background: depth writes disabled.
    void drawCustomAoBackground(CustomDraw draw);
    // Register the three ordinary opaque passes as one checked group.
    // The consumer gets actual encode evidence before resolve; absent
    // target/pass, wrong post, duplicate callback or failed draw refuses it.
    bool drawCheckedSurfaceReceivers(const PostProcess* post,CheckedSurfaceReceiverPlan plan,
            std::function<bool(gfx::Device&)> colour,
            std::function<bool(gfx::Device&)> material,
            std::function<bool(gfx::Device&)> surface) {
        if(!post||!plan.valid()||post->planCheckedSurfaceReceivers(plan.geometryRevision)!=plan||
           !colour||!material||!surface||modelSubmissionMainEncoded_||
           customOpaque_.size()>=macro::maxSelectedOpaqueCommands||
           !checkedReceiverFrame_.begin(plan))return false;
        checkedReceiverPost_=post;
        auto wrap=[this](CheckedSurfacePass pass,std::function<bool(gfx::Device&)> fn){
            return [this,pass,fn=std::move(fn)](gfx::Device& d){
                // If the negotiated target is not HDR, these pipelines
                // cannot safely encode. Failure stays a diagnostic error.
                const bool ok=hdrFrame_&&fn(d)&&d.gpuHealthy();
                checkedReceiverFrame_.encoded(pass,ok&&post_==checkedReceiverPost_);
                if(!ok||post_!=checkedReceiverPost_)++customAuxiliaryStats_.receiverFailed;
                ++customAuxiliaryStats_.receiverAttempted;
            };
        };
        drawCustomOpaque(wrap(CheckedSurfacePass::Colour,std::move(colour)));
        drawCustomMaterialReceiver(wrap(CheckedSurfacePass::Material,std::move(material)));
        drawCustomSurfaceReceiver(wrap(CheckedSurfacePass::Surface,std::move(surface)));
        return true;
    }
    using CustomOpaqueRecord=std::function<bool(macro::SelectedOpaqueCommand)>;
    using ReplayableCustomOpaqueDraw=std::function<bool(gfx::Device&,const CustomOpaqueRecord&)>;
    using ReplayableCustomOpaqueBind=std::function<bool(
        gfx::Device&,const macro::TileReplayContext&,const macro::SelectedOpaqueCommand&)>;
    void drawCustomOpaque(CustomDraw fn) {customOpaque_.push_back({std::move(fn),{}, {}});}
    // Checked ordinary opaque extension. Remains a MACRO replay blocker.
    bool drawCustomOpaqueChecked(std::function<bool(gfx::Device&)> fn) {
        if(!fn||modelSubmissionMainEncoded_||customOpaque_.size()>=macro::maxSelectedOpaqueCommands)return false;
        drawCustomOpaque([this,fn=std::move(fn)](gfx::Device& d){
            ++customAuxiliaryStats_.opaqueAttempted;
            if(!fn(d)||!d.gpuHealthy())++customAuxiliaryStats_.opaqueFailed;
        });
        return true;
    }
    bool customLocalSurfaceLightingAllowed(const PostProcess* expected,gfx::PixelFormat format)const {
        return dev_&&dev_->gpuHealthy()&&post_==expected&&
            !surfaceGBufferRequested_&&!dynamicGiAtlas_.valid()&&!rtReflectionsFrame_&&
            !rayTracingSceneEnabled()&&!modelReflections()&&
            (!post_||(post_->supportsLegacyLocalSurfaceLighting()&&
                !post_->wantsMaterialReceiverPass()&&!post_->wantsSurfaceReceiverPass()&&
                !post_->wantsSurfaceGBuffer()&&!post_->wantsRayTracedReflections()&&
                !post_->wantsObjectMotionVectors()&&!post_->temporalColorResolve()&&!post_->temporalShadowResolve()))&&
            (hdrFrame_?gfx::PixelFormat::RGBA16F:gfx::PixelFormat::RGBA8)==format;
    }
    // Exact static-surface continuity; not an object velocity overlay.
    bool drawStaticSurfaceOpaque(const PostProcess* post,StaticSurfaceHistoryKey key,
            std::function<bool(gfx::Device&)> fn) {
        if(!post||!post->supportsStaticSurfaceHistory()||!fn||modelSubmissionMainEncoded_||
           (staticSurfacePost_&&staticSurfacePost_!=post))return false;
        const auto id=staticSurfaceFrame_.add(std::move(key));if(!id)return false;
        staticSurfacePost_=post;
        drawCustomOpaque([this,id=*id,fn=std::move(fn)](gfx::Device& d){
            const bool ok=fn(d);
            staticSurfaceFrame_.encoded(id,ok&&d.gpuHealthy()&&hdrFrame_&&post_==staticSurfacePost_);
        });
        return true;
    }
    // Same ordering and lifetime as drawCustomOpaque. Record only actual
    // encoded index ranges. The binder must never draw or reselect LOD.
    // Unknown custom draws still block the complete scene inventory.
    bool drawCustomOpaqueReplayable(ReplayableCustomOpaqueDraw draw,ReplayableCustomOpaqueBind bind) {
        if(!draw||!bind||modelSubmissionMainEncoded_||
           customOpaque_.size()>=macro::maxSelectedOpaqueCommands)return false;
        customOpaque_.push_back({{},std::move(draw),std::move(bind)});return true;
    }
    bool macroTileReplayRequested() const noexcept {
        return bool(macroOpaqueTilePass_)&&!modelSubmissionMainEncoded_;
    }
    gfx::PixelFormat macroTileReplaySampleFormat() const noexcept {
        return macroOpaqueTileSampleFormat_;
    }
    // Optional rigid-model feedback. Animated/skinned/morphed model
    // primitives require a matching deformation pipeline and are excluded
    // until such a pipeline is registered. Callback supplies UV/material
    // uniforms for the exact visible primitive and world transform.
    using FeedbackModelBinder = std::function<bool(
        gfx::Device&, const Model&, const Primitive&, const Material&,
        const mat4&)>;
    void setVirtualTextureModelFeedback(gfx::PipelineHandle pipeline,
                                        FeedbackModelBinder binder) {
        feedbackModelPipeline_ = pipeline;
        feedbackModelBinder_ = std::move(binder);
    }
    void clearVirtualTextureModelFeedback() {
        feedbackModelPipeline_ = {};
        feedbackModelBinder_ = {};
        clearVirtualTextureMaskedModelFeedback();
        clearVirtualTextureLodModelFeedback();
        clearVirtualTextureMaskedLodModelFeedback();
        clearVirtualTextureDeformedModelFeedback();
    }

    // Optional material-aware pipeline for alpha-masked rigid models.
    // This pipeline MUST discard fragments using the same alpha texture,
    // UV transform and cutoff as the regular model material shader.
    // Without this explicit pipeline, masked geometry is excluded.
    void setVirtualTextureMaskedModelFeedback(
        gfx::PipelineHandle pipeline, FeedbackModelBinder binder) {
        feedbackMaskedModelPipeline_ = pipeline;
        feedbackMaskedModelBinder_ = std::move(binder);
    }
    void clearVirtualTextureMaskedModelFeedback() {
        feedbackMaskedModelPipeline_ = {};
        feedbackMaskedModelBinder_ = {};
    }

    // Optional LOD-crossfade feedback variant. The renderer must use the
    // exact same per-fragment dither/coverage function and thresholds as
    // its visible model pass; otherwise the pages would be overrequested.
    // The callback receives the incoming/outgoing selection explicitly.
    // RHI fragments use pixel centers; preserve alignment with the scene
    // 4x4 ordered-dither grid when feedback and scene sizes differ.
    struct FeedbackPixelGrid {
        float scaleX = 1.0f, scaleY = 1.0f;
        float offsetX = 0.0f, offsetY = 0.0f;
    };
    FeedbackPixelGrid feedbackPixelGrid(const gfx::VirtualTextureFeedbackPass& pass) const {
        const float sx = pass.width() > 0 && sceneW_ > 0 ?
            float(sceneW_) / float(pass.width()) : 1.0f;
        const float sy = pass.height() > 0 && sceneH_ > 0 ?
            float(sceneH_) / float(pass.height()) : 1.0f;
        return {sx, sy, 0.5f * (1.0f - sx), 0.5f * (1.0f - sy)};
    }
    using FeedbackLodBinder = std::function<bool(
        gfx::Device&, const Model&, const Primitive&, const Material&,
        const mat4&, float threshold, bool invert,
        const FeedbackPixelGrid&)>;
    void setVirtualTextureLodModelFeedback(
        gfx::PipelineHandle pipeline, FeedbackLodBinder binder) {
        feedbackLodModelPipeline_ = pipeline;
        feedbackLodModelBinder_ = std::move(binder);
    }
    void clearVirtualTextureLodModelFeedback() {
        feedbackLodModelPipeline_ = {};
        feedbackLodModelBinder_ = {};
    }

    // Combined alpha-test + LOD dither feedback variant. The binder must
    // reproduce both the base-color alpha cutoff and screen-space LOD
    // coverage of the main material shader.
    void setVirtualTextureMaskedLodModelFeedback(
        gfx::PipelineHandle pipeline, FeedbackLodBinder binder) {
        feedbackMaskedLodModelPipeline_ = pipeline;
        feedbackMaskedLodModelBinder_ = std::move(binder);
    }
    void clearVirtualTextureMaskedLodModelFeedback() {
        feedbackMaskedLodModelPipeline_ = {};
        feedbackMaskedLodModelBinder_ = {};
    }

    // Deformed model feedback is submitted through a dedicated callback,
    // because skinning palettes, baked animation and morph targets use
    // distinct vertex layouts and GPU resources. The callback must draw
    // the same deformed silhouette as the visible model pass.
    struct FeedbackDeformedModel {
        const Model& model;
        const Primitive& primitive;
        const Material& material;
        const mat4& world;
        int32_t jointOffset;
        int32_t morphOffset;
        bool baked;
        float4 animation;
        float lodThreshold;
        bool lodInvert;
        uint32_t firstIndex;
        uint32_t indexCount;
        uint32_t gpuFirstIndex;
        int32_t gpuBaseVertex;
        FeedbackPixelGrid pixelGrid;
        const std::vector<float>& jointData;
        const std::vector<float>& morphData;
    };
    using FeedbackDeformedModelDraw = std::function<bool(
        gfx::Device&, const FeedbackDeformedModel&)>;
    void setVirtualTextureDeformedModelFeedback(
        FeedbackDeformedModelDraw draw) {
        feedbackDeformedModelDraw_ = std::move(draw);
    }
    void clearVirtualTextureDeformedModelFeedback() {
        feedbackDeformedModelDraw_ = {};
    }

    // Per-scene feedback producers for terrain, foliage and procedural
    // renderers that do not use the immediate Mesh queue. Each producer
    // binds its own compatible feedback pipeline, geometry and uniforms.
    // Unlike the main scene's CustomDraw, these callbacks execute only
    // when renderVirtualTextureFeedback() is explicitly invoked.
    using FeedbackCustomDraw = std::function<bool(gfx::Device&)>;
    void drawCustomFeedback(FeedbackCustomDraw fn) {
        if (fn) customFeedback_.push_back(std::move(fn));
    }

    // Must be called after beginScene/geometry submission and outside
    // any render pass. This combines the regular opaque mesh queue with
    // custom terrain/foliage feedback producers in one depth-tested pass.
    // ModelItem geometry still requires its own feedback bridge.
    bool renderVirtualTextureFeedback(
        gfx::VirtualTextureFeedbackPass& pass,
        gfx::PipelineHandle meshPipeline,
        const FeedbackMeshBinder& bind) {
        std::vector<gfx::VirtualTextureFeedbackDraw> meshes;
        if (!collectMeshFeedbackDraws(meshes,meshPipeline,bind)) return false;
        const auto pixelGrid = feedbackPixelGrid(pass);
        return pass.renderAndCapture([&](gfx::Device& device) {
            for (const auto& draw : meshes) {
                device.setPipeline(draw.pipeline);
                device.setVertexBuffer(draw.vertexBuffer,draw.vertexOffset);
                device.setIndexBuffer(draw.indexBuffer,draw.indexOffset);
                if (draw.prepare && !draw.prepare(device)) return false;
                device.drawIndexed(draw.count,draw.first,draw.baseVertex,draw.instances);
            }
            if ((feedbackModelPipeline_.valid() && feedbackModelBinder_) ||
                (feedbackMaskedModelPipeline_.valid() && feedbackMaskedModelBinder_) ||
                (feedbackLodModelPipeline_.valid() && feedbackLodModelBinder_) ||
                (feedbackMaskedLodModelPipeline_.valid() && feedbackMaskedLodModelBinder_) ||
                feedbackDeformedModelDraw_) {
                for (const auto& item : modelItems_) {
                    if (!item.inView || !item.model ||
                        !item.prim || !item.mat || !item.indexCount ||
                        !item.model->vb.valid() || !item.model->ib.valid() ||
                        item.tint.w < 0.99f || item.dissolve > 0.0f ||
                        alphaBlended(item.mat->alpha) ||
                        item.mat->transparent ||
                        item.materialRole == 1 || item.shadowRole == 2)
                        continue;
                    if (!item.rigid || item.joints >= 0 ||
                        item.baked || item.morph >= 0) {
                        if (!feedbackDeformedModelDraw_) continue;
                        const FeedbackDeformedModel info{
                            *item.model,*item.prim,*item.mat,item.world,
                            item.joints,item.morph,item.baked,item.anim,
                            item.lodThreshold,item.lodInvert,
                            item.firstIndex,item.indexCount,
                            item.model->gpuFirstIndex,
                            int32_t(item.model->gpuBaseVertex),
                            pixelGrid,jointData_,morphData_};
                        if (!feedbackDeformedModelDraw_(device,info))
                            return false;
                        continue;
                    }
                    const bool masked = item.mat->alpha == AlphaMode::Mask;
                    const bool fading = item.lodThreshold < 1.0f;
                    const auto pipeline = masked && fading ?
                        feedbackMaskedLodModelPipeline_ :
                        fading ? feedbackLodModelPipeline_ :
                        masked ? feedbackMaskedModelPipeline_ : feedbackModelPipeline_;
                    if (!pipeline.valid()) continue;
                    device.setPipeline(pipeline);
                    device.setVertexBuffer(item.model->vb);
                    device.setIndexBuffer(item.model->ib);
                    if (fading) {
                        const auto& lodBinder = masked ?
                            feedbackMaskedLodModelBinder_ : feedbackLodModelBinder_;
                        if (!lodBinder ||
                            !lodBinder(device,*item.model,
                                *item.prim,*item.mat,item.world,
                                item.lodThreshold,item.lodInvert,pixelGrid))
                            return false;
                    } else {
                        const auto& binder = masked ? feedbackMaskedModelBinder_
                                                    : feedbackModelBinder_;
                        if (!binder ||
                            !binder(device,*item.model,*item.prim,
                                    *item.mat,item.world))
                            return false;
                    }
                    device.drawIndexed(item.indexCount,
                        item.firstIndex + item.model->gpuFirstIndex,
                        int32_t(item.model->gpuBaseVertex));
                }
            }
            for (const auto& custom : customFeedback_)
                if (!custom(device)) return false;
            return true;
        });
    }

    // Opt-in automatic feedback submission during Renderer3D::render(),
    // after shadow passes and before the main scene pass begins.
    // The feedback pass and its GPU resources must outlive this renderer.
    // Only enable when the owning application has initialized the pass
    // and configured a compatible material feedback pipeline.
    void setVirtualTextureFeedback(
        gfx::VirtualTextureFeedbackPass* pass,
        gfx::PipelineHandle meshPipeline,
        FeedbackMeshBinder binder) {
        feedbackPass_ = pass;
        feedbackMeshPipeline_ = meshPipeline;
        feedbackMeshBinder_ = std::move(binder);
    }
    void clearVirtualTextureFeedback() {
        feedbackPass_ = nullptr;
        feedbackMeshPipeline_ = {};
        feedbackMeshBinder_ = {};
        clearVirtualTextureModelFeedback();
    }

    // Optional owner-thread scheduler for multiple independent VT feedback
    // domains. Invoked after shadows and before the main scene pass starts.
    // When installed it takes precedence over the single feedbackPass_.
    // Must be detached before destroying the scheduler/captured resources.
    using VirtualTextureFeedbackScheduler = std::function<void(Renderer3D&)>;
    void setVirtualTextureFeedbackScheduler(VirtualTextureFeedbackScheduler fn) {
        feedbackScheduler_ = std::move(fn);
    }
    void clearVirtualTextureFeedbackScheduler() { feedbackScheduler_ = {}; }

    // Extra shadow casters (sprites): run inside the sun shadow pass (only when shadows are on) with
    // the target bound; draw depth with lightViewProj(). Same lifetime rules as drawCustom.
    void drawCustomShadow(CustomDraw fn) { customShadow_.push_back(std::move(fn)); }
    // Separate checked auxiliary passes; legacy sun casters and ordinary
    // custom opaque draws never become spot/mirror draws implicitly.
    using CheckedCustomDepthDraw=std::function<bool(gfx::Device&)>;
    using CheckedCustomColourDraw=std::function<bool(gfx::Device&,gfx::PixelFormat)>;
    void drawCustomSpotShadow(CheckedCustomDepthDraw fn) {
        if(fn)customSpotShadow_.push_back(std::move(fn));
    }
    void drawCustomPlanarMirror(CheckedCustomColourDraw fn) {
        if(fn)customPlanarMirror_.push_back(std::move(fn));
    }
    struct CustomAuxiliaryStats {
        uint32_t spotAttempted=0,spotFailed=0,mirrorAttempted=0,mirrorFailed=0;
        uint32_t opaqueAttempted=0,opaqueFailed=0;
        uint32_t receiverAttempted=0,receiverFailed=0;
    };
    const CustomAuxiliaryStats& customAuxiliaryStats()const noexcept{return customAuxiliaryStats_;}
    const mat4& lightViewProj() const { return lightViewProj_; }
    const Camera3D& camera() const { return cam_; }
    float4 actorReveal{}; // world-space actor centre + aperture radius, zero disables

    // Traced lighting ("trace" tier, Renderer3DTrace.cpp): sun rays marched over the terrain height
    // field (long soft shadows of cliffs and mountains, every lit shader) and screen-space
    // reflections on water. On by default with High shadows; AIVERSE_TRACE=off|on overrides.
    void setTraceEnabled(bool on) { traceWanted_ = on; }
    void setModelReflectionsEnabled(bool on) { modelReflections_ = on; }
    // Ray of those screen-space reflections (water and glossy models, Shaders.h AIVERSE_*_SSR): length
    // and thickness behind a surface in world units, screen steps 4..64. While the frame's PRISMA
    // settings hold a "screenSpaceReflections" effect, its maxDistance/thickness/steps win (one
    // recipe for both paths). Invalid values are ignored.
    void setScreenReflections(float maxDistance, float thickness, int steps) {
        if (std::isfinite(maxDistance) && maxDistance > 0.f) ssrDistance_ = std::min(maxDistance, 1000.f);
        if (std::isfinite(thickness) && thickness > 0.f) ssrThickness_ = std::min(thickness, 20.f);
        if (steps > 0) ssrSteps_ = std::clamp(steps, 4, 64);
    }
    float screenReflectionDistance() const { return ssrDistance_; }
    float screenReflectionThickness() const { return ssrThickness_; }
    int screenReflectionSteps() const { return ssrSteps_; }
    // Forward model SSR this frame: enabled and not replaced by the RT reflections of the post chain.
    bool modelReflections() const { return modelReflections_ && !rtReflectionsFrame_; }
    // ---- Shared surface G-buffer (SurfaceGBuffer.h, rt/materials stage 3). Requested by this flag
    // (RT reflection pass, tools) or by the frame's PostProcess (PRISMA SSR surfaceGBuffer = 1).
    // Written only for HDR post frames on devices with render-target (MRT) passes: the main pass is
    // split around the opaque model draw (load colour/depth, clear the G-buffer). Released as soon as
    // nobody requests it.
    void setSurfaceGBufferRequested(bool on) { surfaceGBufferRequested_ = on; }
    bool surfaceGBufferRequested() const { return surfaceGBufferRequested_; }
    struct SurfaceGBufferStatus {
        bool requested = false, written = false;
        int width = 0, height = 0;
        std::string reason;   // why a requested G-buffer was not written
        bool aoReplayRequested{},aoReplayEncoded{};
        uint32_t aoReplayDraws{};uint64_t aoReplayTriangles{};
        std::string aoReplayReason;
    };
    // Valid after render() for the frame that wrote it (also handed to PostProcess::acceptSurfaceGBuffer).
    gfx::TextureHandle surfaceGBuffer() const { return surfaceGBufferStatus_.written ? surfaceGBuffer_ : gfx::TextureHandle{}; }
    const SurfaceGBufferStatus& surfaceGBufferStatus() const { return surfaceGBufferStatus_; }
    // ---- RT material tables (RtMaterials.h) built from the RtScene of the last render(): one draw
    // object per TLAS instance, row = RtScene userId (TLAS custom index). Empty when the scene is off.
    void rayTracingDrawObjects(std::vector<rt::RtDrawObject>& out) const;
    // Every TLAS instance of the last render() with its source (rt/phantoms diagnostics): row (TLAS custom index =
    // RtScene userId; the RT debug views colour row r with rtDebugInstanceColor(r)), model path / node / mesh /
    // material names, why it was added (RtSourceOrigin), mask and world bounds. Valid while the drawn models live.
    struct RtInstanceInfo {
        uint32_t row = 0;
        uint64_t objectId = 0;
        std::string origin, model, node, mesh, material;
        uint8_t mask = 0;
        bool deforming = false, transparent = false;
        float boundsMin[3] = {0, 0, 0}, boundsMax[3] = {0, 0, 0};   // world, from the object-space source bounds
        uint32_t triangles = 0;
    };
    std::vector<RtInstanceInfo> rayTracingInstanceInfo() const;
    // RT reflections (RtReflections.h): what the last render() published to the post chain.
    const RtFrameResources* rayTracingFrame() const { return rtFrame_.get(); }
    const rt::RtSceneTables* rayTracingTables() const { return rtTables_.get(); }
    bool traceEnabled() const { return traceWanted_; }
    bool traceActive() const;                              // this frame: wanted, High shadows, height field bound
    static bool defaultTraceFor(const gfx::Device& dev, bool mobile);
    void setHeightField(const HeightField& hf) { heightField_ = hf; }   // the terrain renderer owns the texture
    const HeightField& heightField() const { return heightField_; }
    // Inside a custom lit draw (terrain): bind the height field for AIVERSE_*_TRACE_AT(slot).
    void bindTrace(int textureSlot);
    bool ssrActive() const { return ssrThisFrame_; }       // the scene targets are bound this frame (water SSR)
    const NereidWaveLodDecision& nereidCaptureDecision() const { return captureDecision_; }
    const NereidCaptureTransferStats& nereidCaptureTransferStats() const { return captureTransferStats_; }
    const NereidRippleAtlasStats& nereidRippleAtlasStats()const{return rippleAtlasStats_;}
    bool nereidRippleSelectionRequested()const{return rippleSelectionShader_&&rippleAtlasPipe_.valid();}
    // Optional measured host load for the current view. Set after beginScene;
    // missing/invalid samples remain unknown, not fabricated utilization.
    void setNereidRippleSchedulerLoad(RippleSchedulerLoad load){rippleSchedulerLoad_=load;}
    // Host applies one immutable quality tier after beginScene, per view.
    void setNereidWaterTier(NereidWaterTier tier){waterGovernorBudget_=nereidWaterBudget(tier);}
    // Host-provided per-view presentation budget, including transition values.
    void setNereidWaterBudget(const NereidWaterBudget& budget){waterGovernorBudget_=budget;}
    const NereidWaterBudget& nereidWaterGovernorBudget()const{return waterGovernorBudget_;}
    // True once the dual fresh-reflection pipeline is compiled for the current target format
    // (prepared after the first reflected NEREID water surface, before any transition needs it).
    bool nereidDualReflectionWarm()const{return nereidDualReflectionWarm_;}
    // Soft resident-cache budget, applied on the next successful capture.
    // Zero retains only the current full-size pair; retired GPU memory is separate.
    void setSceneCaptureCacheBudget(uint64_t bytes) { sceneCaptureCacheBudget_=bytes; }
    // Independent diagnostic switches permit transfer-only or demand-only A/B.
    void setNereidCaptureTransferDisabled(bool off) { captureTransferDisabled_=off; }
    void setNereidCaptureDemandDisabled(bool off) { captureDemandDisabled_=off; }
    // Diagnostic only: retain water capture demand, skip only translucent NEREID
    // mesh draws in the main view. Never enable for a gameplay or visual capture.
    void setNereidCaptureOnlyDiagnostic(bool on) { nereidCaptureOnlyDiagnostic_=on; }
    // Native diagnostic A/B: disable only conservative range rejection.
    void setNereidRangeCullingEnabled(bool on) { nereidRangeCullingEnabled_=on; }
    void setNereidRangeBatchingEnabled(bool on) { nereidRangeBatchingEnabled_=on; }
    struct NereidCaptureControlStats {
        uint32_t drawn=0, skipped=0, culled=0; // source ranges, not GPU draw count
        uint32_t encodedDraws=0;
        uint64_t encodedTriangles=0;
    };
    NereidCaptureControlStats nereidCaptureControlStats() const { return nereidCaptureControlStats_; }

    // Hardware ray tracing scene (engine/render/RtScene.h). Off by default: no allocation and no
    // GPU work. On: every frame the rigid opaque/transparent/alpha-tested model primitives and
    // meshes this renderer draws become TLAS instances (BLAS cached per mesh). False when the
    // device has no ray tracing (DeviceInfo::rayTracing) -- the scene then stays off.
    bool setRayTracingScene(bool enabled);
    bool rayTracingSceneEnabled() const { return rtScene_ != nullptr; }
    // Diagnostic full-screen ray-query view of the TLAS (hit instance / distance / mask /
    // primitive). Requires setRayTracingScene(true); Off restores normal output.
    void setRayTracingDebugView(RtDebugView view) { rtDebugView_ = view; }
    RtDebugView rayTracingDebugView() const { return rtDebugView_; }
    // Scene of the last render(): TLAS, instance order and stable object ids (null when off).
    const RtScene* rayTracingScene() const { return rtScene_.get(); }
    // Extension point for geometry drawn by custom renderers (terrain chunks, voxel meshes):
    // frame-scoped, after beginScene and before render(). Ignored when both consumers are off.
    void addRayTracingSource(const RtSourceItem& item,bool includeAutomatic=true);
    // Custom producers can publish independent full-coverage software geometry
    // without enabling native RT or changing native reflection LOD policy.
    bool wantsAutomaticOpaqueAoGeometry()const{return automaticAoCaptureActive();}
    void addAutomaticOpaqueAoSource(const RtSourceItem& item);
    void rejectAutomaticOpaqueAoSource() noexcept;
    // RT selection is independent of frustum / shadow culling: every rigid primitive submitted
    // with drawModel (before culling), every drawMesh, every registered object and every
    // addRayTracingSource whose world bounds come within rayDistance of the camera (default 64 m).
    // Whole scene: everything submitted/registered while it fits RtSceneSettings::maxInstances,
    // otherwise the nearest objects. Off-screen reflectors therefore stay in the TLAS.
    void setRayTracingDistance(float metres) { rtDistance_ = metres; }
    float rayTracingDistance() const { return rtDistance_; }
    void setRayTracingWholeScene(bool on) { rtWholeScene_ = on; }
    // Persistent geometry sources (register once at load / spawn, no draw needed): the object is
    // traced every frame while registered and in range. objectId must be unique and nonzero; the
    // same id as ModelDraw::persistentId deduplicates with a drawn copy. The Model / Mesh must
    // stay alive (and uploaded) until unregistered; releasing a Model through
    // invalidateModelCachesFor drops its registrations.
    void registerRayTracingModel(uint64_t objectId, const Model* model, const mat4& world);
    // Skinned / morphed / baked-animation draws and compute vertex streams (VIVID) are traced
    // through per-object pose buffers (RtDeform, compute) and updatable BLAS refit when the pose
    // changed. Budget: refits per frame, full rate within fullRateDistance (else every
    // ceil(d / fullRateDistance) frames, at most maxInterval), rebuild after rebuildAfterRefits.
    void setRayTracingRefitBudget(uint32_t maxRefitsPerFrame, float fullRateDistance = 16.0f,
                                  uint32_t maxInterval = 8, uint32_t rebuildAfterRefits = 120) {
        rtMaxRefits_ = maxRefitsPerFrame; rtRefitDistance_ = fullRateDistance;
        rtRefitInterval_ = maxInterval; rtRebuildAfter_ = rebuildAfterRefits;
    }
    // Grass / small plants (kDrawRtFoliage draws, RtSourceClass::Foliage sources): off by default.
    void setRayTracingFoliage(bool on) { rtFoliage_ = on; }
    bool rayTracingFoliage() const { return rtFoliage_; }
    // Custom renderers (terrain, voxel chunks, planets...): a provider is called once per frame,
    // only while the RT scene is on, right before the TLAS build; it adds its sources with
    // addRayTracingSource (frame-scoped). Registered once; removeRayTracingProvider before the
    // provider's owner dies. Zero cost while RT is off. See docs/rt-dynamic-geometry.md.
    using RtSourceProvider = std::function<void(Renderer3D&)>;
    void addRayTracingProvider(uint64_t id, RtSourceProvider provider) { if (id && provider) rtProviders_[id] = std::move(provider); }
    void removeRayTracingProvider(uint64_t id) { rtProviders_.erase(id); }
    size_t rayTracingProviders() const { return rtProviders_.size(); }
    const RtDeform* rayTracingDeform() const { return rtDeform_.get(); }
    void registerRayTracingMesh(uint64_t objectId, const Mesh* mesh, const mat4& world);
    void unregisterRayTracingObject(uint64_t objectId) { rtRegistered_.erase(objectId); }
    size_t rayTracingRegisteredObjects() const { return rtRegistered_.size(); }

    void setMaterialScheme(std::string scheme) { materialScheme_ = std::move(scheme); }
    const std::string& materialScheme() const { return materialScheme_; }
    void setMaterialQuality(MaterialQuality q);
    // Borrowed linear RGBA16F EnvironmentIbl atlas (130x330 legacy or
    // 130x460 with integrated BRDF LUT); caller retains it until
    // all renderer GPU reads complete. No ownership or scene-wide fallback.
    bool setModelEnvironment(gfx::TextureHandle atlas,float rotation=0.f,float intensity=1.f){
        if(atlas.valid()&&(!dev_||dev_->maxFragmentTextureSlots()<14||!dev_->supports(gfx::PixelFormat::RGBA16F)||
            !std::isfinite(rotation)||!std::isfinite(intensity)||intensity<0.f||intensity>8.f))return false;
        modelEnvironment_=atlas;modelEnvironmentRotation_=rotation;modelEnvironmentIntensity_=intensity;return true;
    }
    MaterialQuality materialQuality() const { return matQuality_; }
    static MaterialQuality defaultMaterialQualityFor(const gfx::Device& dev, bool mobile);
    void clearModelError() { modelError_.clear(); }
    const std::string& modelError() const { return modelError_; }   // last model shader failure

    const mat4& viewProj() const { return viewProj_; }
    const float3& cameraPos() const { return camPos_; }
    Lighting lighting;
    LightSystem lights;   // dynamic point lights: add between beginScene() and render()
    struct GeometryStats { uint32_t clustersTested=0, clustersCulled=0, coarseClusters=0, occluded=0, occluderTriangles=0; };
    const GeometryStats& geometryStats() const { return geometryStats_; }
    bool clipDepthZeroToOne() const { return dev_&&dev_->info().clipDepthZeroToOne; }
    // Opt-in once per beginScene, before render(). The dimensions are the
    // actual current scene viewport, not a second render target. Intended
    // for native-size local tile planning (do not combine with whole-view SSAA).
    // Only encoded MACRO depth draws contribute; bounds are conservative
    // demand, NOT frontmost coverage or permission to write colour/depth.
    bool beginMacroTileDemandCollection(
            uint32_t demandCap=macro::maxScreenTileDemands,
            uint32_t visitCap=macro::maxScreenDemandVisits) {
        if(!dev_||modelSubmissionMainEncoded_||sceneW_<=0||sceneH_<=0)return false;
        return macroTileDemandCollector_.begin(uint32_t(sceneW_),uint32_t(sceneH_),demandCap,visitCap);
    }
    // Optional custom opaque native-depth route. Evaluate inside the actual
    // main encoder, after negotiated HDR/scene-capture admission. Receiver
    // and surface MRT parity is not available for custom analytical depth.
    bool macroCustomNativeDepthAllowed()const noexcept {
        return dev_&&hdrFrame_&&macroSelectedCommands_.active()&&
            !macroSelectedCommands_.blockers()&&!modelSubmissionMainEncoded_&&
            !drawCallDebug_&&studioDebugMode_==0&&!surfaceGBufferRequested_&&
            !dynamicGiAtlas_.valid()&&!modelEnvironment_.valid()&&!rtReflectionsFrame_&&
            post_&&!post_->wantsSurfaceGBuffer()&&!post_->wantsMaterialReceiverPass()&&
            !post_->wantsSurfaceReceiverPass();
    }
    // Call only AFTER an actual compatible custom main draw. Demand is
    // conservative and bounded by the same scene collector as model MACRO.
    // It is not a new visibility source or a guarantee of scratch work.
    bool noteCustomMacroTileDemand(float3 lo,float3 hi,uint32_t priority,uint32_t rate) {
        if(!macroCustomNativeDepthAllowed()||!macroTileDemandCollector_.active())return false;
        return macroTileDemandCollector_.add(viewProj_,lo,hi,clipDepthZeroToOne(),priority,rate);
    }
    const macro::ScreenDemandStats& macroTileDemandStats()const noexcept {
        return macroTileDemandCollector_.stats();
    }
    bool planMacroTiles(uint64_t sampleBudget,uint32_t maxJobs,macro::ScreenTilePlan& out,
                        macro::ScreenTileOrder order=macro::ScreenTileOrder::Scanline,
                        std::span<const macro::ScreenTilePreference> history={},
                        macro::ScreenTileQualityPolicy quality=macro::ScreenTileQualityPolicy::QualityFirst)const {
        return modelSubmissionMainEncoded_&&macroTileDemandCollector_.plan(sampleBudget,maxJobs,out,order,history,quality);
    }
    // Experimental per-view replay hook. Registered after beginScene and
    // before render, consumed once after the final opaque draw (including
    // mirrors) and before transparency. No default producer is installed.
    // The producer MUST replay the same selected geometry, projection and
    // every occluder, publish native centre metadata and use the exact
    // fence/epoch/viewport below. The borrowed scene depth is READ ONLY.
    // Callback may encode its own offscreen passes/compute; it must return
    // with all encoders closed and keep resources alive through the fence.
    struct MacroOpaqueTileContext {
        uint64_t fence=0,viewEpoch=0;
        gfx::TextureHandle sceneColor{},sceneDepth{};
        mat4 viewProjection{};
        bool clipDepthZeroToOne=true;
        const macro::ScreenTilePlan& plan;
        // Actual encoded main-opaque command members, including occluders.
        // Borrowed only for this callback; never retain source slots or GPU handles across views.
        std::span<const macro::SelectedOpaqueCommand> selectedCommands{};
        float sceneClear[4]{}; // actual scene-linear opaque clear colour
        macro::ScreenTileHistory* schedulingHistory=nullptr; // borrowed for this callback only
    };
    using MacroOpaqueTilePass=std::function<void(gfx::Device&,const MacroOpaqueTileContext&)>;
    bool setMacroOpaqueTilePass(uint64_t tileSampleBudget,uint32_t maxJobs,MacroOpaqueTilePass fn,
                               macro::ScreenTileOrder order=macro::ScreenTileOrder::Scanline,
                               gfx::PixelFormat sampleFormat=gfx::PixelFormat::RGBA16F) {
        if((sampleFormat!=gfx::PixelFormat::RGBA16F&&sampleFormat!=gfx::PixelFormat::RGBA32F)||
           !dev_||modelSubmissionMainEncoded_||!fn||!tileSampleBudget||
           tileSampleBudget>macro::maxScreenTileSampleBudget||!maxJobs||maxJobs>macro::maxScreenTileJobs)return false;
        if(!macroTileDemandCollector_.active()&&!beginMacroTileDemandCollection())return false;
        macroOpaqueTilePass_=std::move(fn);macroOpaqueTileSampleBudget_=tileSampleBudget;
        macroOpaqueTileMaxJobs_=maxJobs;macroOpaqueTileOrder_=order;
        macroOpaqueTileSampleFormat_=sampleFormat;
        macroLocalTilesRequested_=false;return true;
    }
    // Bind one exact selected model in an OPEN local tile pass. Only valid
    // during the current opaque callback; the replay helper owns the draw.
    // False means the entire scratch pass must be rejected.
    bool bindMacroTileModel(const macro::TileReplayContext& context,
                            const macro::SelectedOpaqueCommand& command);
    // Opt-in once per view after beginScene. The existing native scene
    // remains intact when any selected source lacks an exact binder.
    bool enableMacroLocalTiles(uint64_t sampleBudget=8ull*32u*32u*16u,
                               uint32_t maxJobs=macro::maxTileScratchSlots);
    struct MacroLocalTileStats {
        uint32_t planned=0,encoded=0,failed=0,scratchUnavailable=0;
        uint32_t surfaceRayBudgetSkipped=0; // no scratch/pass was attempted
        uint32_t retainedTiles=0,deferredPromotions=0,submissionJobLimit=0;
        uint64_t drawAttempts=0;
        // Planned/encoded work counters, not GPU completion or refined-pixel coverage.
        uint32_t replayJobLimit=0,drawLimitedJobs=0,uniqueDemands=0,skippedTiles=0,downgradedTiles=0;
        uint64_t replayDrawsPerPass=0,plannedSamples=0,plannedPixels=0,encodedSamples=0,encodedPixels=0;
        macro::AdaptiveReplayLimits adaptive{};
        uint64_t adaptiveSampleBudget=0;
        macro::ReplayFairGrant fairness{};
        macro::TileScratchAcquireStats scratch{};
        bool unsupportedScene=false;
    };
    const MacroLocalTileStats& macroLocalTileStats()const noexcept{return macroLocalTileStats_;}
    // Opt in after beginScene, before render, for authored world-metric
    // charts. beginScene resets to AIVERSE_MACRO_AUTO_DETAIL=1 or false.
    void setMacroAutoDetail(bool enabled) noexcept {macroAutoDetail_=enabled;}
    bool macroAutoDetail()const noexcept{return macroAutoDetail_;}
    // Explicit native experiment, set after beginScene and before render.
    // The default remains baked; automatic physical admission operates
    // within this per-view opt-in, not on incompatible receiver paths.
    void setMacroSurfaceRay(bool enabled,uint64_t rasterSites=macro::defaultSurfaceRayRasterSites)noexcept{
        macroSurfaceRayEnabled_=enabled;
        macroSurfaceRayBudget_.reset(enabled?rasterSites:0);
    }
    // Separate opt-in: adapt only from this view's completed scoped GPU
    // samples, never a CPU/FPS estimate or another camera's timing.
    void setMacroSurfaceRayAdaptive(bool enabled)noexcept{macroSurfaceRayAdaptive_=enabled;}
    void setMacroSurfaceRayTemporal(bool enabled)noexcept{macroSurfaceRayTemporal_=enabled;}
    // Separate opt-in: only the labelled receiver route may accumulate
    // certified full graph hits on the same native physical ray grid.
    void setMacroSurfaceRayHistory(bool enabled)noexcept{macroSurfaceRayHistory_=enabled;}
    const macro::SurfaceRayRasterStats& macroSurfaceRayStats()const noexcept{return macroSurfaceRayBudget_.stats;}
    // Actual encoded main-opaque MACRO-authored model members by logical
    // Base/Macro1/2/3 tier; not visibility, pixel coverage or GPU completion.
    const std::array<uint64_t,4>& macroDetailDraws()const noexcept{return macroDetailDraws_;}
    // First admission refusal per main-pass pipeline request for authored MACRO materials.
    const std::map<std::string,uint64_t>& macroRefusals()const noexcept{return macroRefusals_;}
    const std::array<uint64_t,4>& macroWindDetailDraws()const noexcept{return macroWindDetailDraws_;}
    const std::array<uint64_t,4>& macroThinDetailDraws()const noexcept{return macroThinDetailDraws_;}
    // Optional per-material counters for the inspected model, using the same
    // encoded draw events as the aggregate counters. No per-draw allocation.
    void inspectMacroMaterials(const Model& model){
        macroInspectedModel_=&model;
        macroInspectedTiers_.assign(model.materials.size(),{});
    }
    const auto& inspectedMacroTiers()const noexcept{return macroInspectedTiers_;}
    const std::array<uint64_t,4>& macroGranularDetailDraws()const noexcept{return macroGranularDetailDraws_;}
    uint64_t macroSlabDraws()const noexcept{return macroSlabDraws_;}
    uint32_t macroOpaqueReplayBlockers()const noexcept{return macroSelectedCommands_.blockers();}
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    // One primary-view request, after beginScene and before render. World
    // identity is supplied by the host; local session epoch qualifies it.
    void requestMarkupOpaqueCapture(std::uint64_t epoch,std::uint64_t world,int w,int h) {
        markupOpaqueRequest_={epoch,world,w,h,markup::PixelOwnerDomain::RuntimeEcs};markupOpaqueResult_.reset();
    }
    void requestMarkupAuthoredCapture(std::uint64_t epoch,int w,int h) {
        markupOpaqueRequest_={epoch,epoch,w,h,markup::PixelOwnerDomain::AuthoredScene};markupOpaqueResult_.reset();
    }
    markup::OpaqueMetadataReadback::Ptr takeMarkupOpaqueCapture() {
        return std::exchange(markupOpaqueResult_,{});
    }
    // Optional read-only capture of an already encoded primary reactive mask.
    void requestMarkupReactiveCapture(markup::FrameKey frame) {
        markupReactiveRequest_=frame;markupReactiveResult_.reset();
    }
    std::shared_ptr<markup::ReactiveCoverage> takeMarkupReactiveCapture() {
        return std::exchange(markupReactiveResult_,{});
    }
#endif
    int sceneWidth() const { return sceneW_; }
    int sceneHeight() const { return sceneH_; }
    uint32_t drawCalls() const { return drawCalls_; }
    // Studio Scene diagnostic: true colours each main-pass GPU draw submission.
    // One instanced batch is one colour. This does not change gameplay or simulation.
    void setDrawCallDebug(bool enabled) { drawCallDebug_ = enabled; }
    bool drawCallDebug() const { return drawCallDebug_; }
    // Scene-only visualization. 0: shaded, 1: draw calls, 2..9: GPU material/geometry views,
    // 10 (kStudioDebugLodLevels): each model drawn in the colour of its selected LOD level
    // (lodDebugColor; dithered LOD transitions show both colours), simply lit from the camera.
    static constexpr int kStudioDebugLodLevels = 10;
    static constexpr int kStudioDebugModeCount = 11;
    void setStudioDebugMode(int mode) { studioDebugMode_ = mode; drawCallDebug_ = mode == 1; }
    // Shared LOD palette (linear RGB): 0 green, 1 yellow, 2 orange, 3 red, 4+ magenta;
    // fractional levels blend neighbours; negative (no LOD chain) grey. LOD-levels view and legends.
    static float3 lodDebugColor(float level);
    int studioDebugMode() const { return studioDebugMode_; }
    void setModelCullingEnabled(bool on) { modelCullingEnabled_ = on; }
    void setModelInstancingEnabled(bool on) { modelInstancingEnabled_ = on; }
    void setModelMultiDrawEnabled(bool on) { modelMultiDrawEnabled_ = on; }
    // Diagnostic-only CPU MDI compatible-run cap; 0 means current renderer
    // instance limit. Does not resize shader uniform arrays or change pipes.
    // Never exposed as a production batching quality setting.
    void setDiagnosticCpuMdiGroupCap(uint32_t cap) {
        diagnosticCpuMdiGroupCap_ = cap == 0 ? 0 : std::clamp(cap, 16u, 256u);
    }
    // Diagnostic only: control which *model* phases emit GPU draws while
    // retaining both render encoders, other scene draws and pass clears.
    // Bit 0 = shadow models, bit 1 = main opaque models. Defaults to both.
    // Do not expose this as a quality setting or use it for production frames.
    void setDiagnosticModelPassMask(uint8_t mask) { diagnosticModelPassMask_ = mask & 3u; }
    // Explicit editor-view override for the opt-in pooled static CPU MDI
    // feature. Environment preserves the process-level opt-in (OFF by
    // default), and Forbid/Enable are scoped by the caller to one view.
    // This affects only eligible static CPU MDI ordering/admission; the
    // authoritative geometry/material/LOD/backend checks remain.
    enum class StaticCrossModelBatchMode : uint8_t {
        Environment = 0, Enable = 1, Forbid = 2
    };
    void setStaticCrossModelBatchMode(StaticCrossModelBatchMode mode) {
        staticCrossModelBatchMode_ = mode;
    }
    StaticCrossModelBatchMode staticCrossModelBatchMode() const {
        return staticCrossModelBatchMode_;
    }
    bool staticCrossModelBatchesEnabled() const {
        return staticCrossModelBatchesEnabled_;
    }
    // Runtime CPU MDI policies shared by every game/host. Environment
    // preserves existing defaults and flags; Enabled/Forbid affect the
    // renderer's next beginScene only, never global process settings.
    enum class CpuMdiPolicyMode : uint8_t {
        Environment = 0, Enable = 1, Forbid = 2
    };
    void setCpuMdiAdaptiveMode(CpuMdiPolicyMode mode) { cpuMdiAdaptiveMode_ = mode; }
    void setMdiLayoutCacheMode(CpuMdiPolicyMode mode) { mdiLayoutCacheMode_ = mode; }
    void setMdiGeometrySortMode(CpuMdiPolicyMode mode) { mdiGeometrySortMode_ = mode; }
    CpuMdiPolicyMode cpuMdiAdaptiveMode() const { return cpuMdiAdaptiveMode_; }
    CpuMdiPolicyMode mdiLayoutCacheMode() const { return mdiLayoutCacheMode_; }
    CpuMdiPolicyMode mdiGeometrySortMode() const { return mdiGeometrySortMode_; }
    bool mdiLayoutCacheEnabled() const { return mdiLayoutCacheEnabled_; }
    bool mdiGeometrySortRequested() const { return mdiGeometrySortRequested_; }
    // 0 means follow AIVERSE_CPU_MDI_MAX_US_PER_COMMAND, otherwise accept
    // the same conservative [1,1000] microseconds-per-command range.
    // This is an admission-policy budget, NOT a GPU timing guarantee.
    void setCpuMdiAdaptiveBudgetOverrideUs(double us) {
        if (us == 0.0 || (us >= 1.0 && us <= 1000.0))
            cpuMdiAdaptiveBudgetOverrideUs_ = us;
    }
    double cpuMdiAdaptiveBudgetOverrideUs() const {
        return cpuMdiAdaptiveBudgetOverrideUs_;
    }
    // Reusable game-independent context namespace: two independent camera
    // hosts may share a GPU geometry page yet have different CPU costs.
    // Zero preserves legacy behavior. Used only in the per-page adaptive
    // feedback key; never in a shader or actual draw command.
    void setCpuMdiAdaptiveScope(uint64_t scope) { cpuMdiAdaptiveScope_ = scope; }
    uint64_t cpuMdiAdaptiveScope() const { return cpuMdiAdaptiveScope_; }
    // Value-type configuration snapshot lets a host preserve its existing
    // renderer policy while a different viewport temporarily overrides it.
    // This is CPU-only and does not serialize GPU buffers or dynamic feedback.
    struct CpuMdiPolicyOverrides {
        StaticCrossModelBatchMode crossModel = StaticCrossModelBatchMode::Environment;
        CpuMdiPolicyMode adaptive = CpuMdiPolicyMode::Environment;
        CpuMdiPolicyMode layoutCache = CpuMdiPolicyMode::Environment;
        CpuMdiPolicyMode geometrySort = CpuMdiPolicyMode::Environment;
        double adaptiveBudgetUs = 0.0;
        uint64_t adaptiveScope = 0;
    };
    CpuMdiPolicyOverrides cpuMdiPolicyOverrides() const {
        return {staticCrossModelBatchMode_, cpuMdiAdaptiveMode_,
            mdiLayoutCacheMode_, mdiGeometrySortMode_,
            cpuMdiAdaptiveBudgetOverrideUs_, cpuMdiAdaptiveScope_};
    }
    void setCpuMdiPolicyOverrides(const CpuMdiPolicyOverrides& value) {
        setStaticCrossModelBatchMode(value.crossModel);
        setCpuMdiAdaptiveMode(value.adaptive);
        setMdiLayoutCacheMode(value.layoutCache);
        setMdiGeometrySortMode(value.geometrySort);
        setCpuMdiAdaptiveBudgetOverrideUs(value.adaptiveBudgetUs);
        setCpuMdiAdaptiveScope(value.adaptiveScope);
    }
    // Scoped policy override for any native render host (game-module/editor/etc).
    // Snapshot only CPU batching configuration, not transient GPU/scene state.
    // Nested scopes restore in LIFO order, including on an exception or an
    // early return. The host must not outlive the referenced Renderer3D.
    class ScopedCpuMdiPolicyOverride {
    public:
        ScopedCpuMdiPolicyOverride(Renderer3D& renderer,
                                   const CpuMdiPolicyOverrides& overrides)
            : renderer_(renderer), saved_(renderer.cpuMdiPolicyOverrides()) {
            renderer_.setCpuMdiPolicyOverrides(overrides);
        }
        ~ScopedCpuMdiPolicyOverride() {
            renderer_.setCpuMdiPolicyOverrides(saved_);
        }
        ScopedCpuMdiPolicyOverride(const ScopedCpuMdiPolicyOverride&) = delete;
        ScopedCpuMdiPolicyOverride& operator=(const ScopedCpuMdiPolicyOverride&) = delete;
        ScopedCpuMdiPolicyOverride(ScopedCpuMdiPolicyOverride&&) = delete;
        ScopedCpuMdiPolicyOverride& operator=(ScopedCpuMdiPolicyOverride&&) = delete;
    private:
        Renderer3D& renderer_;
        CpuMdiPolicyOverrides saved_;
    };
    // Independently control GPU-authored draws for 3-way Scene benchmarking.
    // Native disables and explicit environment opt-outs override Metal auto selection.
    // Requires the Metal GPU-authored static opaque draw path.
    void setGpuTwoPassOcclusionEnabled(bool on) { gpuHiZEnabled_=on; }
    uint32_t gpuOcclusionRetestSlots() const { return gpuHiZRetests_; }
    GpuTwoPassOcclusion::Debug gpuOcclusionDebug() const { return gpuHiZ_.debug(); }
    void setGpuAuthoredDrawEnabled(bool on) { gpuAuthoredDrawEnabled_ = on; }
    bool modelMultiDrawSupported() const { return dev_ && dev_->supportsMultiDrawIndirect(); }
    const ModelRenderStats& modelStats() const { return modelStats_; }
    const AutoCpuBatchPolicy& autoCpuBatchStats() const { return autoCpuBatch_; }
    static constexpr size_t kCpuMdiRollingWindow = 120;
    // Diagnostic heuristic, not a performance target. Require enough
    // samples and both relative and absolute P95 excursion to avoid
    // alarming about nanosecond-scale noise on otherwise quiet stages.
    static constexpr size_t kCpuMdiSpikeMinSamples = 30;
    static constexpr double kCpuMdiSpikeMinP95Ms = 0.25;
    static constexpr double kCpuMdiSpikeMinExcessMs = 0.15;
    static constexpr double kCpuMdiSpikeP95ToMeanRatio = 1.8;
    // Independent steady-cost heuristic: a high median indicates that
    // at least half of the sampled invocations spend real CPU time here.
    // Also require material share of the mean *whole* model pass. These
    // limits diagnose candidates only and never change batching policy.
    static constexpr double kCpuMdiSustainedMinMedianMs = 0.35;
    static constexpr double kCpuMdiSustainedMinMeanShare = 0.15;
    // The eight independent CPU durations are: total model pass,
    // visibility selection, material grouping+sort, candidate scanning,
    // CPU command packing, pipeline setup, indirect buffer update, backend
    // API submission. P95 is nearest-rank for the last <=120 eligible
    // model-pass invocations, not frame time or GPU work.
    struct CpuMdiRollingSummary {
        size_t samples = 0;
        std::array<double, 8> meanMs{};
        std::array<double, 8> p50Ms{}; // nearest-rank median, not an average
        std::array<double, 8> p95Ms{};
        // Index 0 is total model-pass wall time; indexes 1..7 are the
        // specific CPU stages. Total may spike without any tracked stage.
        std::array<bool, 8> spike{};
        size_t highlightedStages = 0; // excludes overlapping total
        int dominantStage = -1;       // 1..7, -1 if none
        double dominantExcessMs = 0.0;
        // Independent steady-cost candidates. Index 0 is always false:
        // the whole model pass is an overlapping total, not an MDI stage.
        std::array<bool, 8> sustained{};
        size_t sustainedStages = 0;
        int dominantSustainedStage = -1; // 1..7, -1 when no expensive stage
        double dominantSustainedP50Ms = 0.0;
        double dominantSustainedShare = 0.0; // ratio of means, not GPU occupancy
        bool hasBaseline = false;     // at least 30 eligible samples
    };
    CpuMdiRollingSummary cpuMdiRollingSummary(size_t phase) const;
    // Read-only history reset for a new world/scene. Does not touch any
    // cached geometry, render commands, in-flight resources or profiling.
    void clearCpuMdiRollingHistory() { cpuMdiRolling_ = {}; }
    struct IndirectLayoutCacheStats {
        size_t entries = 0, retainedBytes = 0;
        uint64_t retired = 0;
    };
    // Retained CPU layout storage only; does not include GPU command buffers.
    IndirectLayoutCacheStats indirectLayoutCacheStats() const;
    // Backend-observed CPU memcpy/memcmp and snapshot/version allocation
    // counts for our own dynamic indirect buffer, cumulative since creation.
    // Unsupported backends or an as-yet-uncreated buffer return unavailable.
    gfx::BufferUpdateStats indirectBufferUpdateStats() const {
        return dev_ && indirectCommands_.valid()
            ? dev_->bufferUpdateStats(indirectCommands_) : gfx::BufferUpdateStats{};
    }
    // 0 = sun shadow, 1 = opaque main view; CPU time only, no GPU timestamps.
    const std::array<CpuMdiAdaptiveFeedback, 2>& cpuMdiAdaptiveFeedback() const {
        return cpuMdiAdaptive_;
    }
    bool cpuMdiAdaptiveEnabled() const { return cpuMdiAdaptiveEnabled_; }
    double cpuMdiAdaptiveBudgetUs() const { return cpuMdiAdaptiveBudgetUs_; }
    struct CpuMdiPageStats {
        uint64_t reused = 0, created = 0, evicted = 0, untracked = 0;
        size_t live = 0, slowShadow = 0, slowOpaque = 0;
    };
    CpuMdiPageStats cpuMdiPageStats() const {
        auto stats = cpuMdiPageStats_;
        stats.live = cpuMdiPages_.size();
        for (const auto& [key, entry] : cpuMdiPages_) {
            (void)key;
            if (entry.lifetime.expired()) continue;
            for (size_t phase = 0; phase < 2; ++phase) {
                const auto& feedback = entry.byPass[phase];
                if (feedback.samples >= 8 &&
                    feedback.avgUsPerCommand > cpuMdiAdaptiveBudgetUs_) {
                    if (phase == 0) ++stats.slowShadow;
                    else ++stats.slowOpaque;
                }
            }
        }
        return stats;
    }
    struct RenderProfile {
        double submitMs=0,occlusionMs=0;
        std::array<double,5> selectMs{},sortMs{},drawMs{};
        std::array<uint32_t,5> draws{},instances{},triangles{};
        // One current-camera colour view only (opaque + blended).
        // Excludes shadow/reflection, extra capture of opaque, outlines and
        // depth-only passes. Drawn instances count multiplicatively.
        // Custom renderers (terrain, sprites etc.) are not accounted for.
        uint64_t cameraModelTriangles=0;
        uint64_t cameraMeshTriangles=0;
        uint64_t cameraOverlayTriangles=0;
        uint32_t cachedModels=0,lodNodes=0,lodTransitionNodes=0;
    };
    void setProfiling(bool enabled) { profiling_=enabled; }
    const RenderProfile& profile() const { return profile_; }
    // Set before rendering; zero chooses the backend limit (28 with 4 KB uniforms / 256 Metal).
    void setInstanceLimit(uint32_t limit);
    uint32_t instanceLimit() const { return instanceLimit_; }
    // Debug exactly one selected editor model instance, not every entity.
    // This keeps the runtime default free of per-entity trace allocations.
    struct LodDebugSample {
        bool matched = false;
        uint64_t visibleNodes = 0, withChain = 0, withoutChain = 0;
        uint64_t shadowLimited = 0;
        std::array<uint64_t,4> levels{};
    };
    void setLodDebugTarget(uint64_t id) { lodDebugTarget_ = id; }
    // Opt-in per-draw LOD report for every ModelDraw with a nonzero
    // persistentId (main camera, reset at beginScene): visible nodes per
    // selected level, nodes in a dithered transition and the triangles the
    // main camera pass submits for that draw (both meshes while fading).
    // Disables static render packet replay while on, like LOD diagnostics.
    struct ModelLodReportEntry {
        uint64_t persistentId = 0;
        uint32_t visibleNodes = 0, transitions = 0, withChain = 0;
        uint32_t maxChainLevels = 0;   // longest MeshDef::lods chain among the draw's nodes
        std::array<uint32_t,4> levels{};
        uint64_t cameraTriangles = 0;
    };
    void setModelLodReportEnabled(bool enabled) { modelLodReportEnabled_ = enabled; if (!enabled) modelLodReport_.clear(); }
    bool modelLodReportEnabled() const { return modelLodReportEnabled_; }
    const std::vector<ModelLodReportEntry>& modelLodReport() const { return modelLodReport_; }
    void setLodDiagnosticsEnabled(bool enabled) { lodDiagnosticsEnabled_ = enabled; }
    const LodDebugSample& lodDebugSample() const { return lodDebugSample_; }
    void setModelLodEnabled(bool enabled) { modelLodEnabled_=enabled; }
    // Per-view LOD0 triangle allowance for ordinary independent-shadow rigid
    // chains. Zero preserves authored selection. Shadows use at most LOD1.
    // Opt-in foliage depth prepass (see depthPrepassEnabled_). Changes no image, only overdraw cost.
    void setFoliageDepthPrepass(bool on) { depthPrepassEnabled_ = on; }
    bool foliageDepthPrepass() const { return depthPrepassEnabled_; }
    void setRigidHeroTriangleBudget(uint64_t triangles, float radiusMetres=0) {
        rigidHeroTriangleBudget_ = triangles;
        rigidHeroRadius_ = std::isfinite(radiusMetres) ? std::max(radiusMetres, 0.f) : 0.f;
    }
    bool modelLodEnabled() const { return modelLodEnabled_; }
    // Relative screen-size band around each threshold; 0 restores instant switches.
    void setModelLodFadeWidth(float width) { modelLodFadeWidth_=std::clamp(width,0.0f,0.49f); }
    // Multiplier on the projected size used for LOD selection: <1 switches to
    // coarser authored/generated levels sooner (all passes). 1 = unchanged.
    void setModelLodScale(float scale) { if(std::isfinite(scale)) modelLodScale_=std::clamp(scale,0.05f,4.0f); }
    float modelLodScale() const { return modelLodScale_; }
    // Extra multiplier for the sun shadow pass only (shadows rarely need the
    // camera's detail). 1 = unchanged.
    void setShadowLodScale(float scale) { if(std::isfinite(scale)) shadowLodScale_=std::clamp(scale,0.05f,4.0f); }
    float shadowLodScale() const { return shadowLodScale_; }
    // Planar water reflection: skip rigid model parts smaller than this many
    // projected pixels in the mirrored view. 0 = draw everything.
    void setReflectionCullPixels(float px) { reflectionCullPixels_=std::isfinite(px)?std::clamp(px,0.f,4096.f):0.f; }
    float reflectionCullPixels() const { return reflectionCullPixels_; }
    // Planar mirrors (PlanarMirror.h, Renderer3DMirror.cpp): persistent scene data, any game.
    // Each frame the most visible mirror gets one extra scene pass at its resolutionScale.
    void setPlanarMirrors(std::vector<PlanarMirror> mirrors) { planarMirrors_=std::move(mirrors); }
    const std::vector<PlanarMirror>& planarMirrors() const { return planarMirrors_; }
    const PlanarMirrorStats& planarMirrorStats() const { return mirrorStats_; }
    // Local reflection probes (ReflectionProbes.h, Renderer3DProbes.cpp): persistent scene data, any
    // game (map / recipe "reflectionProbes"). Invalid probes are dropped and reported in
    // reflectionProbeStats().error. Baking runs inside render(), before the sun shadow pass, a few
    // frames after the probes are set (so light maps and streamed models are in place):
    // six cube faces per probe from its position, prefiltered into the shared GGX atlas.
    // Glossy models inside a probe box then reflect the box-projected probe instead of the
    // global environment / sky hemisphere when SSR misses.
    void setReflectionProbes(std::vector<ReflectionProbe> probes);
    const std::vector<ReflectionProbe>& reflectionProbes() const { return reflectionProbes_; }
    // Re-capture every probe (time of day changed, lights switched, scene edited). Not per frame.
    void rebakeReflectionProbes(int delayFrames = 1);
    void setReflectionProbesEnabled(bool on) { reflectionProbesEnabled_ = on; }
    bool reflectionProbesEnabled() const { return reflectionProbesEnabled_; }
    // Probes baked per frame (0 = all pending at once). 1 spreads a rebake over several frames.
    void setReflectionProbeBakeBudget(int perFrame) { probeBakeBudget_ = std::clamp(perFrame, 0, reflection_probe::kMaxProbes); }
    // true: only models drawn with kDrawStatic are captured (characters, props in motion skipped).
    // Skinned / morphing models are never captured.
    void setReflectionProbeStaticOnly(bool on) { probeStaticOnly_ = on; }
    const ReflectionProbeStats& reflectionProbeStats() const { return probeStats_; }
    float modelLodFadeWidth() const { return modelLodFadeWidth_; }

    // Native renderer hosts may choose different instancing/indirect/LOD
    // settings per view. Save the configured state, not resolved GPU commands.
    struct ModelRenderPolicyOverrides {
        bool instancing = true;
        bool multiDraw = true;
        bool gpuAuthored = true;
        bool culling = true;
        bool lod = true;
        float lodFadeWidth = 0.15f;
    };
    ModelRenderPolicyOverrides modelRenderPolicyOverrides() const {
        return {modelInstancingEnabled_, modelMultiDrawEnabled_,
                gpuAuthoredDrawEnabled_, modelCullingEnabled_,
                modelLodEnabled_, modelLodFadeWidth_};
    }
    void setModelRenderPolicyOverrides(const ModelRenderPolicyOverrides& value) {
        setModelInstancingEnabled(value.instancing);
        setModelMultiDrawEnabled(value.multiDraw);
        setGpuAuthoredDrawEnabled(value.gpuAuthored);
        setModelCullingEnabled(value.culling);
        setModelLodEnabled(value.lod);
        setModelLodFadeWidth(value.lodFadeWidth);
    }
    // Restores the original model batching and culling/LOD settings on
    // any exit, even when the view's benchmark changes them mid-scope.
    // This does not restore instanceLimit (shader-pipeline setting), caches
    // or diagnostics; the referenced renderer must outlive the guard.
    class ScopedModelRenderPolicyOverride {
    public:
        explicit ScopedModelRenderPolicyOverride(Renderer3D& renderer)
            : renderer_(renderer), saved_(renderer.modelRenderPolicyOverrides()) {}
        ScopedModelRenderPolicyOverride(
            Renderer3D& renderer, const ModelRenderPolicyOverrides& overridePolicy)
            : ScopedModelRenderPolicyOverride(renderer) {
            renderer_.setModelRenderPolicyOverrides(overridePolicy);
        }
        ~ScopedModelRenderPolicyOverride() {
            renderer_.setModelRenderPolicyOverrides(saved_);
        }
        ScopedModelRenderPolicyOverride(const ScopedModelRenderPolicyOverride&) = delete;
        ScopedModelRenderPolicyOverride& operator=(const ScopedModelRenderPolicyOverride&) = delete;
        ScopedModelRenderPolicyOverride(ScopedModelRenderPolicyOverride&&) = delete;
        ScopedModelRenderPolicyOverride& operator=(ScopedModelRenderPolicyOverride&&) = delete;
    private:
        Renderer3D& renderer_;
        ModelRenderPolicyOverrides saved_;
    };

    // Baked global illumination (agent-lightbake): lightmaps for static models (matched by model path,
    // node and world transform), light probes for everything else, mixed with the realtime sun by the
    // set's mode (indirect / shadowmask / subtractive). Null = realtime only. The set must outlive its use.
    void setBakedLighting(const BakedLighting* b) { baked_ = b; }
    const BakedLighting* bakedLighting() const { return baked_; }
    void setBakedQuality(BakedQuality q);
    BakedQuality bakedQuality() const { return bakedQuality_; }
    static BakedQuality defaultBakedQualityFor(const gfx::Device& dev, bool mobile);
    bool bakedActive() const { return baked_ && bakedQuality_ != BakedQuality::Off; }
    // model primitives of the last scene that took a lightmap / the probes (diagnostics, lightbake_status)
    uint32_t bakedLightmapped() const { return bakedLightmapped_; }
    uint32_t bakedProbed() const { return bakedProbed_; }
    // Light baker capture: every drawModel with kDrawStatic is reported (world matrix per node) until reset.
    using ModelCapture = std::function<void(const ModelDraw& d, const std::vector<mat4>& nodeWorld)>;
    void setModelCapture(ModelCapture fn) { capture_ = std::move(fn); }
    // Synchronous tap for finalized models, animations and attachments.
    // Copy borrowed pointers before drawModel returns; not light-baker capture.
    using ModelPacketTap = std::function<void(const ModelDraw&)>;
    void setModelPacketTap(ModelPacketTap tap) { modelPacketTap_=std::move(tap); }
    ModelPacketTap exchangeModelPacketTap(ModelPacketTap tap){return std::exchange(modelPacketTap_,std::move(tap));}
    // Optional synchronous capture of mesh/line/triangle commands.
    // No callbacks retained by the renderer across frames; client removes it.
    using GeometryPacketTap=std::function<void(const CameraGeometryCommand&)>;
    void setGeometryPacketTap(GeometryPacketTap tap) {
        geometryPacketTap_=std::move(tap);
    }
    // Inside a custom lit draw (terrain): bind the terrain lightmap for AIVERSE_*_BAKED_TERRAIN (BakedShaders.h):
    // uniform block `uniformSlot`, RGBM page at `lightmapSlot`, shadow mask at `maskSlot` (placeholders when none).
    void bindBakedTerrain(int uniformSlot, int lightmapSlot, int maskSlot);

private:
    wind::SceneWind sceneWind_{};
    wind::WindDebugView windDebugView_ = wind::WindDebugView::Off;
    struct WindDebugMaterials { const Model* model=nullptr; uint64_t revision = 0; size_t count = 0; std::vector<Material> materials; };
    std::unordered_map<const void*, WindDebugMaterials> windDebugMaterials_;
    bool applyWindRig(const ModelDraw& d,bool captureVsm);
    struct DrawItem {
        const Mesh* mesh; mat4 model; float4 color;
        uint32_t flags; float specular, emissive;
        float4 selection{0, 0, 0, 0};
        std::array<float4,16> waterRipples{};
        std::array<float4,16> waterWakeShapes{};
        float4 waterWind{};
        float4 waterHydraulics{};
        float4 waterRapidColor{};
        uint32_t waterFirstIndex=0,waterIndexCount=0;
        NereidFlowBinding waterFlow{};
        NereidRangeBounds waterBounds{};
        NereidRippleSelectionQuery rippleSelection{};
        float waterDiscMorph=0.f;
        bool sunVsmExplicitGroundCaster=false;
    };
    struct ModelItem {
        const Model* model; const Primitive* prim; const Material* mat;
        int32_t materialIndex = -1; // remap material pointers on packet replay
        // Captured at selection time, before colour/LOD batching. Stores
        // real renderer-selected mesh and source primitive ordinals.
        uint32_t nodeIndex=0,meshIndex=0,primitiveIndex=0;
        uint64_t drawInvocation=0;
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
        std::optional<std::uint64_t> markupEntity{};
        std::optional<std::uint32_t> markupAuthoredToken{};
#endif
        uint32_t vertexOverrideCount=0;
        bool sunVsmCertifiedVertexStream=false; // current draw's explicit content/bounds certificate
        bool sunVsmCertifiedShaderPose=false;
        bool sunVsmCertifiedWind=false;
        // Set only by the explicit checked borrower entry point, never
        // copied from a public ModelDraw or inferred from a portable alias.
        const strata::ResidentViewPacket* sunVsmResidentPacket=nullptr;
        // Never set the exact marker for a coarse packet. Only the explicit
        // directional diagnostic admission may set this separate receipt.
        const strata::ResidentViewPacket* sunVsmCoarseResidentPacket=nullptr;
        SunVsmResidentRasterRole sunVsmResidentRasterRole=SunVsmResidentRasterRole::Ordinary;
        bool displacedVertexSource=false;
        // Full per-instance ModelVertex buffer; empty for the legacy path.
        gfx::BufferHandle vertexOverride{};
        bool rigid = false, castShadow = false;
        GeometryPolicy geometry;
        // Copied by value from a transient ModelDraw into this frame's
        // renderer-owned item. Never stores a pointer to GeometryScene.
        GpuIndexedSelectionPacket gpuIndexed{};
        GpuIndexedSelectionPacket gpuShadowIndexed{};
        GpuIndexedSelectionPacket gpuSpotShadowIndexed{};
        GpuIndexedSelectionPacket gpuReflectionIndexed{};
        size_t geometryPrimitive = 0;
        uint32_t firstIndex = 0, indexCount = 0;
        // Optional single-primitive GPU LOD chain. Always preserve
        // the CPU-selected primitive for legacy draws and shadow passes.
        bool gpuLodAvailable = false;
        gfx::DrawIndexedIndirectCommand gpuLodNear{};
        uint32_t gpuLodBaseMesh = 0;
        float gpuLodMaxPixels = 0, gpuLodError = 0;
        float gpuLodFadeWidth = 0, gpuLodShadowPixels = 0;
        uint8_t gpuLodPart = 0; // 0: both candidates, 1/2: existing CPU fallback pair
        float3 gpuLodBoundsMin{}, gpuLodBoundsMax{};
        mat4 world; float4 tint; float3 team; float flash; uint32_t flags; uint32_t flashColor = 0;
        uint64_t motionPersistentId = 0; // 0: transient, never tracked
        uint64_t macroReceiverPersistentId = 0; // certified portable receiver domain
        int motionNodeIndex = -1;
        uint32_t opaqueAoMotionRow=0; // transient same-pass row, never a persistent identity
        int32_t joints;     // offset into jointData_ (floats), -1 when not palette-skinned
        bool baked;         // skinned from the baked texture (rows in anim)
        float4 anim;        // baked row A, row B, mix
        float dissolve, teamGlow;
        float lodThreshold=1; bool lodInvert=false;
        float lodTintLevel=0; // LOD-levels debug view colour (selected or incoming level)
        float4 outline;
        int32_t morph;      // offset into morphData_ (sparse weights + channels + count), -1 = none
        int16_t lmPage = -1;  // baked lightmap page (anim = uv2 scale / offset), -1 = none
        uint8_t gi = 0;       // 0 realtime ambient, 1 lightmap, 2 light probes
        const std::vector<Material>* paletteMaterials = nullptr;
        uint8_t particleSide = 0; // 1 primary, 2 secondary, submitted consecutively
        bool particleTraceEligible=false;
        float4 particleParams{}; // shared metric chart scale, fraction/source, seed bits
        uint8_t materialRole = 0; // 1 original colour suppressed, 2 palette batch (colour only)
        uint8_t shadowRole = 0;   // 0 normal, 1 part covered by its mesh's shadow batch, 2 the shadow batch
        bool inView, inShadow; float depth;
        // Current-scene marker; the base-plane motion overlay must not
        // replace depth-derived camera velocity on these analytical hits.
        mutable bool macroTemporalDepthEncoded=false;
        int32_t sourceNode = -1; // producer node for per-view packet replay
    };
    // Only the explicit checked MACRO route keeps a bounded per-view
    // snapshot of the actual selected direct primitive. No new GPU mesh.
    struct CheckedModelMacroItem {
        uint32_t slot=0;
        uint8_t mode=0,seen=0;
        ModelItem selected{};
        Material material{};
        uint64_t geometryRevision=0,materialRevision=0;
        gfx::BufferHandle vb{},ib{};
        uint32_t gpuFirstIndex=0,gpuBaseVertex=0;
        std::array<gfx::TextureHandle,6> textures{};
        std::shared_ptr<const UploadedMacroHeightGeneration> height;
        macro::AnalyticGpuParams params{};
    };
    static bool modelMacroReceiverCandidate(const ModelItem&)noexcept;
    bool checkedModelMacroItemCurrent(const CheckedModelMacroItem&)const;
    bool checkedModelMacroViewCurrent()const;
    bool checkedModelMacroReceiversComplete()const noexcept;
    bool encodeCheckedModelMacroReceivers();
    void initModels();
    void shutdownModels();
    void retireRenderTargets(gfx::TextureHandle color,
                             gfx::TextureHandle depth={});
    // Quality/instance-limit changes retire old shaders and pipelines
    // without freeing GPU-visible handles until their own completion token.
    void retireModelPrograms();
    gfx::PipelineHandle modelPipeline(const ModelItem& it, int phase, bool instanced,
                                      bool gpuInstances = false, bool instancePalette = false,
                                      bool allowMacroAppearance = false, uint8_t* macroApplied = nullptr,
                                      bool allowMacroAnalytic = true,uint8_t tilePass=0,int forcedMacroMode=-1,
                                      uint8_t screenDetailMask=0xff,bool* slabApplied=nullptr,
                                      std::shared_ptr<const macro::SurfaceRayShaderSource> surfaceRay={},bool checkedMacro=false,
                                      bool sunVsmReceiver=false,bool localSurfaceReceiver=false);
    bool macroSlabCandidate(const ModelItem& item)const;
    void recordModelSubmission(const ModelItem& item,int phase,
                               ModelSubmissionKind kind,
                               gfx::PipelineHandle pipeline);
    void noteMacroTileDemand(const ModelItem& item,int phase,uint8_t appliedMacro,bool gpuSelection=false,
                            bool surfaceGraph=false);
    void recordMacroSelectedModel(uint32_t sourceSlot,int phase,
            macro::SelectedOpaqueCommand command);
    bool canBindMacroTileModel(const macro::SelectedOpaqueCommand& command)const;
    bool canBindMacroTileCustom(const macro::SelectedOpaqueCommand& command)const;
    bool canBindMacroTileMesh(const macro::SelectedOpaqueCommand& command)const;
    bool bindMacroTileMesh(const macro::TileReplayContext& context,
                          const macro::SelectedOpaqueCommand& command);
    bool initMacroTileMeshPipelines();
    bool bindMeshDrawState(const DrawItem& item);
    void prepareRippleAtlas(gfx::PixelFormat targetFormat);
    void retireRippleAtlas(); // release current view binding, not pooled storage
    void destroyRippleAtlasPoolAfterIdle();
    void prepareRippleGpuCull(uint32_t eventCount);
    void prepareRippleGpuSelection();
    void pollRippleFeedback();
    void materializeDeferredRipplePackets(bool preserveGpuRows);
    void materializeDeferredRipplePacket(DrawItem& item);
    void runMacroLocalTiles(const MacroOpaqueTileContext& context);
    void replayMacroTemporalReceivers(PostProcess& post,const gfx::PassDesc& mainPass,int w,int h);
    bool canSubmitStrataGpuPacket(const ModelItem& item,const GpuIndexedSelectionPacket& packet,int phase) const;
    uint32_t macroStrataRayBound(const ModelItem& item,const GpuIndexedSelectionPacket& packet)const;
    bool macroPortableReceiverCandidate(const ModelItem& item) const;
    bool makeMacroTemporalReceiverSource(const macro::SelectedOpaqueCommand& cmd,
            macro::TemporalReceiverSource& source,bool allowFrameLocal=false) const;
    // GPU ICB group index refers to the current frame's prepared token,
    // never to a CPU draw reconstructed from its source range.
    struct MacroReceiverBatch {
        uint32_t count=0; bool cpuMdi=false; bool gpuStrata=false;
        uint32_t gpuIcbGroup=UINT32_MAX;
    };
    bool macroBatchAnalyticEligible(const uint32_t* items,uint32_t count,int phase) const;
    uint8_t macroBatchScreenDetail(const uint32_t* items,uint32_t count,int phase) const;
    bool macroGpuIcbMaterialEligible(const ModelItem& item) const;
    bool canSubmitHomogeneousGpuIcbGroup(uint32_t group,std::span<const uint32_t> members,
            bool requireReceiverOwners)const;
    uint64_t macroIcbRayIndices(uint32_t group,std::span<const uint32_t> members)const;
    bool renderMacroReceiverMrt(const gfx::PassDesc& mainPass,int w,int h,
            std::span<const uint32_t> sorted,std::span<const MacroReceiverBatch> batches);
    uint64_t packModelIndirectCommands(const uint32_t* items,uint32_t count,
            std::vector<gfx::DrawIndexedIndirectCommand>& out) const;
    void prepareOrderedLod(GpuLodRuns&,gfx::BufferHandle args,gfx::BufferHandle source,bool late);
    bool drawOrderedLod(GpuLodRuns&,uint32_t page,bool late);
    size_t submitGpuLodRun(std::span<const uint32_t> order,
                           std::span<const GpuOcclusionSpan> replay,
                           gfx::BufferHandle partition, gfx::BufferHandle original);
    bool drawModelBatch(const uint32_t* items, uint32_t count, int phase,
                        bool submit = true, bool gpuInstances = false,
                        bool instancePalette = false,uint8_t* appliedMacro=nullptr,
                        const macro::TileModelUniforms* tileUniforms=nullptr,uint8_t tilePass=0,int forcedMacroMode=-1,
                        uint8_t* appliedScreenDetail=nullptr,
                        std::shared_ptr<const macro::SurfaceRayShaderSource> forcedSurfaceRay={},
                        uint32_t selectedRayIndexBound=0,macro::SelectedOpaqueCommand* boundGraph=nullptr,
                        macro::SurfaceRayBatchReceipt* batchGraph=nullptr,bool checkedMacro=false,
                        bool checkedStrataIcb=false);
    void packModelInstance(const ModelItem& item, int phase,
                           const float4& callColour, float* destination,
                           uint32_t instanceMaterial = 0) const;
    bool drawModelIndirectBatch(const uint32_t* items, uint32_t count, int phase,
                                bool instancePalette = false);
    bool prepareStrataMetalIcbProbe();
    bool submitStrataMetalIcbProbe(uint32_t item,int phase);
    bool strataMetalIcbItemEligible(uint32_t item,const strata::StrataMetalRendererRequest& request)const;
    strata::StrataMetalRendererRequest* findStrataMetalIcbRequest(uint32_t item)const;
    void prepareGpuModelDraws();
    void renderModels(int phase);   // 0 shadow, 1 opaque, 2 blended, 3 outlines, 4 depth of transparent objects
    // Stage16.4c: compute for auxiliary cameras ONLY outside the active
    // render pass; no duplicate graphics submission or CPU GPU wait.
    void prepareStrataAuxiliaryGpuPackets(GpuIndexedPass pass,
                                          const mat4& projection,
                                          int width,int height);
    struct ObjectMotionHistory; // defined with per-view GPU owners below
    void renderObjectMotionVectors(PostProcess& post); // RHI pass, rigid + deformed models
    // Camera-current reactive coverage is NOT motion history: still encode
    // it on first frame, camera cut, resize or unavailable RGBA16F velocity.
    // Borrowed scene depth is only sampled; never owned by this renderer.
    void renderCurrentFrameReactiveMask(PostProcess& post,
        ObjectMotionHistory& history, gfx::TextureHandle sceneDepth,
        int width, int height);
    bool initSelectionOutline();
    bool initSkyDome();
    void drawSkyDome(int width, int height);
    void renderSelectionOutline(const gfx::PassDesc& scenePass, int width, int height);
    // Main-view passes scheduled by render(). MainViewFrame (private header Renderer3DMainView.h) carries the
    // per-frame target, size and opaque mesh encoder state between them.
    struct MainViewFrame;
    void renderMainOpaque(MainViewFrame& frame);                                          // Renderer3DMainOpaque.cpp
    void drawMainMeshItem(MainViewFrame& frame, const DrawItem& item, uint32_t mergedIndexCount);   // same file
    void renderTransparentMeshes(MainViewFrame& frame);                                   // Renderer3DTransparent.cpp
    void renderOverlays(const gfx::PassDesc& mainPass, int sw, int sh, bool rtPublished);
    // MACRO opaque finalize of render() (Renderer3DOpaqueReplay.cpp): temporal proof / receiver replay, local tiles.
    void finishMacroTemporalOpaque(const gfx::PassDesc& mainPass, int sw, int sh,
                                   bool rigidInventory, bool receiverInventory, bool macroCommandsComplete);
    void renderMacroOpaqueTiles(const gfx::PassDesc& mainPass, int sw, int sh, bool macroCommandsComplete);

    void renderReflection();        // water planar reflection (Renderer3DReflect.cpp, lighting agent)
    void renderSpotShadow();        // depth of the casters seen from the main spot light (same file)
    // planar mirrors (Renderer3DMirror.cpp): reflection pass before the main pass, surface after the opaque scene
    bool initPlanarMirrors();
    void renderPlanarMirrors();
    void drawPlanarMirrorSurface();
    void shutdownPlanarMirrors();
    // reflection probes (Renderer3DProbes.cpp)
    bool initReflectionProbePasses();
    void bakeReflectionProbes(PostProcess* post); // render(): before the sun shadow pass
    void bakeReflectionProbe(size_t index);
    void updateActiveReflectionProbes();         // render(): after the bake, fills probeUniforms_
    void shutdownReflectionProbes();
    bool probeCaptureKeeps(float3 lo, float3 hi) const;
    // Texture slot of the probe atlas for a colour model permutation, -1 = no probes for it.
    int modelReflectionProbeSlot(int usedSlots, bool giPhase, bool shadow, bool materialCapture) const;
    bool reflectionProbesBound() const { return (reflectionProbesEnabled_ && probeAtlas_.valid() && probeStats_.baked > 0) || warmProbeVariant_; }
    void computeShadowMatrix(const Camera3D& cam, float aspect);
    void computeFarShadowMatrix(const Camera3D& cam);
    void renderSunShadowMap();   // Renderer3DShadows.cpp: the sun shadow map pass of render()
    void renderFarSunShadow();
    // GeometryScene alone can separate one complete original caster
    // source from its camera-selected portable raster submissions.
    friend class GeometryScene;
    friend class ::aiverse::game::TerrainRenderer;
    friend class ::aiverse::game::GameGroundFx;
    friend class ::aiverse::game::GameOverlays;
    friend class ::aiverse::game::GamePaintLayers;
    bool addSunVsmGroundMesh(const SunVsmCasterDraw&);
    void drawSunVsmGroundRock(const Mesh&);
    friend class ::aiverse::roads::RoadView;
    // Only the audited road owner may register its conventional colour-only overlay.
    bool queueSunVsmRoadOverlay(CustomDraw fn);
    bool queueSunVsmGroundOverlay(CustomDraw fn);
    // Audited GameOverlays / GamePaintLayers: blended colour only, no depth writes.
    void queueSunVsmGameplayOverlay(CustomDraw fn);
    // Restricted lane: only the native terrain owner can mark its exact
    // prepared draw after successful all-chunk submission.
    bool queueSunVsmTerrainOpaque(CustomDraw fn);
    bool hasUnqualifiedSunVsmOpaque()const;
    void drawModelImpl(const ModelDraw& d,bool captureVsm);
    void captureSunVsmModel(const ModelDraw& d,const strata::PortableSource* portable=nullptr);
    const SunShadowReceiverFeedback* sunVsmStreamingFeedback()const;
    void discardSceneCpuSubmission() noexcept;
    void detachSceneCpuReplayReferences() noexcept;
    void renderSunVsmCasterPages();
    bool prepareSunVsmColour(const gfx::PassDesc& pass,int width,int height);
    bool bindSunVsmReceiverTextures();
    bool sunVsmColourResourcesCurrent()const;
    std::shared_ptr<const SunVsmPagePublication> currentBorrowedSunVsm()const;
    void collectSunVsmImmediateCasters(SunVsmCasterRoster&);
    gfx::PipelineHandle sunVsmLitPipeline(bool combined=false,bool waterBlend=false);
    gfx::PipelineHandle localVsmSurfaceLitPipeline();
    bool localVsmSurfaceModelCurrent()const;
    bool bindLocalVsmSurfaceModel(bool combined=false);
    void closeSunVsmColour()noexcept{sunVsmColourPass_=false;}
    // Sun caster culling: the main map or, when active, the far cascade sees the box.
    bool sunCasterVisible(const mat4& world, float3 mn, float3 mx) const;
    void uploadFrameUniforms(bool forShadow,CustomSunFrame* snapshot=nullptr);
    // trace tier (Renderer3DTrace.cpp)
    bool initTrace();
    void shutdownTrace();
    bool beginSceneCapture(int w, int h);   // SSR: opens the opaque pass into the scene targets
    void endSceneCapture(const gfx::PassDesc& mainPass, int w, int h,bool nativeTransfer=false);
    void bindSceneTextures(int colorSlot, int depthSlot);   // after the capture: the scene targets, else placeholders
    void bindTraceTextures();                                // lit pipeline: tex3 height, tex4/tex5 scene

    void checkGpuDevice(const gfx::Device& dev) const {
        if(gpuDeviceLease_.device() && !gpuDeviceLease_.validFor(dev))
            throw std::logic_error("Renderer3D GPU device generation expired");
    }
    RenderDeviceLifetime::Lease gpuDeviceLease_;
    std::unique_ptr<GpuProgramRetirement> programRetirement_;
    // One render-target owner is shared with LightSystem. It must outlive
    // the light, trace and selection GPU resource owners.
    std::unique_ptr<OffscreenTargetRetirement> targetRetirement_;
    uint64_t unleasedTargetOrphans_=0,unleasedTargetIdleFailures_=0;
    gfx::Device* dev_ = nullptr;
    gfx::ShaderHandle litShader_, shadowShader_, colorShader_;
    gfx::ShaderHandle mobileBlendShader_;
    gfx::PipelineHandle mobileBlendPipe_;
    // NereidMobileLite.h: exact lite sibling of mobileBlendPipe_ for open-water packets.
    gfx::ShaderHandle mobileLiteShader_;
    gfx::PipelineHandle mobileLitePipe_;
    bool mobileLiteRequested_=false,packLiteRipples_=false,mobileLiteReported_=false;
    uint64_t mobileLiteDraws_=0,mobileLiteFallbackDraws_=0;
    gfx::ShaderHandle nereidDualReflectionShader_;
    gfx::PipelineHandle nereidDualReflectionPipe_;
    bool nereidDualReflectionAttempted_=false,nereidDualReflectionPipelineReady_=false;
    // A tagged NEREID water surface was reflected: the dual pipeline (and its asynchronous HDR
    // variant on Metal) is prepared ahead of the first governor transition, so the transition's
    // first frames do not fall back to the single target while it compiles.
    bool nereidTaggedReflectionSeen_=false,nereidDualReflectionWarm_=false;
    bool prepareNereidDualReflectionPipeline(gfx::PixelFormat format);
    gfx::ShaderHandle rippleAtlasShader_;
    gfx::PipelineHandle rippleAtlasPipe_;
    gfx::TextureHandle rippleAtlasTexture_;
    std::array<gfx::TextureHandle,NereidRippleAtlas::poolSlots> rippleAtlasPool_{};
    std::array<NereidRippleAtlasSlotState,NereidRippleAtlas::poolSlots> rippleAtlasPoolStates_{};
    std::vector<NereidRippleAtlasRange> rippleAtlasRanges_;
    NereidRippleAtlasStats rippleAtlasStats_{};
    bool rippleAtlasRequested_=false,rippleAtlasBinding_=false;
    bool rippleGpuCullRequested_=false,rippleGpuCullShader_=false;
    gfx::ComputeHandle rippleGpuCullKernel_{};
    struct RippleCullSlot {gfx::BufferHandle rows{};gfx::TextureHandle mask{};uint64_t fence=0;};
    std::array<RippleCullSlot, NereidRippleAtlas::poolSlots> rippleCullSlots_{};
    gfx::TextureHandle rippleCullMask_{};
    bool rippleSelectionRequested_=false,rippleSelectionShader_=false;
    RippleSchedulerMode rippleSchedulerMode_=RippleSchedulerMode::Auto;
    RippleSchedulerLoad rippleSchedulerLoad_{};
    NereidWaterBudget waterGovernorBudget_{};
    bool rippleSchedulerAccepted_=false,rippleFeedbackEnabled_=false;
    RippleFeedbackHistory rippleFeedback_{};
    struct RippleFeedbackPending {uint64_t tag=0,epoch=0;RippleFeedbackKey key{};double cpuEncodeMs=0;};
    std::vector<RippleFeedbackPending> rippleFeedbackPending_;
    gfx::ComputeHandle rippleSelectionKernel_{};
    struct RippleSelectionSlot {gfx::BufferHandle events{},rows{};gfx::TextureHandle source{},selected{};uint64_t fence=0;};
    std::array<RippleSelectionSlot,NereidRippleAtlas::poolSlots> rippleSelectionSlots_{};
    gfx::TextureHandle rippleSelectionTexture_{},rippleSelectionSource_{};
    std::vector<uint8_t> rippleSelectionRows_;
    bool mobileWaveLod_=false,mobileOpticsLod_=false;
    // Deferred GL builds (Device::deferredShaderBuild): the mobile water programs are created without a blocking
    // link at init (issue #329); resolveNereidMobilePrograms checks their status before the first water draw and
    // falls back (no LOD defines, then the ordinary blend pipeline; lite is dropped) if one failed to build.
    bool nereidMobilePending_=false,nereidLitePending_=false;
    gfx::ShaderDesc nereidMobileBaseShader_{};
    gfx::PipelineDesc nereidMobilePipeDesc_{};
    void resolveNereidMobilePrograms(gfx::PixelFormat format);
    NereidWaveLodDecision waveLodDecision_{},opticsLodDecision_{};
    std::array<gfx::ShaderHandle,3> macroTileMeshShaders_{};
    std::array<gfx::PipelineHandle,3> macroTileMeshPipes_{};
    bool macroTileMeshAttempted_=false;
    gfx::PipelineHandle litPipe_, litBlendPipe_, shadowPipe_, linePipe_, triPipe_;
    gfx::BufferHandle lineVB_, triVB_;
    gfx::TextureHandle shadowMap_;
    gfx::TextureHandle sceneSelectionMask_;
    gfx::ShaderHandle sceneSelectionEdgeShader_;
    gfx::PipelineHandle sceneSelectionEdgePipe8_, sceneSelectionEdgePipeHdr_;
    gfx::PipelineHandle sceneSelectionPrimitiveMaskPipe_; // scene-depth-tested, ZWrite off
    gfx::BufferHandle sceneSelectionTriangle_;
    gfx::ShaderHandle skyDomeShader_;
    gfx::PipelineHandle skyDomePipe_;
    gfx::BufferHandle skyDomeTriangle_;
    int sceneSelectionWidth_ = 0, sceneSelectionHeight_ = 0;
    // Depth-only replay of heavy opaque foliage (two-sided / subsurface) before the colour
    // models, so their expensive shading runs about once per pixel under heavy overdraw.
    // Off by default; a scene opts in (modelOptimization.depthPrepass); AIVERSE_DEPTH_PREPASS=0|1
    // overrides. depthPrepass_ is true only while the depth-only replay is being recorded.
    bool depthPrepassEnabled_ = false;
    bool depthPrepass_ = false;
    bool sceneSelectionOutline_ = false, selectionMaskPass_ = false;

    std::shared_ptr<SunShadowReceiverFeedback> sunVsmReceiverFeedback_;
    std::shared_ptr<const SunVsmSecondaryDemand> sunVsmSecondaryDemand_;
    std::shared_ptr<SunShadowReceiverFeedback> sunVsmSecondaryFeedback_;
    ShadowBoundsState sunVsmSecondaryFeedbackBounds_{};
    SunVsmAudience sunVsmSecondaryFeedbackAudience_{};
    uint64_t sunVsmSecondaryFeedbackEpoch_=0;
    bool sunVsmSecondaryFeedbackPrepared_=false;
    std::shared_ptr<VirtualShadowLightRegistry> localVsmRegistry_;
    std::shared_ptr<LocalShadowReceiverFeedback> localVsmFeedback_;
    std::shared_ptr<LocalVsmCasterPages> localVsmCasterPages_;
    std::shared_ptr<const LumaWeaveRegistry> localVsmLumaSources_;
    uint64_t localVsmLumaGeometryRevision_=0;
    bool localVsmCasterRequested_=false,localVsmOnly_=false;
    bool localVsmSurfaceRequested_=false,localVsmSurfaceAttempted_=false;
    gfx::ShaderHandle localVsmSurfaceShader_{};
    gfx::PipelineHandle localVsmSurfacePipe_{};
    LocalVsmSurfaceStats localVsmSurfaceStats_{};
    // Borrowed only for the synchronous primary opaque model pass.
    const LocalVsmSurfacePacket* localVsmSurfaceModelPacket_=nullptr;
    int vsmDirectionalPhysicalPages_=1024,vsmLocalPhysicalPages_=256;
    uint64_t localVsmFeedbackEpoch_=0;
    size_t localVsmFaceBudget_=16;
    bool localVsmFeedbackPrepared_=false,localVsmGroundPrepared_=false;
    ShadowBoundsState sunVsmSourceBounds_{};
    SunVsmAudience sunVsmAudience_{};
    bool sunVsmAudienceChanged_=false;
    bool sunVsmBorrowRequested_=false,sunVsmBorrowChecked_=false,sunVsmBorrowMatched_=false;
    std::weak_ptr<const SunVsmPagePublication> sunVsmBorrowed_;
    uint64_t sunVsmBorrowOwner_=0,sunVsmBorrowEpoch_=0;
    uint64_t sunVsmFeedbackEpoch_=0;
    bool sunVsmFeedbackPrepared_=false;
    std::shared_ptr<SunVsmCasterPages> sunVsmCasterPages_;
    std::array<gfx::PipelineHandle,2> sunVsmRigidModelPipes_{};
    gfx::ShaderHandle sunVsmTerrainShader_{};
    gfx::PipelineHandle sunVsmTerrainPipe_{};
    bool sunVsmTerrainAttempted_=false,sunVsmFixedTerrainBase_=false;
    bool sunVsmCasterRequested_=false,sunVsmCasterCollecting_=false,sunVsmCasterPipesAttempted_=false;
    uint64_t sunVsmCasterEpoch_=0,sunVsmAlphaEpoch_=0;
    int sunVsmPageJobs_=kSunVsmMaxPageJobs;
    bool sunVsmColourRequested_=false,sunVsmColourPass_=false,sunVsmSplitRequested_=false;
    std::array<bool,6> sunVsmLitAttempted_{};
    std::array<gfx::ShaderHandle,6> sunVsmLitShader_{};
    std::array<gfx::PipelineHandle,6> sunVsmLitPipe_{};
    SunVsmLightingStats sunVsmLightingStats_{};
    int shadowSize_ = 0;
    int highShadowSize_ = 2048;
    float shadowTexelWorld_ = 0.05f;   // world size of one shadow-map texel
    float shadowExtent_ = 50.0f;       // world size covered by the shadow map
    gfx::TextureHandle farShadowMap_;   // far sun cascade (setSunShadowCascade), slot kSunFarShadowSlot
    int farShadowSize_ = 0;
    float farShadowRadius_ = 0.0f, farShadowTexelWorld_ = 1.0f, farShadowDepthRange_ = 1.0f;
    bool farShadowActive_ = false, farRenderThisFrame_ = false, farSampleValid_ = false;
    int farRefreshFrames_ = 1, farFramesSince_ = 0;
    mat4 farLightViewProj_;   // fitted this frame (caster culling, the next far render)
    mat4 farSampleViewProj_;  // the matrix the far map was last rendered with (what the shaders read)
    float farSampleTexel_ = 1.0f, farSampleDepthRange_ = 1.0f;
    float3 farSampleSunDir_{};
    float shadowLateralPadding_=2.f,shadowNearPadding_=40.f,shadowFarPadding_=10.f;
    float shadowNormalBiasTexels_=1.5f;
    float shadowMaxFilterTexels_=0.f;   // setShadowPrecision: 0 = world-unit radius only
    bool hasShadowBounds_ = false;
    float3 shadowBoundsMin_{}, shadowBoundsMax_{};
    ShadowQuality quality_ = ShadowQuality::Medium;
    // WebGL and WebGPU pay the same stable-disk cost on desktop browsers.
    // Keep an explicit host override via setMobileShadowFilter(false).
#ifdef __EMSCRIPTEN__
    bool mobileShadowFilter_ = true;
#else
    bool mobileShadowFilter_ = false;
#endif
    bool hwShadowCompare_ = false;
    gfx::TextureViewHandle shadowCompareView_{};
    uint32_t shadowCompareViewFor_ = 0;
    gfx::SamplerHandle shadowCompareSampler_{};
    std::vector<DrawItem> items_;
    std::deque<Mesh> meshSnapshots_;
    std::vector<ColorVertex> lines_, tris_;
    bool lumaMaterialCapture_=false,lumaSurfaceCapture_=false;
    std::vector<std::pair<float3,float3>> receiverBoxes_;   // PostProcess::receiverBounds this frame
    PipelineWarmVariants warmVariants_{};
    bool warmProbeVariant_=false;                  // warm-up only: model programs as if probes were bound
    // Surface G-buffer (stage 3): texture, request and the MRT model pass in flight.
    bool surfaceGBufferRequested_=false, surfaceGBufferPass_=false, surfaceGBufferBroken_=false;
    bool specularGBufferPass_=false;               // MRT 2/3: RT composite specular weight + env specular
    gfx::TextureHandle specularGBuffer_[2]{};      // W, E (RGBA16F), only while RT reflections are wanted
    bool indirectDiffuseGBufferPass_=false,indirectDiffuseGBufferBroken_=false;
    gfx::TextureHandle indirectDiffuseGBuffer_{},indirectDiffuseOutput_{},aoReplaySurface_{};
    // Capture the actual successfully submitted primary direct/instanced
    // batch stream, including CPU cluster subranges. Replay never owns it.
    struct AoReplayBatch {uint32_t offset{},count{},firstIndex{},indexCount{};};
    std::vector<AoReplayBatch> aoReplayBatches_;
    std::vector<uint32_t> aoReplayIndices_;
    hybrid::HybridAoReflectionReplayRequest aoReplayLimits_{};
    uint64_t aoReplayTriangles_{};
    bool aoReplayCapture_{},aoReplayComplete_{},aoReplayExecuting_{},aoReplayMotion_{},aoReplayDeformed_{};
    bool prepareAoReplay(const hybrid::HybridAoReflectionReplayRequest&);
    void recordAoReplay(const uint32_t*,uint32_t);
    bool executeAoReplay(gfx::TextureHandle depth,int w,int h);
    void resetAoReplay();
    bool aoMotionRasterPass_{},aoMotionRasterBroken_{},aoMotionDeformedRasterPass_{},aoMotionIdentityFloat32_{};
    gfx::TextureHandle aoMotionIdentity_{};
    struct AoMotionDeformedPose {
        hybrid::HybridAoPreviousPose pose{};
        hybrid::HybridAoPreviousMorph morph{};
        gfx::TextureHandle bakedAtlas{},morphAtlas{};
        bool skinned{},baked{},morphed{};
    };
    struct AoMotionRigidPose {
        const Model* model{};
        const Material* material{};
        mat4 world{};
        uint64_t geometryRevision{},materialRevision{};
        uint32_t firstIndex{},indexCount{},surfaceId{};
        std::shared_ptr<const AoMotionDeformedPose> deformation;
    };
    using AoMotionKey=std::tuple<uint64_t,int,uint32_t,uint32_t>;
    struct AoMotionView {
        uint64_t epoch{},revision{},sequence{};
        detail::MotionFrame<AoMotionKey,AoMotionRigidPose> previous;
    };
    std::map<std::pair<uint64_t,uint64_t>,AoMotionView> aoMotionViews_;
    std::vector<hybrid::HybridAoRigidMotionRow> aoMotionRows_;
    std::vector<std::shared_ptr<const AoMotionDeformedPose>> aoMotionPreviousPoses_;
    uint32_t aoMotionNextSurfaceId_=1;
    bool prepareAoMotionRows(const hybrid::HybridAoMotionRasterRequest& request);
    gfx::TextureHandle surfaceGBuffer_{};
    int surfaceGBufferW_=0, surfaceGBufferH_=0;
    SurfaceGBufferStatus surfaceGBufferStatus_;
    bool beginSurfaceGBufferPass(gfx::TextureHandle color, gfx::TextureHandle depth, int w, int h);
    void endSurfaceGBufferPass(gfx::TextureHandle color, gfx::TextureHandle depth, int w, int h);
    std::vector<CustomDraw> customMaterialReceiver_,customSurfaceReceiver_;
    std::vector<CustomAoReplay> customAoReplays_;
    size_t customAoCertifiedOpaque_{};
    bool customAoReplayFailed_{};
    struct CustomOpaqueItem {
        CustomDraw ordinary;
        ReplayableCustomOpaqueDraw selected;
        ReplayableCustomOpaqueBind bind;
        bool sunVsmTerrain=false;
    };
    std::vector<CustomDraw> custom_, customShadow_;
    size_t sunVsmRoadOverlayCount_=0,sunVsmGroundOverlayCount_=0,sunVsmGameplayOverlayCount_=0;
    std::vector<CheckedCustomDepthDraw> customSpotShadow_;
    std::vector<CheckedCustomColourDraw> customPlanarMirror_;
    CustomAuxiliaryStats customAuxiliaryStats_{};
    std::vector<CustomOpaqueItem> customOpaque_;
    StaticSurfaceHistoryFrame staticSurfaceFrame_;
    const PostProcess* staticSurfacePost_=nullptr; // borrowed only for this scene
    CheckedSurfaceReceiverFrame checkedReceiverFrame_;
    const PostProcess* checkedReceiverPost_=nullptr; // borrowed only for this scene
    CheckedSurfaceReceiverPlan checkedModelMacroPlan_{};
    std::vector<CheckedModelMacroItem> checkedModelMacroItems_;
    uint64_t checkedModelMacroFrame_=0,checkedModelMacroFence_=0;
    mat4 checkedModelMacroVP_{};
    float3 checkedModelMacroEye_{},checkedModelMacroToward_{};
    bool checkedModelMacroOrtho_=false;
    int checkedModelMacroQuality_=0;
    std::vector<FeedbackCustomDraw> customFeedback_;
    VirtualTextureFeedbackScheduler feedbackScheduler_;
    gfx::VirtualTextureFeedbackPass* feedbackPass_ = nullptr; // non-owning
    gfx::PipelineHandle feedbackMeshPipeline_;
    FeedbackMeshBinder feedbackMeshBinder_;
    gfx::PipelineHandle feedbackModelPipeline_;
    FeedbackModelBinder feedbackModelBinder_;
    gfx::PipelineHandle feedbackMaskedModelPipeline_;
    FeedbackModelBinder feedbackMaskedModelBinder_;
    gfx::PipelineHandle feedbackLodModelPipeline_;
    FeedbackLodBinder feedbackLodModelBinder_;
    gfx::PipelineHandle feedbackMaskedLodModelPipeline_;
    FeedbackLodBinder feedbackMaskedLodModelBinder_;
    FeedbackDeformedModelDraw feedbackDeformedModelDraw_;
    ModelVirtualTextureResolver modelVirtualTextureResolver_;
    Camera3D cam_;
    mat4 viewProj_, lightViewProj_;
    float3 camPos_;
    uint32_t drawCalls_ = 0;
    bool drawCallDebug_ = false;
    int studioDebugMode_ = 0;
    uint32_t debugMainDrawId_ = 0;
    static float4 drawCallDebugColor(uint32_t drawId);
    int sceneW_ = 0, sceneH_ = 0;
    uint64_t strataDiagnosticViewFrame_=0; // captured only by beginScene
    PostProcess* post_ = nullptr;      // set by render() when the hook is active, cleared by resolvePrisma()
    gfx::PassDesc postOut_;
    gfx::TextureHandle resolvedDepthSource_;
    SceneDepthConsumer sceneDepthConsumer_;

    // trace tier
    bool traceWanted_ = true;
    bool ssrThisFrame_ = false;
    bool nereidCaptureOnlyDiagnostic_=false;
    bool nereidRangeCullingEnabled_=true;
    bool nereidRangeBatchingEnabled_=true;
    NereidCaptureControlStats nereidCaptureControlStats_{};
    // NEREID: only the selected water plane can sample this frame's planar RTT.
    // Reset every beginScene; secondary elevations use SSR/environment only.
    bool reflectionPlaneValid_ = false;
    float reflectionPlaneY_ = 0.f;
    // reflection probes
    std::vector<ReflectionProbe> reflectionProbes_;
    std::vector<uint8_t> probeBaked_, probeDirty_;
    std::vector<int> probeTiles_, probeActive_;
    gfx::TextureHandle probeAtlas_{};
    std::array<gfx::TextureHandle, 6> probeFaces_{};
    gfx::TextureHandle probeFaceDepth_{};
    int probeFaceSize_ = 0;
    bool probeFaceLinear_ = false;
    gfx::ShaderHandle probeFilterShader_{};
    gfx::PipelineHandle probeFilterPipe_{};
    gfx::BufferHandle probeFilterVB_{};
    bool probeInitTried_ = false, reflectionProbesEnabled_ = true, probeStaticOnly_ = false;
    bool probeCaptureKeep_ = false, probeBakePass_ = false;
    float3 probeCaptureMin_{}, probeCaptureMax_{};
    int probeBakeBudget_ = 0, probeBakeDelay_ = 0;
    std::array<float, reflection_probe::kUniformVec4 * 4> probeUniforms_{};
    ReflectionProbeStats probeStats_;
    // planar mirrors
    std::vector<PlanarMirror> planarMirrors_;
    PlanarMirrorStats mirrorStats_;
    gfx::TextureHandle mirrorColor_{}, mirrorDepth_{}, mirrorSky_{}, mirrorSkyDepth_{};   // sky: post chain sky over the reflection
    bool mirrorSkyDrawn_ = false;
    int mirrorSkyW_ = 0, mirrorSkyH_ = 0;
    int mirrorW_ = 0, mirrorH_ = 0;
    bool mirrorLinear_ = false, mirrorReady_ = false, planarMirrorPass_ = false, mirrorInitTried_ = false;
    gfx::ShaderHandle mirrorShader_{};
    gfx::PipelineHandle mirrorPipe_{};
    gfx::BufferHandle mirrorVB_{};
    gfx::TextureHandle modelEnvironment_{};
    float modelEnvironmentRotation_=0.f,modelEnvironmentIntensity_=1.f;
    bool modelReflections_ = false; // opt-in opaque PBR SSR; High trace + HDR only
    float ssrDistance_ = 48.f, ssrThickness_ = 0.6f;   // screen-space reflection ray (setScreenReflections)
    int ssrSteps_ = 32;
    float ssrFrameDistance_ = 48.f, ssrFrameThickness_ = 0.6f;   // this frame (PRISMA effect or the above)
    int ssrFrameSteps_ = 32;
    uint32_t ssrFrameSeed_ = 0;   // per-frame SSR ray-offset seed (temporal colour resolve only)
    bool hdrFrame_ = false;
    HeightField heightField_;
    struct SceneTarget { int w = 0, h = 0; bool hdr = false; gfx::TextureHandle color, depth; uint64_t lastUse = 0; };
    std::vector<SceneTarget> sceneTargets_;   // keyed by size and HDR, shared by sequential views
    uint64_t sceneCaptureCacheBudget_=kSceneCaptureCacheBudget;
    NereidWaveLodDecision captureDecision_{};
    NereidCaptureTransferStats captureTransferStats_{};
    bool captureTransferDisabled_=false,captureDemandDisabled_=false;
    gfx::TextureHandle sceneColor_, sceneDepth_;   // this frame's capture
    bool customCaptureDemand_ = false, customCaptureTaken_ = false;   // requestOpaqueCapture / opaqueCaptureColor
    gfx::TextureHandle dummyDepth_, dummyHeight_;
    double graphEpoch_ = -1;
    float graphTime_ = 0;
    float presentationTime_ = -1;
    uint64_t traceFrame_ = 0;
    gfx::ShaderHandle blitShader_;
    gfx::PipelineHandle blitPipe_;
    gfx::BufferHandle blitVB_;
    mat4 invViewProj_;
    float3 camFwd_;

    // models
    ModelRenderStats modelStats_;
    // Fixed storage persists across beginScene() without allocating on the
    // render hot path; full scene invalidation/shutdown retires this history.
    struct CpuMdiRollingHistory {
        std::array<std::array<double, 8>, kCpuMdiRollingWindow> samples{};
        size_t next = 0;
        size_t count = 0;
    };
    std::array<CpuMdiRollingHistory, 2> cpuMdiRolling_{};
    void recordCpuMdiStageSample(
        size_t phase, const ModelRenderStats::CpuMdiStageProfile& before);
    gfx::BufferHandle indirectCommands_;
    // Reuse command storage across submissions; only contents/size change.
    std::vector<gfx::DrawIndexedIndirectCommand> indirectCommandScratch_;
    // Experimental persistent indirect command layout. Cache entries are
    // validated against the full per-item geometry signature on every use.
    struct IndirectLayoutItem {
        // Borrowed only while the asset is loaded. Model unload explicitly
        // retires dependent layouts before these pointers can be recycled.
        const Model* model = nullptr;
        uint64_t geometryRevision = 0;
        uint32_t vertexBuffer = 0, indexBuffer = 0;
        const void* primitive = nullptr;
        uint32_t indexCount = 0, firstIndex = 0, gpuFirstIndex = 0, gpuBaseVertex = 0;
        bool operator==(const IndirectLayoutItem&) const = default;
    };
    struct IndirectLayoutEntry {
        std::vector<IndirectLayoutItem> signature;
        std::vector<gfx::DrawIndexedIndirectCommand> commands;
        uint64_t triangles = 0;
        uint64_t lastUsedScene = 0; // ageing across beginScene epochs
    };
    // There are five model phases (shadow, opaque, blended, outline, depth).
    // Limit both positional entries and per-entry signature size: at most
    // 96 * 5 * 256 retained item signatures/commands across all phases.
    // Larger scenes still render normally using indirectCommandScratch_.
    static constexpr size_t kMaxMdiLayoutsPerPhase = 96;
    static constexpr uint32_t kMaxMdiCachedItems = 256;
    static constexpr uint64_t kMdiLayoutIdleScenes = 120;
    std::vector<IndirectLayoutEntry> indirectLayoutCache_[5];
    size_t indirectLayoutCursor_[5] = {};
    uint64_t indirectLayoutSceneEpoch_ = 0;
    uint64_t indirectLayoutsRetired_ = 0;
    void clearIndirectLayoutCaches();
    void retireIndirectLayoutsFor(const Model* model);
    void maintainIndirectLayoutCaches();
    bool modelMultiDrawEnabled_ = true;
    uint32_t diagnosticCpuMdiGroupCap_ = 0; // 0: unchanged default grouping
    uint8_t diagnosticModelPassMask_ = 3u; // full output by default
    // Optional CPU MDI sorter for static rigid meshes sharing one GPU arena.
    // Never bypass per-object culling, LOD, material or shader compatibility.
    bool staticCrossModelBatchesEnabled_ = false;
    StaticCrossModelBatchMode staticCrossModelBatchMode_ =
        StaticCrossModelBatchMode::Environment;
    CpuMdiPolicyMode cpuMdiAdaptiveMode_ = CpuMdiPolicyMode::Environment;
    CpuMdiPolicyMode mdiLayoutCacheMode_ = CpuMdiPolicyMode::Environment;
    CpuMdiPolicyMode mdiGeometrySortMode_ = CpuMdiPolicyMode::Environment;
    double cpuMdiAdaptiveBudgetOverrideUs_ = 0.0; // 0: env (default 25 us)
    uint64_t cpuMdiAdaptiveScope_ = 0; // default namespace, not an Entity ID
    bool mdiLayoutCacheEnabled_ = true;
    bool mdiGeometrySortRequested_ = false;
    // Per-renderer reusable hash directory, group storage and item mode map.
    // All records are invalidated at each independent render pass.
    StaticCrossModelPreflightWorkspace staticCrossPreflight_;
    bool cpuMdiAdaptiveEnabled_ = false;
    double cpuMdiAdaptiveBudgetUs_ = 25.0;
    // Aggregate display-only diagnostics, not used to suppress any page.
    std::array<CpuMdiAdaptiveFeedback, 2> cpuMdiAdaptive_{};
    AutoCpuBatchPolicy autoCpuBatch_{}; // reset with world/cache invalidation
    struct CpuMdiPageEntry {
        std::weak_ptr<GeometryPoolPage> lifetime;
        std::array<CpuMdiAdaptiveFeedback, 2> byPass{};
        uint64_t seen = 0;
        // A page receives at most one adaptive decision per render-scene
        // epoch and pass, regardless of how many material groups it contains.
        std::array<uint64_t, 2> decisionEpoch{};
        std::array<bool, 2> permitted{true, true};
    };
    std::unordered_map<CpuMdiPageKey, CpuMdiPageEntry, CpuMdiPageKeyHash>
        cpuMdiPages_;
    uint64_t cpuMdiPageEpoch_ = 0;
    CpuMdiPageStats cpuMdiPageStats_{};
    CpuMdiPageEntry* cpuMdiPageEntry(const Model& model);
    bool gpuAuthoredDrawEnabled_ = true;
    bool modelCullingEnabled_ = true, modelInstancingEnabled_ = true;
    bool auxiliaryModelPass_ = false;
    bool farShadowPass_ = false;   // renderFarSunShadow: skip casters smaller than a few far texels
    uint64_t rigidHeroTriangleBudget_=0;
    float rigidHeroRadius_=0;
    bool profiling_=false,modelLodEnabled_=true;
    uint64_t lodDebugTarget_ = 0;
    bool modelLodReportEnabled_ = false;
    std::vector<ModelLodReportEntry> modelLodReport_;
    bool lodDiagnosticsEnabled_ = false;
    LodDebugSample lodDebugSample_;
    float modelLodFadeWidth_=.15f;
    float modelLodScale_=1.f, shadowLodScale_=1.f, reflectionCullPixels_=0.f;
    RenderProfile profile_;
    uint32_t instanceLimit_=32;
    GeometryStats geometryStats_;
    GeometryOcclusion geometryOcclusion_;
    void prepareOcclusion();
    void drawGeometryBatch(const uint32_t* items, uint32_t count, int phase);
    bool geometryMainView_ = true;
    int geometryShadowSize_=0;
    std::string materialScheme_ = "default";
    MaterialQuality matQuality_ = MaterialQuality::High;
    std::vector<ModelItem> modelItems_;
    std::vector<std::shared_ptr<strata::StrataMetalRendererRequest>> strataMetalIcbRequests_;
    StrataPreviewStats strataPreviewStats_{};
    // Immutable rigid packet templates; views / shadows / depth are replayed
    // for the current camera. Stored items own no GPU or Model resources.
    struct StaticPacketEntry {
        ModelDraw draw;
        uint64_t geometryRevision = 0;
        uint64_t materialRevision = 0;
        // 0: conservative per-packet GPU-state equality. Nonzero: shared
        // versioned-owner signature, checked via a monotonic renderer serial.
        uint64_t sharedMaterialSerial = 0;
        uint32_t vertexBuffer = 0, indexBuffer = 0;
        uint64_t seen = 0;
        std::vector<Material> materialsSnapshot;
        std::vector<uint64_t> materialHashes;
        std::vector<int> selectedMeshes; // by node index; -1 = node without mesh
        // Node-level material assignments may be owned by a transient caller.
        // Compare a value snapshot on replay; never retain vector pointers.
        bool hasNodeMaterialOverride = false;
        std::vector<int> nodeMaterialSnapshot;
        std::vector<ModelItem> items;
    };
    static size_t staticPacketBytes(const StaticPacketEntry& packet) {
        return packet.items.size() * sizeof(ModelItem) +
            packet.materialsSnapshot.size() * sizeof(Material) +
            packet.materialHashes.size() * sizeof(uint64_t) +
            packet.selectedMeshes.size() * sizeof(int) +
            packet.nodeMaterialSnapshot.size() * sizeof(int);
    }
    // Reused per-draw scratch: hot packet replay must not allocate one vector
    // for every visible entity. Renderer3D submission is non-reentrant.
    struct StaticPacketNodeState {
        bool inView = false, inShadow = false;
        int mesh = -1;
        size_t level = 0;
        bool transitioning = false;
    };
    std::vector<StaticPacketNodeState> staticPacketNodeScratch_;
    // Immutable GPU material signatures shared by many static draw packets.
    // Key is an explicit owner token scoped to a Model, never Material* or a
    // temporary vector allocation address. Revisions are owner supplied.
    struct MaterialOwnerKey {
        const Model* model = nullptr;
        uint64_t ownerKey = 0;
        bool operator==(const MaterialOwnerKey&) const = default;
    };
    struct MaterialOwnerKeyHash {
        size_t operator()(const MaterialOwnerKey& p) const {
            const size_t a = std::hash<const Model*>{}(p.model);
            const size_t b = std::hash<uint64_t>{}(p.ownerKey);
            return a ^ (b + size_t(0x9e3779b9) + (a << 6) + (a >> 2));
        }
    };
    struct SharedMaterialEntry {
        uint64_t ownerRevision = 0, modelMaterialRevision = 0;
        uint64_t geometryRevision = 0, serial = 0, seen = 0;
        size_t count = 0;
        int minVertexOffsetQuality = 2147483647; // INT_MAX = no displacement
        std::vector<uint64_t> hashes; // resolved GPU state, computed once/revision
    };
    std::unordered_map<MaterialOwnerKey, SharedMaterialEntry, MaterialOwnerKeyHash>
        staticMaterialOwners_;
    uint64_t staticMaterialOwnerSerial_ = 0;
    uint64_t staticMaterialOwnerEpoch_ = 0;
    size_t staticMaterialOwnerBytes_ = 0;
    SharedMaterialStateStats sharedMaterialStateStats_{};
    const SharedMaterialEntry* cachedSharedMaterialState(
        const Model& model, const ModelDraw& draw,
        const std::vector<Material>& materials);
    std::unordered_map<uint64_t, StaticPacketEntry> staticRenderPackets_;
    size_t staticRenderPacketBytes_ = 0;
    StaticRenderPacketStats staticRenderPacketStats_{};
    bool staticRenderPacketsEnabled_ = false;
    uint64_t staticRenderPacketEpoch_ = 0;
    struct StaticCacheEntry {
        StaticModelCache cache;
        uint64_t seen = 0;
        uint32_t vertexBuffer = 0, indexBuffer = 0;
        uint64_t geometryRevision = 0;
    };
    std::unordered_map<uint64_t, StaticCacheEntry> staticModelCaches_;
    uint64_t staticModelCacheEpoch_ = 0;
    bool staticModelCacheEnabled_ = false;
    StaticModelCacheStats staticModelCacheStats_{};
    struct StaticEligibilityEntry {
        ModelStaticEligibility eligibility{};
        uint64_t geometryRevision = 0;
        uint64_t seen = 0;
        uint32_t vb = 0, ib = 0;
        size_t nodes = 0, meshes = 0, bindNodes = 0;
        size_t skins = 0, materials = 0;
        const GeometryData* geometry = nullptr;
    };
    std::unordered_map<const Model*, StaticEligibilityEntry> staticModelEligibility_;
    uint64_t staticEligibilityEpoch_ = 0;
    StaticEligibilityStats staticEligibilityStats_{};
    ModelStaticEligibility cachedStaticModelEligibility(const Model& source);
    struct MotionDeformPose {
        const Model* sourceModel = nullptr; // identity only, never dereference after frame
        mat4 world;
        std::array<float, size_t(kMaxPaletteJoints) * 12> joints{};
        std::array<float, kMaxMorphTargets> weights{};
        bool hasSkin = false;
        bool baked = false;
        float4 animation{}; // baked clip A/B rows and interpolation for this view
    };
    struct MotionRigidPose {
        const Model* sourceModel = nullptr;
        mat4 world;
    };
    struct ObjectMotionHistory {
        gfx::TextureHandle target;
        gfx::TextureHandle depth;
        gfx::TextureHandle reactive; // current-frame translucent coverage; no temporal content
        int width = 0, height = 0;
        uint64_t epoch = 0; // last observed PostProcess camera-cut generation
        bool valid = false;
        detail::MotionFrame<std::pair<uint64_t, int>, MotionRigidPose> previous;
        // Same node can draw different primitives with distinct skin palettes.
        detail::MotionFrame<std::tuple<uint64_t, int, size_t>, MotionDeformPose> previousDeformed;
    };
    void queueObjectMotionTexture(gfx::TextureHandle& texture,
                                  uint64_t lastSubmittedFence);
    std::map<uint64_t, ObjectMotionHistory> objectMotionViews_;
    PrismaGpuRetirementQueue<gfx::TextureHandle> motionRetired_;
    std::vector<gfx::TextureHandle> motionUnfenced_; // quarantined until GPU idle
    uint64_t motionLastSubmittedFence_ = 0; // 0: unknown, never guess
    ObjectMotionStats objectMotionStats_{};
    std::vector<MotionReactiveDraw> motionReactiveDraws_;
    std::vector<DisplayDraw> displayDraws_;
    OpaqueAoGeometryProvider opaqueAoGeometryProvider_{};
    OpaqueAoGpuGeometryProvider opaqueAoGpuGeometryProvider_{};
    std::shared_ptr<hybrid::HybridAoRendererCapture> automaticAoCapture_;
    bool automaticAoCaptureAllowed_{};
    bool automaticAoCaptureActive()const;
    void captureAutomaticAoModel(const ModelDraw& d,bool deformableStream) noexcept;
    bool publishAutomaticOpaqueAoGeometry(uint64_t token,hybrid::HybridAoGpuGeometrySnapshot& out);
    void resetAutomaticOpaqueAoGeometry() noexcept;
    void invalidateAutomaticAoModels();
    void releaseAutomaticAoCapture();
    // Opt-in ray tracing scene (RtScene.cpp); null = off, zero cost.
    std::shared_ptr<RtScene> rtScene_;
    RtDebugView rtDebugView_{};
    void updateRayTracingScene();
    // RT reflections (RtReflections.h): scene switched on for the post chain, tables, frame resources.
    bool rtSceneForReflections_ = false;
    bool rtReflectionsFrame_ = false;   // this frame publishes a traced scene to the post chain
    std::shared_ptr<rt::RtSceneTables> rtTables_;   // shared_ptr: complete type only in Renderer3DRayTracing.cpp
    std::shared_ptr<RtFrameResources> rtFrame_;
    bool prepareRayTracedReflections(PostProcess* post);
    bool publishRayTracedReflections(PostProcess* post);   // true = a traced scene was published
    void releaseRayTracedReflections();
    void refreshRayTracedReflectionLights(PostProcess* post);
    struct RtRegisteredObject { const Model* model = nullptr; const Mesh* mesh = nullptr; mat4 world; };
    std::unordered_map<uint64_t, RtRegisteredObject> rtRegistered_;
    float rtDistance_ = 64.0f;
    bool rtWholeScene_ = false;
    bool rtFoliage_ = false;
    uint32_t rtMaxRefits_ = 32, rtRefitInterval_ = 8, rtRebuildAfter_ = 120;
    float rtRefitDistance_ = 16.0f;
    std::shared_ptr<RtDeform> rtDeform_;                 // created with the RT scene
    std::map<uint64_t, RtSourceProvider> rtProviders_;
    bool rtProvidersCalled_ = false;                     // once per scene (render() may run twice)
    std::unordered_map<const Model*, uint32_t> rtPoseOrdinals_;   // per frame: draws without persistentId
    bool updateRayTracingPose(RtSourceItem& item);
    void beginRayTracingFrame();        // beginScene: RT sources + pose jobs of this scene
    void releaseRayTracingDeform();     // shutdown / scene off: pose buffers and the deform kernel
    void collectRayTracingModel(const ModelDraw& d, bool deformableStream, bool transient = false, bool automatic = false);
    void collectRayTracingMesh(const Mesh& mesh, const mat4& world, uint64_t objectId, bool transparent, float4 tint, bool automatic = false);
    void applyRayTracingEnvironment();   // AIVERSE_RT_SCENE / AIVERSE_RT_DEBUG (any app, at init)
    void drawRayTracingDebug(gfx::Device& dev, int width, int height);
    gfx::ShaderHandle objectMotionShader_;
    gfx::PipelineHandle objectMotionPipeline_;
    gfx::ShaderHandle objectMotionInstancedShader_;
    gfx::PipelineHandle objectMotionInstancedPipeline_;
    gfx::ShaderHandle objectMotionDeformedShader_;
    gfx::PipelineHandle objectMotionDeformedPipeline_;
    gfx::ShaderHandle objectMotionBakedShader_;
    gfx::PipelineHandle objectMotionBakedPipeline_;
    gfx::ShaderHandle objectMotionMaskedShader_;
    gfx::PipelineHandle objectMotionMaskedPipeline_;
    gfx::ShaderHandle objectMotionReactiveShader_;
    gfx::PipelineHandle objectMotionReactivePipeline_;
    gfx::ShaderHandle objectMotionReactiveCutoutShader_;
    gfx::PipelineHandle objectMotionReactiveCutoutPipeline_;
    gfx::PipelineHandle objectMotionReactiveMeshPipeline_; // MeshVertex water/translucency
    gfx::ShaderHandle objectMotionReactiveSkinShader_;
    gfx::PipelineHandle objectMotionReactiveSkinPipeline_;
    gfx::ShaderHandle objectMotionReactiveBakedShader_;
    gfx::PipelineHandle objectMotionReactiveBakedPipeline_;

    uint64_t modelDrawInvocation_=0; // reset per scene, no persistent identity
    std::array<const Model*,kMaxTrackedSubmissionModels> trackedModels_{};
    std::size_t trackedModelCount_=0;
    std::vector<ModelSubmittedPrimitive> modelSubmitted_;
    bool modelSubmissionTruncated_=false;
    bool modelSubmissionMainEncoded_=false;
    macro::ScreenDemandCollector macroTileDemandCollector_;
    macro::SelectedOpaqueCommands macroSelectedCommands_;
#if !defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)
    struct MarkupOpaqueRequest {
        std::uint64_t epoch=0,world=0;
        int width=0,height=0;
        markup::PixelOwnerDomain domain=markup::PixelOwnerDomain::RuntimeEcs;
    } markupOpaqueRequest_;
    markup::OpaqueMetadataReadback::Ptr markupOpaqueResult_;
    markup::FrameKey markupReactiveRequest_{};
    std::shared_ptr<markup::ReactiveCoverage> markupReactiveResult_;
    void captureMarkupOpaque(const gfx::PassDesc& mainPass,int w,int h);
    bool bindMarkupOpaqueModel(const macro::SelectedOpaqueCommand& command,std::uint32_t token);
#endif
    MacroOpaqueTilePass macroOpaqueTilePass_;
    uint64_t macroOpaqueTileSampleBudget_=0;
    uint32_t macroOpaqueTileMaxJobs_=0;
    macro::ScreenTileOrder macroOpaqueTileOrder_=macro::ScreenTileOrder::Scanline;
    gfx::PixelFormat macroOpaqueTileSampleFormat_=gfx::PixelFormat::RGBA16F;
    bool macroLocalTilesRequested_=false;
    uint64_t macroTileActiveViewEpoch_=0;
    macro::TileScratchPool macroTileScratch_;
    macro::ReplayViewScheduler macroReplayViewScheduler_;
    MacroLocalTileStats macroLocalTileStats_{};
    bool macroAutoDetail_=false;
    const Model* macroInspectedModel_=nullptr;
    std::vector<std::array<uint64_t,4>> macroInspectedTiers_;
    std::map<std::string,uint64_t> macroRefusals_;
    std::array<uint64_t,4> macroDetailDraws_{},macroThinDetailDraws_{},macroGranularDetailDraws_{},macroWindDetailDraws_{};
    bool macroSlabCaptureReady_=false;
    uint64_t macroSlabDraws_=0;
    bool macroSurfaceRayEnabled_=false,macroSurfaceRayMainPass_=false,macroSurfaceRayAdaptive_=false;
    bool macroSurfaceRayTemporal_=false,macroSurfaceRayHistory_=false;
    uint32_t macroSurfaceRayWidth_=0,macroSurfaceRayHeight_=0;
    macro::SurfaceRayRasterBudget macroSurfaceRayBudget_;
    std::shared_ptr<macro::SurfaceRaySourceCache> macroSurfaceRaySources_;
    macro::TemporalStamp macroTemporalStamp_{},macroTemporalIdentityStamp_{};
    macro::RigidTemporalFrame macroRigidMotion_{};
    std::vector<macro::TemporalReceiverSource> macroReceiverSources_;
    macro::TemporalReceiverFrame macroReceiverFrame_{};
    // Armed only around the original main opaque renderModels invocation.
    const gfx::PassDesc* macroReceiverMrtPass_=nullptr;
    bool macroTemporalTracking_=false;
    bool macroPortableReplaySeen_=false; // always veto canonical fallback after local replay
    // Material GPU-state equivalence is pass-independent within one scene.
    // Resolve each distinct (model, material) once for shadows, colour,
    // reflection and outline. All containers are cleared at beginScene(),
    // retaining capacity to avoid per-pass allocations. Distinct pointers
    // still require exact GPU-state equivalence, never pointer-only batching.
    struct MaterialStatePointer {
        const Material* material = nullptr;
        const Model* model = nullptr;
        bool operator==(const MaterialStatePointer&) const = default;
    };
    struct MaterialStatePointerHash {
        size_t operator()(const MaterialStatePointer& p) const {
            const size_t a = std::hash<const Material*>{}(p.material);
            const size_t b = std::hash<const Model*>{}(p.model);
            return a ^ (b + size_t(0x9e3779b9) + (a << 6) + (a >> 2));
        }
    };
    std::unordered_map<MaterialStatePointer, uint32_t, MaterialStatePointerHash> materialStateIds_;
    std::unordered_map<uint64_t, std::vector<uint32_t>> materialHashCandidates_;
    std::vector<uint32_t> materialRepresentatives_;
    std::vector<uint32_t> materialItemIds_; // UINT32_MAX = unclassified
    // Opt-in actual GPU-authored draw commands for static opaque primitives.
    GpuSceneDrawCommands gpuModelCommands_;
    GpuTwoPassOcclusion gpuHiZ_;
    gfx::BufferHandle gpuHiZEarly_{};
    std::vector<GpuOcclusionSpan> gpuHiZReplay_;
    uint32_t gpuHiZRetests_=0;
    bool gpuHiZEnabled_=true;
    std::vector<GpuPrimitiveDrawRecord> gpuModelRecords_;
    std::vector<uint32_t> gpuModelSlots_;
    bool gpuModelCommandsReady_ = false;
    // Adaptive GPU ICB may choose the baseline instancing renderer before
    // expensive material grouping and GPU command preparation.
    bool gpuAdaptiveInstancingFallback_ = false;
    uint32_t gpuPreflightGroups_ = 0;
    uint32_t gpuBatchCacheHits_ = 0, gpuBatchCacheMisses_ = 0;
    struct GpuBatchPlanItem {
        const Model* model = nullptr;
        const Material* material = nullptr;
        uint32_t itemIndex = 0, flags = 0, vb = 0, ib = 0;
        uint32_t bakedTex = 0, morphTex = 0;
        uint64_t materialHash = 0;
        bool operator==(const GpuBatchPlanItem&) const = default;
    };
    struct GpuBatchPlan {
        std::vector<GpuBatchPlanItem> signature;
        std::vector<std::vector<uint32_t>> groups;
    };
    GpuBatchPlan gpuBatchPlan_;
    uint64_t gpuModelFrame_ = 0;
    size_t gpuModelSubmission_ = 0;
    struct GpuEncodedBatch {
        std::vector<uint32_t> items;
        uint32_t token = 0;
        uint32_t macroReceiverOwnerMask=0; // exact CPU-authored U0 snapshot
        bool fusedMacro=false;
        gfx::TextureHandle macroNormalTexture{},macroHeightTexture{};
        uint64_t macroGeometryRevision=0,macroMaterialRevision=0;
        // Capture the exact external resources when GPU commands are
        // encoded. A Horizon revision switch can change bindings between
        // prepareGpuModelDraws() and the actual scene render pass.
        ModelVirtualTextureBinding virtualTexture;
        gfx::TextureHandle alphaCoverage;
        bool usesVirtualTexture = false;
        bool perCommandVt = false; // Metal opt-in per-command fragment ABI
        bool perCommandPbr = false; // exact per-command U2 and slots 1..6
        bool mixedVtResources = false; // actual different VT bindings
        bool mixedPbrResources = false;
        bool shaderGraph = false;
        bool mixedGraphSources = false;
        Material pbrPipelineSnapshot; // pipeline-only for per-command PBR; exact material for fused MACRO
        std::vector<GpuMaterialResourceTicket> perCommandTickets;
        // CPU table snapshot validates each command before ICB execution. The Metal GPU ICB
        // still inherits homogeneous fragment resources per submission.
        GpuMaterialResourceTicket materialResources;
    };
    GpuMaterialResourceTable gpuMaterialResources_{4096};
    // Set only around an opt-in per-command ICB draw submission.
    // Non-ICB direct/MDI batches must continue exact VT grouping.
    bool gpuIcbPerCommandMaterialSubmit_ = false;
    std::vector<GpuEncodedBatch> gpuEncodedBatches_;
    // Retained CPU packing scratch, never shared with the in-flight GPU buffers.
    std::vector<uint32_t> gpuIcbSourceSlotsScratch_;
    std::vector<float> gpuIcbInstancesScratch_;
    // Conservative automatic CPU/GPU authoring: previous successful batches
    // are feedback, not a GPU-duration estimate.
    uint32_t gpuIcbAutoMinimum_ = 64;
    uint32_t gpuIcbAutoMisses_ = 0;
    std::vector<uint8_t> gpuEncodedCovered_;
    uint32_t gpuEncodedDrawCalls_ = 0, gpuEncodedCommands_ = 0;
    uint32_t gpuIcbCandidates_ = 0, gpuIcbPrepared_ = 0;
    uint32_t gpuIcbRejected_ = 0, gpuIcbExecuteFailed_ = 0;
    uint32_t gpuIcbPerCommandVtExecuted_ = 0, gpuIcbMixedVtExecuted_ = 0;
    uint32_t gpuIcbPerCommandPbrSubmitted_ = 0, gpuIcbMixedPbrSubmitted_ = 0;
    uint32_t gpuIcbGraphSubmitted_ = 0, gpuIcbMixedGraphSubmitted_ = 0;
    uint32_t gpuModelEligible_ = 0, gpuModelDrawn_ = 0;
    uint32_t gpuModelDynamicEligible_ = 0, gpuModelLodEligible_ = 0;
    PersistentGpuScene persistentScene_;
    std::unique_ptr<PersistentGpuSceneUpload> persistentUpload_;
    GpuSceneCulling persistentCull_;
    struct PersistentEntry { GpuSceneHandle handle; uint64_t seen = 0; };
    std::unordered_map<uint64_t, PersistentEntry> persistentIds_;
    uint64_t persistentSceneEpoch_ = 0;
    PersistentSceneStats persistentStats_{};
    bool persistentSceneEnabled_ = false;
    void recordPersistentModel(const ModelDraw& d);
    void syncPersistentModels();
    std::vector<float> jointData_, morphData_, instData_;
    const ModelItem* lastItem_ = nullptr;   // state already bound (material, model textures, palette)
    std::vector<mat4> palette_;
    struct ParticleOwnerUniform {
        macro::AnalyticGpuParams surface;
        float4 scaleOffset, rotation;
    } particleOwner_;
    uint8_t particleOwnerMode_=0;
    gfx::TextureHandle particleOwnerHeight_, particleOwnerNormal_;
    std::vector<uint32_t> order_;
    std::vector<std::pair<uint32_t,uint32_t>> geometryRuns_;
    struct ModelShaderKey {
        uint32_t variant;
        std::shared_ptr<const graph::Program> graph;
        gfx::BlendMode blend = gfx::BlendMode::Opaque;
        uint8_t gbuffer = 0;    // MRT permutation 1..5, high bit = read-only depth-equal AO replay
        uint8_t subsurface = 0; // 1: SUBSURFACE permutation (SubsurfaceShaders.h, material block rows in U2)
        uint8_t macroAppearance = 0; // U6: 1 procedural albedo, 2 analytic grains, 3 continuous height, 4 combined surface
        uint8_t macroTilePass = 0; // independent U7 and metadata output ABI
        bool macroSlab=false; uint8_t particleSide=0,particleOwnerMode=0; // separate phase-2 U6 slab contract, never opaque MACRO mode
        bool sedimentSampling=false;
        uint16_t particleLayouts=0; // primary / coverage-owner shape families for mixed programs
        std::shared_ptr<const macro::SurfaceRayShaderSource> surfaceRay; // canonical cache entry, not material pointer
        bool mobileSingleCompare=false;
        bool sunVsmReceiver=false,sunVsmSplit=false,localSurfaceReceiver=false;
        bool operator==(const ModelShaderKey& other) const {
            if (mobileSingleCompare != other.mobileSingleCompare || sunVsmReceiver!=other.sunVsmReceiver || sunVsmSplit!=other.sunVsmSplit || localSurfaceReceiver!=other.localSurfaceReceiver) return false;
            if (variant != other.variant || blend != other.blend || gbuffer != other.gbuffer ||
                subsurface != other.subsurface || macroAppearance != other.macroAppearance || sedimentSampling!=other.sedimentSampling || particleLayouts!=other.particleLayouts ||
                macroTilePass != other.macroTilePass || macroSlab != other.macroSlab || particleSide!=other.particleSide || particleOwnerMode!=other.particleOwnerMode || surfaceRay!=other.surfaceRay) return false;
            if (graph == other.graph) return true;
            if (!graph || !other.graph) return false;
            // Material fragment and vertex shader source are backend-specific.
            // A GL-only comparison may alias two distinct MSL shader programs;
            // a mere texture count also loses the source binding identity.
            // Preserve the Virtual Texture permutation flag explicitly,
            // including graphs with an unused/disconnected VT node.
            return graph->domain == other.graph->domain &&
                   graph->glsl == other.graph->glsl &&
                   graph->msl == other.graph->msl &&
                   graph->vertexGlsl == other.graph->vertexGlsl &&
                   graph->vertexMsl == other.graph->vertexMsl &&
                   graph->textures == other.graph->textures &&
                   graph->outputs == other.graph->outputs &&
                   graph->usesVirtualTexture == other.graph->usesVirtualTexture &&
                   graph->minQuality == other.graph->minQuality;
        }
    };
    struct ShaderEntry { gfx::ShaderHandle shader; bool failed = false; gfx::Device::ShaderJob job; };
    bool warmingPipelines_ = false, warmingPending_ = false, asyncPipelineCompiles_ = false;
    bool warmingFailed_ = false;
    std::vector<std::pair<ModelShaderKey, gfx::Device::PipelineJob>> pendingModelPipes_;
    // Backend colour-target warmup may be asynchronous even when it returns
    // no ShaderJob/PipelineJob. Poll these handles without reloading Models.
    std::vector<gfx::PipelineHandle> pendingColorWarms_;
    // Do not re-poll or repeatedly count an HDR variant rejected by its backend.
    // Invalidated alongside its original model pipeline generation.
    std::vector<gfx::PipelineHandle> failedColorWarms_;
    uint64_t colorWarmPollAttempts_=0,colorWarmReady_=0,colorWarmFailed_=0;
    std::vector<std::pair<ModelShaderKey, ShaderEntry>> modelShaders_;
    std::vector<std::pair<ModelShaderKey, gfx::PipelineHandle>> modelPipes_;
    gfx::TextureHandle white_, black_, flatNormal_;
    // One-view borrowed atlas; beginScene drops it before the next view.
    // U6 (nine float4, GiDynamicShaders.h): per cascade origin+1/spacing,
    // dimensions+probe offset, ring(+cascade count in cascade 0).
    gfx::TextureHandle dynamicGiAtlas_{};
    std::array<float,36> dynamicGiUniforms_{};
    gfx::PipelineHandle currentPipe_;
    std::string modelError_;
    // baked lighting (Renderer3DBaked.cpp)
    const BakedLighting* baked_ = nullptr;
    BakedQuality bakedQuality_ = BakedQuality::High;
    uint32_t bakedLightmapped_ = 0, bakedProbed_ = 0, bakedCountLm_ = 0, bakedCountPr_ = 0;
    ModelCapture capture_;
    ModelPacketTap modelPacketTap_;
    GeometryPacketTap geometryPacketTap_;
    bool suppressGeometryTap_=false;
    void bakedItem(ModelItem& it, const ModelDraw& d, int node);
    void bindBakedGI(const ModelItem& it);
    uint32_t visibilityMask_ = ~0u;
};

} // namespace aiverse::render
