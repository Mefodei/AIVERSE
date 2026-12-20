#pragma once
#include "engine/data/Json.h"
#include <cmath>
#include <cstdint>

namespace aiverse::physics {
// None denotes no override or no exhaustion on an event, never a body policy.
enum class MeshImpactPolicy : uint8_t { None=0, Hold=1, Stop=2, Continue=3 };
inline constexpr bool validMeshImpactPolicy(MeshImpactPolicy policy){
    return policy==MeshImpactPolicy::Hold||policy==MeshImpactPolicy::Stop||policy==MeshImpactPolicy::Continue;
}
inline MeshImpactPolicy readMeshImpactPolicy(const Json& source,const char* key){
    if(!source.has(key))return MeshImpactPolicy::Hold;
    auto name=source.getStr(key);
    if(name=="hold")return MeshImpactPolicy::Hold;
    if(name=="stop")return MeshImpactPolicy::Stop;
    if(name=="continue")return MeshImpactPolicy::Continue;
    return MeshImpactPolicy::None;
}

inline constexpr int kDefaultMeshImpactLimit=16;
inline constexpr int kMaxMeshImpactLimit=256;
inline constexpr bool validMeshImpactLimit(int value){
    return value>=1 && value<=kMaxMeshImpactLimit;
}
// Zero signals invalid input. Missing fields preserve the original CCD budget.
inline int readMeshImpactLimit(const Json& source,const char* key){
    if(!source.has(key))return kDefaultMeshImpactLimit;
    const auto& field=source[key];
    const double n=field.toDouble(0);
    return field.isNumber()&&n>=1&&n<=kMaxMeshImpactLimit&&n==std::floor(n)?int(n):0;
}
}
