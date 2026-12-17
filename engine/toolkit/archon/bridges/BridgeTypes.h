#pragma once
// ARCHON Bridges — Data contracts, enums, validation, and JSON serialization.
// Reads like C# DTOs/enums: zero mesh math here.
#include "../../BuildingStructure.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace aiverse::lib::systems {

enum class BridgeScheme : uint8_t {
    Beam = 0,            // разрезной балочный
    ContinuousBeam = 1,  // неразрезная балка (с вутами над опорами)
    Cantilever = 2,      // балочно-консольный (система Гербера)
    Frame = 3,           // рамный (жёсткие наклонные ноги)
    FrameSuspended = 4,  // рамно-подвесной
    ArchUnder = 5,       // арочный с ездой поверху (в т.ч. каменный виадук)
    ArchThrough = 6,     // арочный с ездой понизу / посередине
    TrussDeck = 7,       // с несущей фермой снизу (езда поверху)
    TrussThrough = 8,    // с несущей фермой сверху (езда понизу)
    CableStayed = 9,     // вантовый (пилоны + веер вант)
    Suspension = 10,     // подвесной с неразрезной балкой жёсткости
    Combined = 11,       // комбинированный (арка + ферма + подвески/ванты)
    MovableBascule = 12, // разводной раскрывающийся (двукрылый)
    MovableLift = 13,    // разводной вертикально-подъёмный
    MovableSwing = 14,   // разводной поворотный на центральной опоре
    Pontoon = 15         // понтонный (на плавучих опорах NEREID)
};

enum class BridgeMaterialSystem : uint8_t {
    Steel = 0,         // металлокаркас (двутавры, фермы, связи, фасонки)
    RcPrestressed = 1, // преднапряжённый монолитный ж/б (коробчатая балка L/18..L/22)
    RcPrecast = 2,     // сборный ж/б (тавровые балки на ригелях-насадках и опорных частях)
    StoneMasonry = 3,  // классическая каменная кладка (клинчатые арки, ледорезы)
    Timber = 4         // деревянный (брус, настил, свайные опоры)
};

inline const char* bridgeSchemeName(BridgeScheme scheme) {
    constexpr const char* kNames[] = {
        "beam", "continuous-beam", "cantilever", "frame", "frame-suspended",
        "arch-under", "arch-through", "truss-deck", "truss-through",
        "cable-stayed", "suspension", "combined",
        "movable-bascule", "movable-lift", "movable-swing", "pontoon"
    };
    return uint8_t(scheme) < 16 ? kNames[uint8_t(scheme)] : "beam";
}

inline BridgeScheme parseBridgeScheme(const std::string& name) {
    for (uint8_t i = 0; i < 16; ++i)
        if (name == bridgeSchemeName(BridgeScheme(i))) return BridgeScheme(i);
    throw std::invalid_argument("Unknown bridge scheme: '" + name + "'");
}

inline const char* bridgeMaterialName(BridgeMaterialSystem material) {
    constexpr const char* kNames[] = {"steel", "rc-prestressed", "rc-precast", "stone", "timber"};
    return uint8_t(material) < 5 ? kNames[uint8_t(material)] : "steel";
}

inline BridgeMaterialSystem parseBridgeMaterial(const std::string& name) {
    if (name == "steel") return BridgeMaterialSystem::Steel;
    if (name == "rc-prestressed" || name == "prestressed") return BridgeMaterialSystem::RcPrestressed;
    if (name == "rc-precast" || name == "precast") return BridgeMaterialSystem::RcPrecast;
    if (name == "stone" || name == "stone-masonry" || name == "masonry") return BridgeMaterialSystem::StoneMasonry;
    if (name == "timber" || name == "wood") return BridgeMaterialSystem::Timber;
    throw std::invalid_argument("Unknown bridge material system: '" + name + "'");
}

struct BridgeSpec {
    BridgeScheme scheme = BridgeScheme::TrussThrough;
    BridgeMaterialSystem material = BridgeMaterialSystem::Steel;
    float length = 60.f;        // total bridge length along +X (12..320 m)
    float width = 10.f;         // total bridge width along +Z including sidewalks (4..36 m)
    float deckHeight = 8.5f;    // top of carriageway surface above riverbed y=0 (2.5..40 m)
    float waterLevel = 2.2f;    // NEREID water surface elevation above riverbed (0 = dry gorge)
    float footingDepth = 1.8f;  // sub-bed pile/pier plunge depth below y=0 (0..10 m)
    uint32_t spans = 0;         // 0 = auto ARCHON span count from scheme & length (1..12)
    float openFraction = 0.f;   // movable bridges only: 0 = closed for road traffic, 1 = fully open for ships
    float liftClearance = 12.f; // vertical lift height for MovableLift (4..30 m)
    bool sidewalks = true;
    bool streetLamps = true;
    uint64_t seed = 42;
    BuildingDetailMode detail = BuildingDetailMode::Standard;
    uint32_t targetTriangles = 0; // 0 = default; >0 scales STRATA physical detail toward requested budget
};

