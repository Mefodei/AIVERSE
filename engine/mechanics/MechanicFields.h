#pragma once
#include "engine/core/ECS.h"
#include "engine/data/Json.h"
#include <span>
namespace aiverse::lib::mechanics::authoring {
struct Field { const char* key; const char* label; int low, high, initial; };
struct Spec { const char* id; const char* title; const char* description; std::span<const Field> fields; };
struct Binding { Entity entity; const Spec* spec; Json config; };
} // namespace aiverse::lib::mechanics::authoring
