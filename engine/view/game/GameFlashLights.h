#pragma once
#include "engine/core/ECS.h"
#include "engine/render/Lights.h"
#include <algorithm>
#include <deque>

namespace aiverse::game {
struct FlashLight {
    render::float3 pos, color;
    float radius, intensity, born, life, halo;
};

// GPU-TWIN: exempt — bounded presentation lifetime and light submission only.
// ECS swap-removal is independent of the order in which the renderer receives flashes.
class GameFlashLights {
public:
    friend void swap(GameFlashLights& a, GameFlashLights& b) noexcept {
        static_assert(std::is_nothrow_swappable_v<World> &&
                      std::is_nothrow_swappable_v<decltype(order_)>);
        using std::swap;
        swap(a.world_, b.world_);
        swap(a.order_, b.order_);
    }

    Entity spawn(FlashLight flash) {
        if (order_.size() == 512) {
            world_.destroy(order_.front());
            order_.pop_front();
        }
        const Entity id = world_.create();
        world_.add<FlashLight>(id, flash);
        order_.push_back(id);
        return id;
    }
    void clear() {
        for (Entity id : order_) world_.destroy(id);
        order_.clear();
    }
    bool alive(Entity id) const { return world_.alive(id); }
    size_t size() const { return order_.size(); }

    template<class Emit>
    void emit(float now, Emit&& submit) {
        size_t kept = 0;
        for (Entity id : order_) {
            const auto& a = *world_.tryGetConst<FlashLight>(id);
            const float t = (now - a.born) / a.life;
            if (t >= 1.0f || t < -0.5f) { // expired or the clock was reset
                world_.destroy(id);
                continue;
            }
            const float k = 1.0f - std::max(t, 0.0f);
            render::PointLight light{a.pos, a.radius * (0.75f + 0.25f * k), a.color, a.intensity * k * k, 1.5f};
            light.halo = a.halo * (0.6f + 0.4f * k);
            light.haloAlpha = k;
            submit(light);
            order_[kept++] = id;
        }
        order_.resize(kept);
    }

private:
    World world_;
    std::deque<Entity> order_; // insertion order only, oldest first
};
} // namespace aiverse::game
