// Headless executable scenario demonstrating AIVERSE::lib_anatomy_damage across
// three unrelated profiles: Soldier-of-Fortune single-layer, Dead Island 2 FLESH
// multi-layer, and a repairable combat mech (no genre split).

#include <aiverselib/mechanics/anatomy/Anatomy.h>
#include <iostream>
#include <string>
#include <vector>

using namespace aiverse;
using namespace aiverse::lib::mechanics;

namespace {

std::string resolvePresetPath(int argc, char** argv, const char* fileName) {
    const std::string base = (argc > 1 && argv[1] && argv[1][0] != '\0')
        ? std::string(argv[1])
        : std::string("examples/libraries/mechanics/anatomy");
    return base + "/" + fileName;
}

bool runHumanoidFleshScenario(const std::string& path) {
    const auto profile = AnatomyJsonReader::parseFile(path);
    auto stateOpt = makeAnatomyBodyState(profile, 42);
    if (!stateOpt) return false;
    auto state = *stateOpt;

    const CombatPose pose{{Fixed{}, Fixed{}, Fixed{}}, Fixed{}};
    // Tick 1: blunt hammer blow breaks left thigh bone through skin/flesh.
    const AnatomyHitInput bluntHit{
        11, AnatomyDamageType::Blunt, 700,
        {policyMilli(105), policyMilli(720), Fixed{}},
        {Fixed{}, Fixed{}, 1_fx}, {Fixed{}, 1_fx, Fixed{}}, 900, 450
    };
    const auto r1 = stepAnatomy(profile, state, 1, std::span<const AnatomyHitInput>(&bluntHit, 1));
    if (!r1 || r1->fractures.empty()) return false;

    // Tick 2: perpendicular katana slash severs left upperarm + forearm cascade.
    const AnatomyHitInput slashHit{
        5, AnatomyDamageType::Slash, 850,
        {policyMilli(250), policyMilli(1280), Fixed{}},
        {1_fx, Fixed{}, Fixed{}}, {Fixed{}, 1_fx, Fixed{}}, 1200, 500
    };
    const auto r2 = stepAnatomy(profile, state, 2, std::span<const AnatomyHitInput>(&slashHit, 1));
    if (!r2 || r2->severedFragments.empty() || r2->capabilities.disarmedSlots.empty()) return false;

    // Tick 3: close-range radial shotgun blast obliterates head (gib + fatal).
    const auto blastHits = AnatomyHitResolver::resolveBlastHits(
        profile, state, pose, {Fixed{}, policyMilli(1650), policyMilli(180)},
        policyMilli(250), AnatomyDamageType::Ballistic, 1800, 1800);
    if (!blastHits || blastHits->empty()) return false;
    const auto r3 = stepAnatomy(profile, state, 3, *blastHits);
    if (!r3 || !r3->fatal) return false;

    const auto bytes = saveAnatomy(profile, state);
    AnatomyBodyState restored;
    if (!loadAnatomy(profile, bytes, restored) ||
        anatomyHash(profile, restored) != anatomyHash(profile, state)) {
        return false;
    }

    std::cout << "[FLESH] fractures=" << r1->fractures.size()
              << " severed_children=" << r2->severedFragments.front().includedZones.size()
              << " fatal=" << r3->fatal
              << " hash=" << anatomyHash(profile, state) << "\n";
    return true;
}

bool runHumanoidSofScenario(const std::string& path) {
    const auto profile = AnatomyJsonReader::parseFile(path);
    auto stateOpt = makeAnatomyBodyState(profile, 77);
    if (!stateOpt) return false;
    auto state = *stateOpt;

    const CombatPose pose{{Fixed{}, Fixed{}, Fixed{}}, Fixed{}};
    // High-power penetrating slug aimed through left leg.
    const auto rayHits = AnatomyHitResolver::resolveRayHits(
        profile, state, pose,
        {policyMilli(105), policyMilli(700), Fixed::fromInt(-2)},
        {policyMilli(105), policyMilli(700), Fixed::fromInt(2)},
        AnatomyDamageType::Ballistic, 900, 2, 300, 1500);
    if (!rayHits || rayHits->empty()) return false;
    const auto r1 = stepAnatomy(profile, state, 1, *rayHits);
    if (!r1 || !r1->capabilities.crawling || r1->severedFragments.empty()) return false;

    std::cout << "[SoF] crawling=" << r1->capabilities.crawling
              << " hidden_zones=" << r1->hiddenZoneIds.size()
              << " hash=" << anatomyHash(profile, state) << "\n";
    return true;
}

bool runCombatMechScenario(const std::string& path) {
    const auto profile = AnatomyJsonReader::parseFile(path);
    auto stateOpt = makeAnatomyBodyState(profile, 99);
    if (!stateOpt) return false;
    auto state = *stateOpt;

    // Tick 1: explosive hit blows off left cannon arm.
    const AnatomyHitInput cannonHit{
        3, AnatomyDamageType::Explosive, 1600,
        {policyMilli(1100), policyMilli(1900), Fixed{}},
        {-1_fx, Fixed{}, Fixed{}}, {Fixed{}, 1_fx, Fixed{}}, 1200, 400
    };
    const auto r1 = stepAnatomy(profile, state, 1, std::span<const AnatomyHitInput>(&cannonHit, 1));
    if (!r1 || r1->severedFragments.empty() || r1->capabilities.disarmedSlots.empty()) return false;

    // Tick 2: hangar reattaches modular cannon arm (regrowable == true).
    const AnatomyRepairCommand reattach{AnatomyRepairKind::ReattachZone, 3, -1, 0};
    const auto r2 = stepAnatomy(profile, state, 2, {}, std::span<const AnatomyRepairCommand>(&reattach, 1));
    if (!r2 || r2->repairedZones.size() != 1 || r2->capabilities.slotsMilli.at(10) != 1000) {
        return false;
    }

    std::cout << "[Mech] reattached_slot10=" << r2->capabilities.slotsMilli.at(10)
              << " hash=" << anatomyHash(profile, state) << "\n";
    return true;
}

} // namespace

int main(int argc, char** argv) {
    const bool ok1 = runHumanoidSofScenario(resolvePresetPath(argc, argv, "humanoid_sof.json"));
    const bool ok2 = runHumanoidFleshScenario(resolvePresetPath(argc, argv, "humanoid_flesh.json"));
    const bool ok3 = runCombatMechScenario(resolvePresetPath(argc, argv, "combat_mech.json"));
    if (!ok1 || !ok2 || !ok3) {
        std::cerr << "AnatomyExample failed\n";
        return 1;
    }
    return 0;
}
