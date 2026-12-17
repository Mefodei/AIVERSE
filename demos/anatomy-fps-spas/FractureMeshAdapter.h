#pragma once
// Thin demo presentation adapter converting engine-agnostic aiverse::geometry::fracture
// SplitMesh / ShardOutput into packed multi-node immutable render::Model assets (Vulkan /
// Metal / GL33 / GLES3 parity) with borrowed PBR textures and GPU-fenced retirement.
// This is a render-side view helper only (pending SHATTER D6); structural destruction state
// and debris lifecycle are owned by SHATTER (engine/destruction/, docs/agents/destruction.md).

#include "ProceduralPbrTextureUtil.h"
#include "SchismMaterialBank.h"
#include "engine/geometry/fracture/MeshFractureTypes.h"
#include "engine/render/AsyncResourceRetirementQueue.h"
#include "engine/render/GpuResourceRetirement.h"
#include "engine/render/Model.h"
#include "engine/render/Renderer3D.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::demo::anatomy_fps {

struct PackedFractureModel final {
    std::unique_ptr<render::Model> model;
    std::vector<render::float3> shardBindCentroids; // Original object-local COM per node/shard
    std::vector<uint8_t> shardAliveMask;            // 1 = visible, 0 = despawned/re-split (O(1) hide via nodeMask)
    uint64_t gpuBytes = 0;                          // Exact VB + IB logical bytes
    uint64_t generationId = 0;
};

// Host-owned nonblocking GPU-fenced retirement & VRAM budget controller for Schism dynamic models
// and per-actor storage buffers. Uses Device::beginResourceRetirement() / GpuResourceRetirement
// rather than guessed frame counts, and always invalidates Renderer3D caches before retiring.
class SchismGpuRetirementManager final {
public:
    static constexpr std::size_t kMaxLiveFractureGroups = 64u;
    static constexpr uint64_t kMaxLiveFractureBytes = 4u * 1024u * 1024u; // 4 MiB VB+IB cap

    void retireModel(gfx::Device& device,
                     render::Renderer3D* renderer,
                     std::unique_ptr<render::Model> model,
                     uint64_t bytes = 0) {
        if (!model) return;
        if (renderer) {
            renderer->invalidateModelCachesFor(model.get());
        }
        RetiredModel entry;
        entry.model = std::move(model);
        entry.bytes = bytes;
        modelQueue_.enqueueFrom(entry);
        (void)device;
    }

    // Retires a raw GPU buffer (e.g. VividWoundDeformer's immutable Storage vertexOverride).
    // Note: gpuSubmissionFence() is nonzero during an active frame; if called outside a frame,
    // enqueueing into bufferQueue_ routes through beginResourceRetirement() on the next frame boundary.
    void retireBuffer(gfx::Device& device, gfx::BufferHandle& handle, uint64_t bytes = 0) {
        if (!handle.valid()) return;
        if (device.gpuSubmissionFence() != 0u) {
            fencedBuffers_.retire(device, handle, bytes);
        } else {
            gfx::BufferHandle moved = handle;
            handle = {};
            bufferQueue_.enqueueFrom(moved);
        }
    }

    // Call once per frame at the pre-render boundary (outside render passes) before new draws.
    void collectAtFrameBoundary(gfx::Device& device) {
        if (!device.gpuHealthy()) {
            fencedBuffers_.abandonDevice(device);
            return;
        }
        (void)fencedBuffers_.collect(device);

        auto beginFn = [&]() -> uint64_t { return device.beginResourceRetirement(); };
        auto completeFn = [&](uint64_t tok) -> bool { return device.resourceRetirementComplete(tok); };
        auto closeFn = [&](uint64_t tok) { device.endResourceRetirement(tok); };
        auto waitFn = [&]() -> bool { return device.waitForResourceIdle(); };
        auto failedFn = [&](uint64_t tok) -> bool {
            return device.resourceRetirementStatus(tok) == gfx::ResourceRetirementStatus::Failed;
        };

        (void)modelQueue_.collect(
            beginFn, completeFn, closeFn, waitFn,
            [&](RetiredModel& entry) {
                if (entry.model) {
                    render::releaseModel(device, *entry.model);
                    entry.model.reset();
                }
            },
            failedFn);

        (void)bufferQueue_.collect(
            beginFn, completeFn, closeFn, waitFn,
            [&](gfx::BufferHandle& h) {
                if (h.valid()) {
                    device.destroyBuffer(h);
                    h = {};
                }
            },
            failedFn);
    }

