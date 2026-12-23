// Growth forms of known species for TerraWeaveArborGrowth.h. Sizes are those of a grown tree in the open.
#pragma once
#include "engine/world/TerraWeaveArborGrowth.h"
#include <array>
#include <string_view>

namespace aiverse::terraweave {

struct ArborSpecies {
    std::string_view name;      // also the leaf species (leafForm) unless `leaf` says otherwise
    std::string_view leaf;
    std::string_view bark;      // vegetation-pbr stem
    ArborGrowthForm form;
    uint32_t sprigPermille = 1000; // size of a sprig against leafForm's natural one
    std::array<float, 3> barkTint{1, 1, 1};
};

inline const std::array<ArborSpecies, 8>& arborSpecies() {
    static const auto all = [] {
        std::array<ArborSpecies, 8> out;
        ArborGrowthForm f; // oak, Quercus robur
        f.heightCm = 1900; f.crownRadiusCm = 860; f.trunkRadiusCm = 44; f.crownBasePermille = 170; f.bolePermille = 200; f.lights = 6500; f.masses = 26; f.massPermille = 300; f.stepCm = 30; f.limbs = 6; f.limbRisePermille = 420; f.limbLengthPermille = 260; f.wanderPermille = 200;
        out[0] = {"oak", "oak", "oak_bark", f};
        f = {}; // Vachellia tortilis: a flat roof on spreading limbs
        f.crown = ArborCrown::Umbrella; f.heightCm = 760; f.crownRadiusCm = 540; f.trunkRadiusCm = 19; f.crownBasePermille = 690; f.bolePermille = 230;
        f.masses = 26; f.massPermille = 270; f.lights = 5200; f.limbs = 7; f.limbLengthPermille = 520; f.limbRisePermille = 1000; f.stepCm = 19;
        f.wanderPermille = 190; f.droopPermille = 0; f.leanPermille = 90; f.hollowPermille = 300; f.twigCm = 34; f.twigRisePermille = 350;
        out[1] = {"umbrella-acacia", "acacia", "oak_bark", f, 1000, {.80f, .74f, .66f}};
        f = {}; // Vachellia xanthophloea: open crown on a pale bole
        f.heightCm = 1500; f.crownRadiusCm = 590; f.trunkRadiusCm = 26; f.crownBasePermille = 330; f.bolePermille = 260; f.masses = 13; f.massPermille = 330;
        f.lights = 4600; f.limbs = 4; f.limbRisePermille = 1300; f.limbLengthPermille = 260; f.stepCm = 30; f.wanderPermille = 170; f.droopPermille = 20;
        out[2] = {"fever-tree", "acacia", "birch_bark", f, 1100, {.62f, .60f, .30f}};
        f = {}; // spruce
        f.crown = ArborCrown::Whorled; f.heightCm = 2300; f.crownRadiusCm = 480; f.trunkRadiusCm = 27; f.boughsPerWhorl = 7; f.whorlCm = 48; f.taperPermille = 960; f.crownBasePermille = 70;
        f.droopPermille = 620; f.boughRisePermille = 260; f.twigs = 1; f.twigCm = 30; f.twigRisePermille = 0; f.leanPermille = 10;
        out[3] = {"spruce", "spruce", "spruce_bark", f};
        f = {}; // thorn bush
        f.crown = ArborCrown::Bush; f.heightCm = 190; f.crownRadiusCm = 140; f.trunkRadiusCm = 5; f.crownBasePermille = 60; f.masses = 9;
        f.lights = 1700; f.massPermille = 280; f.limbs = 9; f.limbLengthPermille = 330; f.stepCm = 9; f.wanderPermille = 230; f.twigCm = 22; f.hollowPermille = 250;
        out[4] = {"thorn-bush", "acacia", "oak_bark", f, 520, {.75f, .72f, .68f}};
        f.lights = 1100; f.heightCm = 210; f.crownRadiusCm = 135; f.wanderPermille = 150; f.limbs = 8; f.stepCm = 10; f.trunkRadiusCm = 4;
        out[5] = {"shrub", "shrub", "oak_bark", f, 800};
        f = {}; // Scots pine: a bare bole through a high crown of loose pads
        f.heightCm = 2100; f.crownRadiusCm = 360; f.trunkRadiusCm = 25; f.crownBasePermille = 520; f.bolePermille = 860; f.masses = 15; f.massPermille = 360;
        f.lights = 2300; f.hollowPermille = 350; f.limbs = 5; f.limbLengthPermille = 60; f.limbRisePermille = 900; f.stepCm = 30; f.wanderPermille = 190;
        f.droopPermille = 20; f.leanPermille = 30; f.twigCm = 40; f.twigRisePermille = 500;
        out[6] = {"pine", "pine", "pine_bark", f};
        f = {}; // birch: one stem to the top, thin hanging shoots
        f.heightCm = 1700; f.crownRadiusCm = 330; f.trunkRadiusCm = 15; f.crownBasePermille = 250; f.bolePermille = 800; f.masses = 20; f.massPermille = 300;
        f.lights = 3800; f.hollowPermille = 300; f.limbs = 4; f.limbLengthPermille = 90; f.limbRisePermille = 1800; f.stepCm = 26; f.wanderPermille = 120;
        f.droopPermille = 60; f.leanPermille = 40; f.twigs = 2; f.twigCm = 60; f.twigRisePermille = 0;
        out[7] = {"birch", "birch", "birch_bark", f, 900};
        return out;
    }();
    return all;
}
inline const ArborSpecies* findArborSpecies(std::string_view name) {
    for (const auto& s : arborSpecies()) if (s.name == name) return &s;
    return nullptr;
}

} // namespace aiverse::terraweave