struct BridgePierInfo {
    float x = 0.f, z = 0.f, bottomY = 0.f, topY = 0.f, width = 1.f, length = 1.f;
    bool inWater = false; // host registers NEREID WaterFlowObstructionComponent
    bool hasCutwater = false;
};

struct BridgePontoonInfo {
    float x = 0.f, y = 0.f, z = 0.f, length = 6.f, width = 2.6f, draft = 0.85f;
    float buoyancyAccel = 20.f, immersionHeight = 1.4f; // host registers NEREID WaterBuoyancyComponent
};

struct GeneratedBridge {
    StyledStructure structure;
    std::vector<BridgePierInfo> piers;
    std::vector<BridgePontoonInfo> pontoons;
    bool trafficPassable = true;
    float deckTopY = 0.f;
    float clearNavigationHeight = 0.f;
    float mainSpan = 0.f, girderDepth = 0.f;
    std::string error;
    explicit operator bool() const noexcept { return error.empty() && !structure.mesh.vertices.empty(); }
};

inline BridgeSpec readBridgeSpec(const Json& json, const std::string& path = "bridge") {
    if (!json.isObject()) throw JsonError(path + ": expected object");
    BridgeSpec spec;
    auto readFloat = [&](const char* key, float& out) {
        if (!json.has(key)) return;
        if (!json[key].isNumber() || !std::isfinite(json[key].toDouble()))
            throw JsonError(path + "." + key + ": expected finite number");
        out = float(json[key].toDouble());
    };
    if (json.has("scheme")) spec.scheme = parseBridgeScheme(json.getStr("scheme"));
    if (json.has("material")) spec.material = parseBridgeMaterial(json.getStr("material"));
    readFloat("length", spec.length);
    readFloat("width", spec.width);
    readFloat("deckHeight", spec.deckHeight);
    readFloat("waterLevel", spec.waterLevel);
    readFloat("footingDepth", spec.footingDepth);
    readFloat("openFraction", spec.openFraction);
    readFloat("liftClearance", spec.liftClearance);
    if (json.has("spans"))
        spec.spans = uint32_t(std::clamp(int(std::llround(json["spans"].toDouble(0))), 0, 12));
    if (json.has("seed"))
        spec.seed = uint64_t(std::max<double>(0., json["seed"].toDouble(42)));
    if (json.has("sidewalks")) spec.sidewalks = json.getBool("sidewalks", true);
    if (json.has("streetLamps")) spec.streetLamps = json.getBool("streetLamps", true);
    if (json.has("targetTriangles")) {
        spec.targetTriangles = uint32_t(std::clamp(
            int64_t(std::llround(json["targetTriangles"].toDouble(0))), int64_t(0), int64_t(2000000)));
    }
    if (json.has("detail")) {
        const auto d = json.getStr("detail");
        if (d == "strata") spec.detail = BuildingDetailMode::Strata;
        else if (d == "lod1") spec.detail = BuildingDetailMode::Lod1;
        else if (d == "lod2") spec.detail = BuildingDetailMode::Lod2;
        else if (d == "lod3") spec.detail = BuildingDetailMode::Lod3;
        else spec.detail = BuildingDetailMode::Standard;
    }
    return spec;
}

namespace bridgeDetail {

inline Real toFixedMm(float v) {
    return Real::fromRatio(int64_t(std::llround(double(v) * 1000.)), 1000);
}

inline const char* validateBridgeSpec(const BridgeSpec& spec, uint32_t yaw) {
    if (yaw > 3) return "Invalid bridge yaw (expected 0..3)";
    if (spec.spans > 12) return "Bridge span count outside supported bounds (expected 0..12)";
    if (!std::isfinite(spec.length) || !std::isfinite(spec.width) || !std::isfinite(spec.deckHeight) ||
        spec.length < 12.f || spec.length > 320.f || spec.width < 4.f || spec.width > 36.f ||
        spec.deckHeight < 2.0f || spec.deckHeight > 45.f ||
        !std::isfinite(spec.waterLevel) || spec.waterLevel < 0.f || spec.waterLevel > 30.f ||
        !std::isfinite(spec.footingDepth) || spec.footingDepth < 0.f || spec.footingDepth > 10.f ||
        !std::isfinite(spec.openFraction) || spec.openFraction < 0.f || spec.openFraction > 1.f ||
        !std::isfinite(spec.liftClearance) || spec.liftClearance < 4.f || spec.liftClearance > 30.f)
        return "Bridge dimensions or parameters outside supported bounds";
    return nullptr;
}

} // namespace bridgeDetail
} // namespace aiverse::lib::systems