    // Shutdown / reset drain: waits for explicit GPU idle before destroying all retired resources.
    void drainOnShutdown(gfx::Device& device) {
        if (!device.gpuHealthy()) {
            fencedBuffers_.abandonDevice(device);
            return;
        }
        const bool idleOk = device.waitForResourceIdle();
        if (idleOk) {
            (void)fencedBuffers_.drainAfterGpuIdle(device);
        } else {
            fencedBuffers_.abandonDevice(device);
        }
        auto waitFn = [&]() -> bool { return idleOk; };
        auto abandonFn = [&](uint64_t tok) { device.abandonRetirementTokenAfterIdle(tok); };
        (void)modelQueue_.drain(waitFn, abandonFn, [&](RetiredModel& entry) {
            if (entry.model) {
                render::releaseModel(device, *entry.model);
                entry.model.reset();
            }
        });
        (void)bufferQueue_.drain(waitFn, abandonFn, [&](gfx::BufferHandle& h) {
            if (h.valid()) {
                device.destroyBuffer(h);
                h = {};
            }
        });
    }

    std::size_t pendingModels() const noexcept { return modelQueue_.pending(); }
    std::size_t pendingBuffers(const gfx::Device& device) const {
        return bufferQueue_.pending() + fencedBuffers_.stats(device).buffers;
    }

    // Live dynamic fracture VRAM budget tracking (bounded cap: 64 groups / 4 MiB VB+IB).
    void trackLiveFracture(uint64_t gpuBytes) noexcept {
        ++liveFractureGroups_;
        liveFractureBytes_ += gpuBytes;
    }
    void untrackLiveFracture(uint64_t gpuBytes) noexcept {
        if (liveFractureGroups_ > 0u) --liveFractureGroups_;
        liveFractureBytes_ = (liveFractureBytes_ > gpuBytes) ? (liveFractureBytes_ - gpuBytes) : 0u;
    }
    bool overFractureBudget() const noexcept {
        return liveFractureGroups_ > kMaxLiveFractureGroups || liveFractureBytes_ > kMaxLiveFractureBytes;
    }
    std::size_t liveFractureGroups() const noexcept { return liveFractureGroups_; }
    uint64_t liveFractureBytes() const noexcept { return liveFractureBytes_; }

private:
    struct RetiredModel {
        std::unique_ptr<render::Model> model;
        uint64_t bytes = 0;
        RetiredModel() noexcept = default;
        RetiredModel(RetiredModel&&) noexcept = default;
        RetiredModel& operator=(RetiredModel&&) noexcept = default;
    };

    render::AsyncResourceRetirementQueue<RetiredModel> modelQueue_;
    render::AsyncResourceRetirementQueue<gfx::BufferHandle> bufferQueue_;
    render::GpuResourceRetirement fencedBuffers_;
    std::size_t liveFractureGroups_ = 0;
    uint64_t liveFractureBytes_ = 0;
};

