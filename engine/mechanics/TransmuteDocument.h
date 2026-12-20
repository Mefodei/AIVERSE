#pragma once
#include "engine/data/Json.h"
#include <charconv>
#include <cmath>

namespace aiverse::lib::mechanics::transmute {

// Map authoring only. The live values belong to the simulation components.
inline constexpr const char* kBodyKey = "TransmuteBody";
struct BodyConfig {
    double massKg = 1, minMassKg = .001, maxMassKg = 10000;
    double restitution = 0, minRestitution = 0, maxRestitution = 1;
    uint32_t credits = 0, cost = 0, maxDurationTicks = 0;
    bool massEnabled = true, restitutionEnabled = true;
    bool send = false, receive = false, allowCopy = false;
    bool operator==(const BodyConfig&) const = default;
};

struct BodyNumber {
    const char* key;
    const char* label;
    double BodyConfig::*field;
    double low, high;
};
struct BodyInteger {
    const char* key;
    const char* label;
    uint32_t BodyConfig::*field;
};
inline constexpr BodyInteger bodyIntegers[] = {
    {"credits", "Starting credits", &BodyConfig::credits},
    {"cost", "Credits per action", &BodyConfig::cost},
    {"maxDurationTicks", "Maximum ticks (0 = unlimited)", &BodyConfig::maxDurationTicks}
};
struct BodyFlag {
    const char* key;
    const char* label;
    bool BodyConfig::*field;
};
inline constexpr BodyNumber bodyNumbers[] = {
    {"massKg", "Mass (kg)", &BodyConfig::massKg, .001, 10000},
    {"minMassKg", "Minimum mass (kg)", &BodyConfig::minMassKg, .001, 10000},
    {"maxMassKg", "Maximum mass (kg)", &BodyConfig::maxMassKg, .001, 10000},
    {"restitution", "Restitution", &BodyConfig::restitution, 0, 1},
    {"minRestitution", "Minimum restitution", &BodyConfig::minRestitution, 0, 1},
    {"maxRestitution", "Maximum restitution", &BodyConfig::maxRestitution, 0, 1}
};
inline constexpr BodyFlag bodyFlags[] = {
    {"massEnabled", "Enable mass", &BodyConfig::massEnabled},
    {"restitutionEnabled", "Enable restitution", &BodyConfig::restitutionEnabled},
    {"send", "Allow sending", &BodyConfig::send},
    {"receive", "Allow receiving", &BodyConfig::receive},
    {"allowCopy", "Allow copying restitution", &BodyConfig::allowCopy}
};

inline bool validBodyConfig(const BodyConfig& c) {
    return .001 <= c.minMassKg && c.minMassKg <= c.massKg && c.massKg <= c.maxMassKg &&
           c.maxMassKg <= 10000 && 0 <= c.minRestitution && c.minRestitution <= c.restitution &&
           c.restitution <= c.maxRestitution && c.maxRestitution <= 1;
}

// GPU-TWIN: exempt — bounded editor and file I/O for one document.
// SIMD: exempt — typed schema dispatch, no simulation loop.
inline bool patchBodyConfig(const Json& patch, BodyConfig& config) {
    if (!patch.isObject()) return false;
    BodyConfig next = config;
    size_t read = 0;
    for (const auto& field : bodyNumbers) {
        if (!patch.has(field.key)) continue;
        const auto& value = patch[field.key];
        if (!value.isNumber()) return false;
        bool ok = false;
        const auto& text = value.numberLiteral();
        const auto decimal = text.find('.');
        if (text.empty() || text.back() == '.' ||
            (decimal != std::string::npos && text.size() - decimal > 18)) return false;
        next.*field.field = FloatReal::parse(text, &ok).toDouble();
        if (!ok) return false;
        ++read;
    }
    for (const auto& field : bodyIntegers) {
        if (!patch.has(field.key)) continue;
        const auto& value = patch[field.key];
        if (!value.isNumber()) return false;
        const auto& text = value.numberLiteral();
        const auto end = text.data() + text.size();
        const auto result = std::from_chars(text.data(), end, next.*field.field);
        if (result.ec != std::errc{} || result.ptr != end) return false;
        ++read;
    }
    for (const auto& flag : bodyFlags) {
        if (!patch.has(flag.key)) continue;
        const auto& value = patch[flag.key];
        if (value.type() != Json::Type::Bool) return false;
        next.*flag.field = value.boolean();
        ++read;
    }
    if (read != patch.size() || !validBodyConfig(next)) return false;
    config = next;
    return true;
}
inline bool readBodyConfig(const Json& value, BodyConfig& out) {
    BodyConfig defaults;
    if (!patchBodyConfig(value, defaults)) return false;
    out = defaults;
    return true;
}
inline Json writeBodyConfig(const BodyConfig& config) {
    if (!validBodyConfig(config)) throw JsonError("Invalid TRANSMUTE property range");
    Json result = Json::object();
    for (const auto& f : bodyNumbers) result.set(f.key, Json::number(config.*f.field, 17));
    for (const auto& f : bodyIntegers) result.set(f.key, Json::number(int64_t(config.*f.field)));
    for (const auto& f : bodyFlags) result.set(f.key, Json::fromBool(config.*f.field));
    return result;
}
} // namespace aiverse::lib::mechanics::transmute
