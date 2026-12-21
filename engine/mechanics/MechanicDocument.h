#pragma once
#include "TimeFields.h"
#include "PhysicsFields.h"
#include "RulesFields.h"
#include <charconv>
#include <string_view>

namespace aiverse::lib::mechanics::authoring {
inline constexpr std::span<const Spec> groups[]{timeSpecs,physicsSpecs,rulesSpecs};

inline const Spec* findSpec(std::string_view id) {
    for (auto group : groups)
        for (const auto& spec : group)
            if (id == spec.id) return &spec;
    return nullptr;
}

inline Json defaults(const Spec& spec) {
    Json config=Json::object();
    for (const auto& field : spec.fields)
        config.set(field.key,Json::number(int64_t(field.initial)));
    return config;
}

// GPU-TWIN: exempt — bounded document validation during authoring and map setup.
// SIMD: exempt — individual integer fields with distinct domains, no bulk kernel.
// Emit fields in schema order. In particular never truncate a fractional slot,
// range or revision. Reject repeated members even for constructed Json values.
inline bool mergeConfig(const Spec& spec,const Json& patch,Json& config) {
    if (!patch.isObject() || patch.size()>spec.fields.size()) return false;
    auto next=config;
    size_t read=0;
    for (const auto& field : spec.fields) {
        if (!patch.has(field.key)) continue;
        const auto& value=patch[field.key];
        if (!value.isNumber()) return false;
        const auto& text=value.numberLiteral();
        const auto* end=text.data()+text.size();
        int n=0;
        const auto parsed=std::from_chars(text.data(),end,n);
        if (parsed.ec!=std::errc{} || parsed.ptr!=end || n<field.low || n>field.high) return false;
        next.set(field.key,Json::number(int64_t(n)));
        ++read;
    }
    if (patch.size()!=read) return false;
    config=std::move(next);
    return true;
}

inline Json readConfig(const Spec& spec,const Json& value) {
    auto result=defaults(spec);
    if (!mergeConfig(spec,value,result))
        throw std::invalid_argument(std::string("Invalid fields for ")+spec.title);
    return result;
}

inline Json editedConfig(const Spec& spec,const Json& original,const Json& patch) {
    auto config=readConfig(spec,original);
    if (!patch.size() || !mergeConfig(spec,patch,config))
        throw std::invalid_argument(std::string("Check ")+spec.title+" field names and integer ranges");
    return config;
}
} // namespace aiverse::lib::mechanics::authoring
