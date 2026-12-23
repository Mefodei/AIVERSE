// Grown trees (TreeProfile::grownForm) -> render::Model: three merged levels, leaves with their own pictures.
// Wind rigs use the vertex colours, so the light inside the crown travels in the atlas: every sprig is there
// once per step of light, with that light as occlusion. Material 0 bark, 1 foliage; the foliage brings its
// textures (near grey: the season gives the colour), the bark a painted tile
// that a project's own bark replaces (applyBotanicalTexture).
#pragma once
#include "engine/render/Model.h"
#include "engine/render/Subsurface.h"
#include "engine/world/TerraWeaveArborGrownTree.h"
#include "engine/world/TerraWeaveArborGrowthMesh.h"
#include "engine/world/TerraWeavePlantMacro.h"
#include "engine/world/TerraWeaveSprigAtlas.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>

namespace aiverse::terraweave {

struct GrownTreeModelSettings {
    int sprigPixels = 384;     // a sprig in the foliage colour; relief and surface take half
    float reducedPixels = 420, minimalPixels = 130; // whole-tree projected size
};

namespace grown_model_detail {
inline constexpr uint32_t kSprigs = 4, kLight = 3; // atlas columns, rows
inline float lightOf(uint32_t row) { return .52f + .48f * float(row) / float(kLight - 1); }

inline render::Image halved(const render::Image& in, std::string name) {
    render::Image out; out.name = std::move(name); out.repeat = false; out.width = in.width / 2; out.height = in.height / 2;
    out.rgba.resize(size_t(out.width) * size_t(out.height) * 4);
    for (int y = 0; y < out.height; ++y) for (int x = 0; x < out.width; ++x) for (int k = 0; k < 4; ++k) {
        const auto at = [&](int i, int j) { return int(in.rgba[(size_t(2 * y + j) * size_t(in.width) + size_t(2 * x + i)) * 4 + size_t(k)]); };
        out.rgba[(size_t(y) * size_t(out.width) + size_t(x)) * 4 + size_t(k)] = uint8_t((at(0, 0) + at(1, 0) + at(0, 1) + at(1, 1) + 2) / 4);
    }
    return out;
}
struct LeafPictures { std::vector<render::Image> images; float sprigCm = 0; };
// Painted once per kind of leaf and size, every prototype copies them.
inline std::shared_ptr<const LeafPictures> leafPictures(std::string_view leaf, int cell) {
    static std::mutex lock; static std::map<std::pair<std::string, int>, std::shared_ptr<const LeafPictures>> made;
    const std::lock_guard guard(lock);
    auto& slot = made[{std::string(leaf), cell}];
    if (slot) return slot;
    auto out = std::make_shared<LeafPictures>();
    // The shoots stand in the top row; the other rows repeat them with less light.
    const int n = cell * int(kSprigs); SprigAtlas atlas(n);
    std::vector<LeafSprig> sprigs; for (uint32_t k = 0; k < kSprigs; ++k) sprigs.push_back(makeSprig(leaf, 97 + k + 1));
    out->sprigCm = sprigs[0].sizeCm;
    {
        const auto paint = [&](int k) { paintSprig(atlas, sprigs[size_t(k)], {k * cell, 0, cell, cell}, out->sprigCm, 2); };
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
        for (int k = 0; k < int(kSprigs); ++k) paint(k); // a page without threads
#else
        std::vector<std::jthread> work;
        for (int k = 0; k < int(kSprigs); ++k) work.emplace_back(paint, k);
#endif
    }
    bleedSprigAtlas(atlas);
    const size_t row = size_t(cell) * size_t(n) * 4;
    const auto rows = [&](const std::vector<uint8_t>& picture, std::string name) {
        render::Image i; i.name = std::move(name); i.repeat = false; i.width = n; i.height = cell * int(kLight); i.rgba.resize(row * kLight);
        for (uint32_t r = 0; r < kLight; ++r) std::copy_n(picture.begin(), row, i.rgba.begin() + std::ptrdiff_t(row * r));
        return i;
    };
    auto colour = rows(atlas.colour, "TerraWeave sprigs"); colour.preserveAlphaCoverage = true;
    // Shoots differ a little, and leaves grown in the sun are lighter and yellower than those in the shade.
    static constexpr std::array<std::array<float, 3>, kSprigs> own{{{1, 1, 1}, {1.05f, 1.02f, .92f}, {.93f, .97f, .97f}, {.99f, .95f, .88f}}};
    for (size_t i = 0; i < colour.rgba.size(); ++i) {
        const size_t k = i % 4, column = (i / 4 % size_t(n)) / size_t(cell); if (k == 3) continue;
        const float sun = float(i / row) / float(kLight - 1);
        colour.rgba[i] = uint8_t(std::min(255.f, float(colour.rgba[i]) * own[column][k] * (k == 0 ? .92f + .10f * sun : k == 1 ? .95f + .06f * sun : 1.f - .06f * sun)));
    }
    auto surface = rows(atlas.surface, ""); // packed as occlusion, roughness, metal
    for (size_t i = 0; i < surface.rgba.size(); i += 4) { surface.rgba[i] = uint8_t(lightOf(uint32_t(i / row)) * 255); surface.rgba[i + 2] = 0; surface.rgba[i + 3] = 255; }
    out->images = {std::move(colour), halved(rows(atlas.normal, ""), "TerraWeave sprigs relief"), halved(surface, "TerraWeave sprigs surface")};
    return slot = std::move(out);
}
// A tile of 60 cm: colour, relief, and occlusion with roughness.
inline std::shared_ptr<const std::vector<render::Image>> barkPictures(bool smooth) {
    static std::mutex lock; static std::array<std::shared_ptr<const std::vector<render::Image>>, 2> made;
    const std::lock_guard guard(lock);
    auto& slot = made[smooth ? 1 : 0];
    if (slot) return slot;
    const int n = 512; SprigAtlas tile(n); paintBarkMicro(tile, smooth ? .1f : .8f, 11);
    auto out = std::make_shared<std::vector<render::Image>>(3);
    const std::array<const char*, 3> names{"TerraWeave bark", "TerraWeave bark relief", "TerraWeave bark surface"};
    for (size_t k = 0; k < 3; ++k) { auto& i = (*out)[k]; i.name = names[k]; i.width = i.height = n; i.rgba.assign(size_t(n) * size_t(n) * 4, 255); }
    (*out)[1].rgba = tile.normal;
    const std::array<float, 3> wood = smooth ? std::array<float, 3>{.30f, .27f, .21f} : std::array<float, 3>{.135f, .106f, .078f}, moss{.060f, .085f, .022f}, lichen{.19f, .21f, .16f};
    for (size_t i = 0; i < tile.colour.size(); i += 4) {
        const float shade = float(tile.colour[i]) / 255.f / .54f, m = .7f * float(tile.colour[i + 1]) / 255.f, l = .8f * float(tile.colour[i + 2]) / 255.f;
        for (size_t k = 0; k < 3; ++k) {
            const float c = ((wood[k] * (1 - m) + moss[k] * m) * (1 - l) + lichen[k] * l) * shade * shade; // shade is a display value
            (*out)[0].rgba[i + k] = uint8_t(std::clamp(std::pow(c, 1 / 2.2f), 0.f, 1.f) * 255.f + .5f);
        }
        (*out)[2].rgba[i] = uint8_t(std::clamp(.35f + .65f * shade, 0.f, 1.f) * 255); (*out)[2].rgba[i + 1] = 235; (*out)[2].rgba[i + 2] = 0;
    }
    return slot = std::move(out);
}
inline void appendMesh(render::Model& model, const ArborMesh& mesh, TreeLOD level, std::vector<int32_t>* vertexOwners) {
    render::MeshDef def; def.name = "Grown tree LOD" + std::to_string(int(level));
    for (uint8_t material = 0; material < 2; ++material) {
        std::vector<uint32_t> remap(mesh.vertices.size(), UINT32_MAX);
        render::Primitive p; p.material = material; p.firstVertex = uint32_t(model.vertices.size()); p.firstIndex = uint32_t(model.indices.size());
        for (uint32_t index : mesh.indices) {
            const auto& v = mesh.vertices[index];
            if (v.material != material) continue;
            if (remap[index] == UINT32_MAX) {
                remap[index] = uint32_t(model.vertices.size());
                render::ModelVertex out; out.pos = {v.x * .01f, v.y * .01f, v.z * .01f}; out.nrm = {v.nx, v.ny, v.nz}; out.uv = {v.u, v.v};
                out.color = (material ? (v.color & 0xff000000u) : 0xff000000u) | 0x00ffffffu; // height weight of the crown wind
                model.vertices.push_back(out);
                if (vertexOwners) vertexOwners->push_back(v.owner);
            }
            model.indices.push_back(remap[index]);
        }
        p.vertexCount = uint32_t(model.vertices.size()) - p.firstVertex; p.indexCount = uint32_t(model.indices.size()) - p.firstIndex;
        if (p.indexCount) def.primitives.push_back(p);
    }
    model.meshes.push_back(std::move(def));
}
// Adds the pictures of the bark and returns its material.
inline render::Material barkMaterial(render::Model& model, const ArborSpecies& species) {
    const auto tile = barkPictures(species.bark == "birch_bark"); const int first = int(model.images.size());
    model.images.insert(model.images.end(), tile->begin(), tile->end());
    render::Material m; m.name = "TerraWeave Branch Bark"; m.roughness = 1; m.vertexColors = false;
    m.baseColor = {species.barkTint[0], species.barkTint[1], species.barkTint[2], 1};
    m.baseTex = first; m.normalTex = first + 1; m.mrTex = m.occlusionTex = first + 2; m.uvScale = {2, 2}; // the wood repeats every 120 cm
    return m;
}
inline void finish(render::Model& model, const GrownTreeModelSettings& settings) {
    model.meshes[0].lods = {{1, settings.reducedPixels}, {2, settings.minimalPixels}};
    render::Node node; node.name = "Grown tree"; node.mesh = 0; model.nodes.push_back(std::move(node));
    render::generateTangents(model.vertices, model.indices, 0, uint32_t(model.indices.size()));
    model.finalize();
}
} // namespace grown_model_detail

inline std::unique_ptr<render::Model> makeGrownTreeModel(const TreeProfile& profile, uint64_t seed,
        const GrownTreeModelSettings& settings = {}, std::vector<int32_t>* vertexOwners = nullptr) {
    using namespace grown_model_detail;
    if (settings.sprigPixels < 64 || settings.sprigPixels > 1024 || settings.sprigPixels % 8 || !(settings.reducedPixels > settings.minimalPixels) || !(settings.minimalPixels > 0))
        throw std::invalid_argument("TerraWeave grown tree model settings");
    if (vertexOwners) vertexOwners->clear();
    const ArborSpecies& species = grownSpecies(profile);
    const auto growth = growArbor(grownForm(profile, seed), seed);
    std::vector<int32_t> owner;
    (void)growthSkeleton(growth, profile.speciesId, &owner);
    auto sprigs = growthSprigs(growth, owner, kSprigs);

    auto model = std::make_unique<render::Model>();
    model->path = "terraweave/grown-tree/" + std::string(species.name) + "/" + std::to_string(profile.speciesId) + "/" + std::to_string(seed);
    model->batching.independentShadowLod = true;
    model->batching.autoLod = false;

    const auto pictures = leafPictures(species.leaf, settings.sprigPixels);
    model->images = pictures->images;

    const auto bark = barkMaterial(*model, species);

    render::Material foliage; foliage.name = "TerraWeave Branch Foliage"; foliage.roughness = 1; foliage.doubleSided = true; foliage.vertexColors = false;
    foliage.alpha = render::AlphaMode::Mask; foliage.alphaCutoff = .4f; foliage.baseTex = 0; foliage.normalTex = 1; foliage.mrTex = 2; foliage.occlusionTex = 2;
    foliage.subsurface = render::subsurfacePreset("foliage");
    model->materials = {bark, foliage};

    for (const TreeLOD level : {TreeLOD::High, TreeLOD::Medium, TreeLOD::Low}) {
        auto tier = grownTier(level, pictures->sprigCm * float(species.sprigPermille) * .001f, sprigs.size());
        tier.cells = kSprigs;
        // Pick the row by light after thinning, when a card has the light of its group.
        ArborMesh mesh = buildGrownMesh(growth, owner, sprigs, tier);
        for (size_t i = 0; i < mesh.vertices.size(); ++i) {
            auto& v = mesh.vertices[i];
            if (v.material != 1) continue;
            const size_t first = i; float open = 0; const size_t card = size_t(tier.bends + 1) * 2;
            for (size_t k = 0; k < card; ++k) open += float(mesh.vertices[first + k].color & 255) / 255.f;
            open /= float(card);
            uint32_t row = 0; for (uint32_t r = 1; r < kLight; ++r) if (std::abs(lightOf(r) - open) < std::abs(lightOf(row) - open)) row = r;
            for (size_t k = 0; k < card; ++k) mesh.vertices[first + k].v = (mesh.vertices[first + k].v * float(kSprigs) + float(row)) / float(kLight);
            i = first + card - 1;
        }
        appendMesh(*model, mesh, level, vertexOwners);
    }
    finish(*model, settings);
    return model;
}

// The same tree without leaves: only wood, with the fine branches that the foliage hides in summer.
inline std::unique_ptr<render::Model> makeBareGrownTreeModel(const TreeProfile& profile, uint64_t seed,
        const GrownTreeModelSettings& settings = {}, std::vector<int32_t>* vertexOwners = nullptr) {
    using namespace grown_model_detail;
    if (vertexOwners) vertexOwners->clear();
    const ArborSpecies& species = grownSpecies(profile);
    const auto growth = growArbor(grownForm(profile, seed), seed);
    std::vector<int32_t> owner; (void)growthSkeleton(growth, profile.speciesId, &owner);
    auto model = std::make_unique<render::Model>();
    model->path = "terraweave/bare-tree/" + std::string(species.name) + "/" + std::to_string(profile.speciesId) + "/" + std::to_string(seed);
    model->batching.independentShadowLod = true; model->batching.autoLod = false;
    model->materials = {barkMaterial(*model, species)};
    for (const TreeLOD level : {TreeLOD::High, TreeLOD::Medium, TreeLOD::Low}) {
        ArborMesh mesh; appendGrownWood(mesh, growth, owner, bareTier(level, float(growth.form.trunkRadiusCm)));
        appendMesh(*model, mesh, level, vertexOwners);
    }
    finish(*model, settings);
    return model;
}

} // namespace aiverse::terraweave
