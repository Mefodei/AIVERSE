#pragma once
#include "Triggers.h"
#include "../core/Archive.h"
#include <algorithm>

namespace aiverse::game {

// AVS5 stores four columns in definition order, including two byte rows per
// handler. Expand packed flags only at the archive boundary, one byte at a time.
inline void io(Archive& a, TriggerState& x) {
    constexpr size_t rowBytes = 1 + 3 * sizeof(uint32_t) + 2 * TriggerRuntime::slots;
    auto& pool = x.handlers;
    const auto count = a.count(pool.size(), rowBytes);
    if (!a.ok()) return;
    if (!a.writing()) pool.clear();
    for (uint32_t i = 0; i < count && a.ok(); ++i) {
        if (!a.writing()) pool.appendSequential(Entity{i, 1}, TriggerRuntime{});
        auto& enabled = pool.dataAt(i).enabled;
        a(enabled);
        if (enabled > 1) { a.fail(); return; }
    }
    auto flags = [&](auto member) {
        if (a.count(count) != count) { a.fail(); return; }
        for (uint32_t i = 0; i < count && a.ok(); ++i) {
            auto& bits = pool.dataAt(i).*member;
            if (a.count(bits.size()) != bits.size()) { a.fail(); return; }
            for (size_t slot = 0; slot < bits.size(); ++slot) {
                uint8_t value = bits[slot];
                a(value);
                if (value > 1 || !a.ok()) { a.fail(); return; }
                if (!a.writing()) bits[slot] = value != 0;
            }
        }
    };
    flags(&TriggerRuntime::fired);
    if (a.count(count) != count) { a.fail(); return; }
    for (uint32_t i = 0; i < count && a.ok(); ++i) {
        auto& inside = pool.dataAt(i).inside;
        a(inside);
        if (!a.writing() && !std::is_sorted(inside.begin(), inside.end())) { a.fail(); return; }
    }
    flags(&TriggerRuntime::edge);
    if (a.ok()) a(x.vars, x.messages, x.started);
}

// This is the historical game.triggers checksum prefix, not the disk hash.
inline void hashTriggerEnabled(Hasher& h, const TriggerState& x) {
    for (size_t i = 0; i < x.handlers.size(); ++i) h.u32(x.handlers.dataAt(i).enabled);
}

} // namespace aiverse::game
