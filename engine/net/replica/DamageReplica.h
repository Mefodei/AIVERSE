#pragma once
#include "engine/game/ObjectDeformation.h"
#include "engine/world/FractureEcs.h"
#include <optional>
#include <stdexcept>
#include <string>

namespace aiverse::net::replica {

// GPU-TWIN: exempt — bounded ECS snapshot I/O. Only the authoritative host
// evaluates support loss and edits deformation controls.
struct DamageReplica {
    static constexpr size_t headerBytes = 8, pointBytes = 8 * 8;
    static constexpr size_t maxBytes = 65536, maxPoints = (maxBytes - headerBytes) / pointBytes;

    static std::string captureFracture(const World& world, Entity e) {
        const auto* member = world.alive(e) ? world.tryGetConst<fracture::Member>(e) : nullptr;
        if (!member) return {};
        auto copy = *member;
        std::string data(1, char(1));
        Archive out(&data);
        out(copy);
        return data;
    }

    static std::optional<fracture::Member> decodeFracture(const std::string& data) {
        if (data.size() != 4 || data[0] != 1) return {};
        for (size_t i = 1; i < data.size(); ++i)
            if (uint8_t(data[i]) > 1) return {};
        return fracture::Member{bool(data[1]), bool(data[2]), bool(data[3])};
    }

    static std::string captureDeformation(const World& world, Entity e, bool sprite) {
        const auto* object = world.alive(e) ? world.tryGetConst<game::ObjectDeformation>(e) : nullptr;
        if (!object || !object->shape) return {};
        const auto& shape = *object->shape;
        if (shape.points.size() > maxPoints || !shape.valid(sprite))
            throw std::invalid_argument("Invalid or oversized deformation snapshot");
        std::string data;
        data.reserve(headerBytes + pointBytes * shape.points.size());
        Archive out(&data);
        uint8_t version = 1, mode = uint8_t(kNumericMode), kind = uint8_t(sprite);
        uint8_t columns = uint8_t(shape.columns), rows = uint8_t(shape.rows), health = uint8_t(shape.byHealth);
        uint16_t count = uint16_t(shape.points.size());
        out(version, mode, kind, columns, rows, health, count);
        for (auto point : shape.points) out(point);
        return data;
    }

    static std::optional<game::DeformationShape> decodeDeformation(const std::string& data, bool sprite) {
        if (data.size() < headerBytes || data.size() > maxBytes) return {};
        Archive in(data);
        uint8_t version{}, mode{}, kind{}, columns{}, rows{}, health{};
        uint16_t count{};
        in(version, mode, kind, columns, rows, health, count);
        if (!in.ok() || version != 1 || mode != uint8_t(kNumericMode) || kind != uint8_t(sprite) ||
            health > 1 || count > maxPoints || in.remaining() != pointBytes * count) return {};
        game::DeformationShape shape;
        shape.columns = columns;
        shape.rows = rows;
        shape.byHealth = health != 0;
        shape.points.resize(count);
        for (auto& point : shape.points) in(point);
        if (!in.ok() || in.remaining() || !shape.valid(sprite)) return {};
        return shape;
    }
};
} // namespace aiverse::net::replica
