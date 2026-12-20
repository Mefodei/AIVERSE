#pragma once
// Opt-in bridge from AIVERSE's existing CPU Model to Strata import assets.
// This deliberately does not create render buffers or submit draw commands.
#include "StrataBuilder.h"
#include "Model.h"

#include <cstdint>
#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace aiverse::render::strata {

struct ModelPrimitiveAsset {
    uint32_t mesh = 0;
    uint32_t primitive = 0;
    uint32_t material = 0;
    Asset geometry; // owned CPU indices/meshlets/hierarchy
    struct Span { uint32_t first=0, count=0; };
    std::vector<Span> meshGroups; // one range per hierarchy node
    std::vector<uint32_t> meshWords; // v3 upload-ready headers, remaps and triangles
};

struct ModelPrimitiveSkip {
    uint32_t mesh = 0;
    uint32_t primitive = 0;
    std::string reason;
};
struct ModelAsset {
    std::vector<ModelPrimitiveAsset> primitives;
    std::vector<ModelPrimitiveSkip> skipped;
    // Stage17.2: only buildModelAsset's source-wide positional seam audit
    // may certify compatibility between different material/mesh partitions.
    bool sourceSeamsCertified=false;
    uint64_t sharedGeometricBoundarySegments=0;
};

// Asset extraction is read-only and transactional. Preserves LOD0, node
// hierarchy, material IDs, geometry attributes and all Model indices.
// Excludes incompatible dynamic, translucent and skin/morph inputs.
// Does NOT automatically activate Strata in the production renderer.
bool buildModelAsset(const Model& model, const BuildOptions& options,
                     ModelAsset& out, std::string* error = nullptr,
                     bool allowPreparedRootLods = false,
                     bool tolerateSourceSeamDefects = false);

// Per-GeometryScene optional CPU staging. Keeps exactly one Strata asset per
// *source model*, independent of the number of scene instances. No GPU handles,
// draw submission, ECS state, renderer ownership or per-frame work.
struct StagingStats {
    uint32_t stagedSources = 0;
    uint32_t skippedSources = 0;
    uint32_t failedSources = 0;
    uint32_t stagedPrimitives = 0;
    uint32_t skippedPrimitives = 0;
    uint64_t clusterNodes = 0;
    uint64_t meshlets = 0;
    uint64_t indexBytes = 0; // auxiliary Strata flat index storage only
    // Stage17: offline-only seam certification; not an estimate of
    // actual VRAM or shader-level pixel/depth parity.
    uint64_t seamCertifiedPrimitives = 0, seamRejectedParents = 0;
    uint64_t crossMaterialMatchedSeams = 0;
    uint32_t crossMaterialCertifiedSources = 0;
    // Cooked assets (StrataCooked.h): loaded instead of built, written by a
    // cook pass, or rejected as stale (then built as before).
    uint32_t cookedLoadedSources = 0, cookedWrittenSources = 0, cookedStaleSources = 0;
    uint32_t cookedMissingSources = 0, cookedRejectedSources = 0;
    float cookedLoadMs = 0, buildMs = 0;
};

// Where cooked assets come from and go to. `read` receives the hashed file
// name (cookedFilename) and may read from a folder, an APK or a pack.
struct CookIo {
    std::function<bool(const std::string& name, std::string& bytes)> read;
    std::string readLocation;   // shown in diagnostics before the file name (e.g. "strata/cooked/")
    std::string writeDirectory; // non-empty: write a cooked file for every built source
    // Optional progress lines (loaded / stale, rebuilding / written), emitted
    // as they happen so a minutes-long rebuild is announced before it starts.
    std::function<void(const std::string& line)> log;
    bool cookedOnly = false; // Game loads may decode but must never run the builder.
};