struct FractureMeshAdapter final {
    static render::ModelVertex toModelVertex(const geometry::fracture::SplitVertex& src,
                                             render::float3 pivotOffset,
                                             bool darkenSeam) noexcept {
        using namespace render;
        ModelVertex mv{};
        mv.pos = {src.pos[0] - pivotOffset.x, src.pos[1] - pivotOffset.y, src.pos[2] - pivotOffset.z};
        mv.nrm = {src.normal[0], src.normal[1], src.normal[2]};
        mv.uv = {src.uv[0], src.uv[1]};
        mv.tangent = {src.tangent[0], src.tangent[1], src.tangent[2], src.tangent[3]};
        uint32_t col = src.color;
        if (darkenSeam && (src.flags & geometry::fracture::kSplitVertexSeam) != 0u) {
            const uint8_t r = static_cast<uint8_t>((col & 0xFFu) * 82u / 100u);
            const uint8_t g = static_cast<uint8_t>(((col >> 8) & 0xFFu) * 82u / 100u);
            const uint8_t b = static_cast<uint8_t>(((col >> 16) & 0xFFu) * 82u / 100u);
            const uint8_t a = static_cast<uint8_t>((col >> 24) & 0xFFu);
            col = rgba(r, g, b, a);
        }
        mv.color = col;
        for (int k = 0; k < 4; ++k) {
            mv.joints[k] = src.joints[static_cast<std::size_t>(k)];
            mv.weights[k] = src.weights[static_cast<std::size_t>(k)];
        }
        return mv;
    }

    // Packs a single SplitMesh into a 1-node dedicated immutable render::Model.
    static PackedFractureModel uploadSingleSplitMesh(gfx::Device& device,
                                                     const SchismMaterialBank& bank,
                                                     const geometry::fracture::SplitMesh& splitMesh,
                                                     SchismMaterialId exteriorMat,
                                                     SchismMaterialId capMat,
                                                     const char* label = "fracture/single",
                                                     uint64_t generationId = 1u) {
        geometry::fracture::ShardOutput single{};
        single.shardId = 1u;
        single.mesh = splitMesh;
        const std::array<geometry::fracture::ShardOutput, 1> arr{std::move(single)};
        return uploadPackedShards(device, bank, arr, exteriorMat, capMat, label, generationId, false);
    }

