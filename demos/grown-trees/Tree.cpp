// TerraWeave grown trees for the web demo: the engine's own growth, meshes and pictures, handed to a WebGL2 page.
// Vertex: position (m), normal, uv, light that reaches the place, freedom in the wind. Ten floats.
#include "engine/world/TerraWeaveArborForms.h"
#include "engine/world/TerraWeaveArborGrowthMesh.h"
#include "engine/world/TerraWeaveGrassTuft.h"
#include "engine/world/TerraWeavePlantMacro.h"
#include "engine/world/TerraWeaveSprigAtlas.h"
#include <emscripten/emscripten.h>
#include <map>
#include <memory>

using namespace aiverse::terraweave;

namespace {
struct Part { std::vector<float> vertices; std::vector<uint32_t> indices; };
constexpr int kLevels = 6;  // 0..2 in leaf, 3..5 wood in winter
Part gParts[kLevels][2];    // wood, leaves
Part gTuft;
float gInfo[4];             // height, crown radius, branches, shoots
std::unique_ptr<SprigAtlas> gPicture;

void split(const ArborMesh& mesh, Part* out, bool keepStraw = false) {
    for (int kind = 0; kind < 2; ++kind) {
        Part& p = out[kind]; p.vertices.clear(); p.indices.clear();
        std::vector<uint32_t> remap(mesh.vertices.size(), UINT32_MAX);
        for (uint32_t i : mesh.indices) {
            const auto& v = mesh.vertices[i];
            if (v.material != kind) continue;
            if (remap[i] == UINT32_MAX) {
                remap[i] = uint32_t(p.vertices.size() / 10);
                const float dry = float(v.color >> 8 & 255) / 255.f;
                for (float f : {v.x * .01f, v.y * .01f, v.z * .01f, v.nx, v.ny, v.nz, keepStraw ? dry : v.u, v.v, float(v.color & 255) / 255.f, float(v.color >> 24) / 255.f}) p.vertices.push_back(f);
            }
            p.indices.push_back(remap[i]);
        }
    }
}
}  // namespace

extern "C" {
EMSCRIPTEN_KEEPALIVE int speciesCount() { return int(arborSpecies().size()); }
EMSCRIPTEN_KEEPALIVE const char* speciesName(int i) { static std::string s; s = arborSpecies()[size_t(i)].name; return s.c_str(); }
EMSCRIPTEN_KEEPALIVE float speciesSize(int i, int what) { const auto& f = arborSpecies()[size_t(i)].form; return float(what ? f.crownRadiusCm : f.heightCm) * .01f; }
EMSCRIPTEN_KEEPALIVE float speciesTint(int i, int channel) { return arborSpecies()[size_t(i)].barkTint[size_t(channel)]; }
EMSCRIPTEN_KEEPALIVE int speciesSmoothBark(int i) { return arborSpecies()[size_t(i)].bark == "birch_bark"; }

// Heights and crowns in percent of the species.
EMSCRIPTEN_KEEPALIVE void grow(int i, uint32_t seed, int heightPercent, int crownPercent) {
    const ArborSpecies& s = arborSpecies()[size_t(i)];
    ArborGrowthForm form = s.form;
    form.heightCm = form.heightCm * heightPercent / 100;
    form.crownRadiusCm = form.crownRadiusCm * crownPercent / 100;
    const auto growth = growArbor(form, detail::mix64(uint64_t(seed) * 1000003 + s.name.size() * 104729));
    std::vector<int32_t> owner;
    (void)growthSkeleton(growth, 1, &owner);
    const auto sprigs = growthSprigs(growth, owner);
    const float sprigCm = makeSprig(s.leaf, 1).sizeCm * float(s.sprigPermille) * .001f;
    for (int level = 0; level < 3; ++level) {
        split(buildGrownMesh(growth, owner, sprigs, grownTier(TreeLOD(level), sprigCm, sprigs.size())), gParts[level]);
        ArborMesh bare; appendGrownWood(bare, growth, owner, bareTier(TreeLOD(level), float(form.trunkRadiusCm)));
        split(bare, gParts[level + 3]);
    }
    gInfo[0] = float(form.heightCm) * .01f; gInfo[1] = float(form.crownRadiusCm) * .01f;
    gInfo[2] = float(growth.chains.size()); gInfo[3] = float(sprigs.size());
}
EMSCRIPTEN_KEEPALIVE float info(int k) { return gInfo[k]; }
EMSCRIPTEN_KEEPALIVE const void* part(int level, int kind, int what) {
    const Part& p = gParts[level][kind];
    return what ? static_cast<const void*>(p.indices.data()) : p.vertices.data();
}
EMSCRIPTEN_KEEPALIVE int partSize(int level, int kind, int what) { const Part& p = gParts[level][kind]; return int(what ? p.indices.size() : p.vertices.size()); }

// The four shoots of a leaf kind, 2 x 2.
EMSCRIPTEN_KEEPALIVE void paintLeaves(int i, int size) {
    gPicture = std::make_unique<SprigAtlas>(size);
    const auto& leaf = arborSpecies()[size_t(i)].leaf; const float cm = makeSprig(leaf, 1).sizeCm;
    for (int k = 0; k < 4; ++k) paintSprig(*gPicture, makeSprig(leaf, 97 + uint64_t(k) + 1), {k % 2 * size / 2, k / 2 * size / 2, size / 2, size / 2}, cm, 2);
    bleedSprigAtlas(*gPicture);
}
EMSCRIPTEN_KEEPALIVE void paintBark(int smooth, int size) { gPicture = std::make_unique<SprigAtlas>(size); paintBarkMicro(*gPicture, smooth ? .1f : .8f, 11); }
EMSCRIPTEN_KEEPALIVE const uint8_t* picture(int k) { return (k == 0 ? gPicture->colour : k == 1 ? gPicture->normal : gPicture->surface).data(); }

EMSCRIPTEN_KEEPALIVE void growTuft(int seed) {
    Part both[2]; split(buildGrassTuft(*findGrassTuft("fescue"), detail::mix64(uint64_t(seed)), grassTuftTier(2)), both, true);
    gTuft = std::move(both[1].indices.empty() ? both[0] : both[1]);
}
EMSCRIPTEN_KEEPALIVE const void* tuft(int what) { return what ? static_cast<const void*>(gTuft.indices.data()) : gTuft.vertices.data(); }
EMSCRIPTEN_KEEPALIVE int tuftSize(int what) { return int(what ? gTuft.indices.size() : gTuft.vertices.size()); }
}