// Per-source outcome of the cooked read/write, for logs and reports.
struct CookRecord {
    enum class Status : uint8_t {
        Off,      // no cooked folder configured (and no cook pass)
        Loaded,   // hierarchy read from the cooked file, no build
        Missing,  // cooked folder configured, file not found
        Stale,    // file found, key differs: built
        Rejected, // file found, unreadable (format/version/corrupt): built
        Built     // cook pass without a cooked folder: built
    };
    std::string key, file;   // source key, cooked file (location + hashed name)
    Status status = Status::Off;
    std::string reason;      // stale: which key fields differ; missing: path; rejected: why
    bool written = false;    // a cook file was written for this source
    std::string writeError;
    float readMs = 0, buildMs = 0, previousBuildMs = 0; // previousBuildMs: from a stale v2 file
    uint64_t bytes = 0, triangles = 0, signature = 0;
};
const char* cookStatusName(CookRecord::Status status);

// The upload preparation a source gets when every instance draws it through
// STRATA: no generated LOD chain (it never draws), rigid LOD pool policy.
// Shared by GeometryScene (owner or worker thread) and the offline cook, so
// both hash the same prepared geometry. CPU only, worker-safe.
void prepareStrataOnlySource(Model& model);

class SceneStaging {
public:
    // Bounds cap staging work on unexpectedly massive models. They must
    // admit the sources STRATA exists for (scans and buildings of millions
    // of triangles); the geometry scene's own vertex budget still applies.
    // A skipped or failed source never prevents the existing renderer drawing it.
    struct Limits {
        size_t maxVerticesPerSource = 8000000;
        size_t maxIndicesPerSource = 24000000;
    };
    SceneStaging() = default;
    explicit SceneStaging(const BuildOptions& options) : options_(options) {}
    bool stage(const std::string& key, const Model& model);
    void clear();
    // Offline/editor export of staged, immutable index-page archives. Writes
    // one deterministic hashed filename per source key. Never performs GPU
    // allocation or uses game-thread rendering resources.
    bool writeDiskArchives(const std::string& directory,
                           std::vector<std::string>* failures=nullptr) const;
    // Export one staged source while its prepared CPU vertices are still alive.
    // No model references or copies survive this call.
    bool writeDiskArchives(const std::string& directory, const std::string& sourceKey,
                           const Model& prepared, std::string* error) const;
    // The owning scene calls this ONLY after an archive has been verified
    // AND pinned roots uploaded, and only without GPU metadata/diagnostic
    // consumers that require the full CPU index payload. Returns bytes
    // physically released from the staged STRATA asset (not Model buffers).
    // GPU buffers own the payload once all models have been staged.
    void releaseMeshUploadData() {
        for (auto& [key,asset]:assets_)
            for (auto& p:asset.primitives) std::vector<uint32_t>().swap(p.meshWords);
    }
    size_t discardArchivedCpuIndices(const std::string& key);
    const ModelAsset* find(const std::string& key) const;
    const StagingStats& stats() const { return stats_; }
    const std::vector<std::string>& warnings() const { return warnings_; }
    const std::vector<CookRecord>& cookRecords() const { return cookRecords_; }
    void setLimits(Limits value) { limits_ = value; }
    // Portable mode prepares the CPU model BEFORE staging, then stages only
    // meshes referenced directly by source nodes, not generated LOD children.
    // Default false retains older diagnostic import exclusion rules.
    void setAllowPreparedRootLods(bool value) { allowPreparedRootLods_ = value; }
    // Production scenes: see auditModelSourceSeams(tolerant).
    void setTolerateSourceSeamDefects(bool value) { tolerateSourceSeamDefects_ = value; }
    void setCookIo(CookIo io) { cook_ = std::move(io); }
    // Keep meshlet vertex/triangle tables after staging (GPU cluster paths).
    void setRetainMeshlets(bool value) { retainMeshlets_ = value; }
private:
    CookIo cook_;
    bool retainMeshlets_ = false;
    BuildOptions options_{};
    Limits limits_{};
    StagingStats stats_{};
    bool allowPreparedRootLods_ = false;
    bool tolerateSourceSeamDefects_ = false;
    std::map<std::string, ModelAsset> assets_;
    std::vector<std::string> warnings_;
    std::vector<CookRecord> cookRecords_;
};

} // namespace aiverse::render::strata