    // Packs K fractured ShardOutputs (e.g. Voronoi glass/wall shatter or plane-cut halves)
    // into ONE immutable VB/IB render::Model with 1 runtimeMutable Node + MeshDef per shard.
    // All textures are borrowed from SchismMaterialBank (zero texture VRAM duplication).
    static PackedFractureModel uploadPackedShards(gfx::Device& device,
                                                  const SchismMaterialBank& bank,
                                                  std::span<const geometry::fracture::ShardOutput> shards,
                                                  SchismMaterialId exteriorMat,
                                                  SchismMaterialId capMat,
                                                  const char* label = "fracture/packed",
                                                  uint64_t generationId = 1u,
                                                  bool recenterToCentroid = true) {
        using namespace render;
        PackedFractureModel out;
        out.generationId = generationId;
        if (shards.empty()) return out;

        auto model = std::make_unique<Model>();
        model->path = label ? label : "fracture/packed";
        ProceduralPbrUtil::configureDynamicModelBatching(*model);

        const int extMatIdx = bank.bindMaterial(*model, exteriorMat);
        const int capMatIdx = bank.bindMaterial(*model, capMat);
        const bool darkenSeam = (capMat != SchismMaterialId::GlassFrostedCap);

        out.shardBindCentroids.reserve(shards.size());
        out.shardAliveMask.reserve(shards.size());

        for (std::size_t si = 0; si < shards.size(); ++si) {
            const auto& shard = shards[si];
            const auto& sm = shard.mesh;
            const float3 centroid = recenterToCentroid
                ? float3{shard.props.centroid[0], shard.props.centroid[1], shard.props.centroid[2]}
                : float3{0.0f, 0.0f, 0.0f};
            out.shardBindCentroids.push_back(centroid);

            if (sm.empty() || !sm.valid()) {
                // Keep 1:1 node indexing with shards even if a shard was degenerate.
                Node emptyNode;
                emptyNode.name = "shard_" + std::to_string(si);
                emptyNode.mesh = -1;
                emptyNode.runtimeMutable = true;
                model->nodes.push_back(std::move(emptyNode));
                out.shardAliveMask.push_back(0u);
                continue;
            }

            const uint32_t vBase = static_cast<uint32_t>(model->vertices.size());
            model->vertices.reserve(model->vertices.size() + sm.vertices.size());
            for (const auto& sv : sm.vertices) {
                model->vertices.push_back(toModelVertex(sv, centroid, darkenSeam));
            }
            const uint32_t vCount = static_cast<uint32_t>(sm.vertices.size());

            // Partition triangle indices cleanly into exterior vs interior cap primitives.
            std::vector<uint32_t> extIndices;
            std::vector<uint32_t> capIndices;
            const std::size_t triCount = sm.triangleCount();
            extIndices.reserve(sm.indices.size());
            capIndices.reserve(sm.indices.size() / 3u);
            for (std::size_t t = 0; t < triCount; ++t) {
                const uint32_t i0 = vBase + sm.indices[t * 3u + 0u];
                const uint32_t i1 = vBase + sm.indices[t * 3u + 1u];
                const uint32_t i2 = vBase + sm.indices[t * 3u + 2u];
                auto& dst = sm.triangleIsCap(t) ? capIndices : extIndices;
                dst.push_back(i0);
                dst.push_back(i1);
                dst.push_back(i2);
            }

            MeshDef meshDef;
            meshDef.name = "shard_" + std::to_string(si);

            auto pushPrim = [&](const std::vector<uint32_t>& tris, int matIdx, bool rebuildTangents) {
                if (tris.empty()) return;
                const uint32_t iBase = static_cast<uint32_t>(model->indices.size());
                model->indices.insert(model->indices.end(), tris.begin(), tris.end());
                if (rebuildTangents) {
                    render::generateTangents(model->vertices, model->indices, iBase, static_cast<uint32_t>(tris.size()));
                }
                Primitive prim;
                prim.material = matIdx;
                prim.firstVertex = vBase;
                prim.vertexCount = vCount;
                prim.firstIndex = iBase;
                prim.indexCount = static_cast<uint32_t>(tris.size());
                prim.shadowBatched = false;
                meshDef.primitives.push_back(prim);
            };

            pushPrim(extIndices, extMatIdx, false);
            pushPrim(capIndices, capMatIdx, true);

            const int meshIdx = static_cast<int>(model->meshes.size());
            model->meshes.push_back(std::move(meshDef));

            Node node;
            node.name = "shard_" + std::to_string(si);
            node.mesh = meshIdx;
            node.runtimeMutable = true;
            model->nodes.push_back(std::move(node));
            out.shardAliveMask.push_back(1u);
        }

        if (model->vertices.empty() || model->indices.empty()) {
            return out;
        }
        out.gpuBytes = static_cast<uint64_t>(model->vertices.size()) * sizeof(ModelVertex) +
                       static_cast<uint64_t>(model->indices.size()) * sizeof(uint32_t);
        model->finalize();
        // Dynamic fractured shards scatter across the bay via ModelDraw::nodeWorld;
        // expand model bounds so Renderer3D never frustum-culls scattered shards or off-origin props.
        model->boundsMin = {-14.0f, -4.0f, -14.0f};
        model->boundsMax = { 14.0f,  8.0f,  14.0f};
        if (!render::uploadModel(device, *model)) {
            out.gpuBytes = 0;
            return out;
        }
        out.model = std::move(model);
        return out;
    }

    // Submits a packed multi-node fracture model cleanly via ModelDraw::nodeWorld + nodeMask.
    static void drawPackedModel(render::Renderer3D& renderer,
                                const PackedFractureModel& packed,
                                const std::vector<render::mat4>& shardWorldTransforms,
                                const render::mat4& rootWorld = render::mat4::identity()) {
        if (!packed.model || shardWorldTransforms.size() != packed.model->nodes.size()) {
            return;
        }
        render::ModelDraw draw;
        draw.model = packed.model.get();
        draw.world = rootWorld;
        draw.nodeWorld = &shardWorldTransforms;
        draw.nodeMask = &packed.shardAliveMask;
        draw.persistentId = 0; // Required by Renderer3D when using ModelDraw::nodeMask
        renderer.drawModel(draw);
    }
};

} // namespace aiverse::demo::anatomy_fps
