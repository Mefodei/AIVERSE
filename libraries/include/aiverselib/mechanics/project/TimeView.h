#pragma once
#include "TimeActions.h"

namespace aiverse::lib::mechanics::authoring {

inline constexpr size_t timeViewBodyLimit = 128;

namespace time_view {
inline bool admitted(const World& world, uint8_t viewer) {
    const auto* roster = world.resourceConst<PlayerRoster>();
    if (!viewer || !roster || viewer > roster->bySlot.size()) return false;
    const auto* info = world.tryGetConst<PlayerInfo>(roster->bySlot[viewer-1]);
    return info && info->slot == viewer && info->alive && info->controller != SeatController::Empty;
}
inline const Transform* visible(const World& world, Entity e, uint8_t viewer) {
    const auto* owner = world.tryGetConst<Owner>(e);
    if (!owner || owner->player != viewer) return nullptr;
    const auto* unit = world.tryGetConst<game::Unit>(e);
    if (!unit || !(unit->hp > Real{}) ||
        (unit->flags & (game::kUnitHidden | game::kUnitOffMap | game::kUnitInTransit))) return nullptr;
    const auto* tr = world.tryGetConst<Transform>(e);
    return tr && policyBounded(tr->pos) ? tr : nullptr;
}

// Cube prototypes stand on their bottom faces. Face +Z for authored axes
// aligned with the flat map. Colors and meshes belong to project rules.
inline game::NativeModule::Body box(int type, Vec3 bottom, Vec3 size) {
    game::NativeModule::Body b;
    b.type = uint16_t(type);
    b.pos = bottom;
    b.facing.z = 1_fx;
    b.posed = b.hasY = true;
    b.scale[0] = float(size.x.toDouble());
    b.scale[1] = float(size.y.toDouble());
    b.scale[2] = float(size.z.toDouble());
    return b;
}

inline void frame(std::vector<game::NativeModule::Body>& out, int type,
                  const Portal& gate, Vec3 anchor, bool closed) {
    const auto base = anchor + gate.center;
    const bool acrossZ = fxAbs(gate.normal.x) > fxAbs(gate.normal.z);
    const auto thickness = fxMin(Real::fromRatio(3,20),fxMin(gate.halfWidth,gate.halfHeight)/2_fx);
    const auto height = gate.halfHeight * 2;
    const auto side = gate.halfWidth + thickness/2_fx;
    const Vec3 offset = acrossZ ? Vec3{{},{},side} : Vec3{side,{},{}};
    const Vec3 post{thickness,height,thickness};
    const auto span = (gate.halfWidth+thickness)*2;
    const Vec3 rail = acrossZ ? Vec3{thickness,thickness,span} : Vec3{span,thickness,thickness};
    out.push_back(box(type,base-offset,post));
    out.push_back(box(type,base+offset,post));
    out.push_back(box(type,base+Vec3{{},height,{}},rail));
    if (closed) out.push_back(box(type,base+Vec3{{},gate.halfHeight-thickness/2_fx,{}},rail));
}
} // namespace time_view

// GPU-TWIN: exempt — bounded extraction of viewer-authorized native draw records.
// SIMD: exempt — sparse component joins and optional prototype IDs.
inline void appendTimeView(const game::GameCore& host, const World& world, uint8_t viewer,
                           std::vector<game::NativeModule::Body>& out) {
    if (!time_view::admitted(world,viewer)) return;
    const size_t base = out.size();
    const auto room = [&](size_t n) { return out.size()-base+n <= timeViewBodyLimit; };
    const auto prototype = [&](const char* name) {
        const int id = host.rules().findType(name);
        return id >= 0 && id <= UINT16_MAX && size_t(id) < host.rules().types.size() ? id : -1;
    };

    const int echo = prototype("echo_view");
    if (echo >= 0) world.eachExistingConst<TimeDouble>([&](Entity e, const TimeDouble& motor) {
        if (!room(1)) return;
        const auto* clip = world.tryGetConst<ChronosClip>(e);
        if (!clip || clip->actor != e || clip->player != viewer || clip->cursor >= clip->frames.size() ||
            !time_view::visible(world,clip->source,viewer) || !chronosSourcePresent(world,*clip)) return;
        const auto* source = world.tryGetConst<ChronosSource>(clip->source);
        const auto* tr = world.tryGetConst<Transform>(e);
        if (!source || source->player != viewer || !tr || !policyBounded(tr->pos) ||
            !policyBounded(tr->prevPos) || !policyBounded(motor.goal)) return;
        game::NativeModule::Body body;
        body.type = uint16_t(echo);
        body.pos = tr->pos;
        auto direction = tr->pos-tr->prevPos;
        body.moving = direction.lengthSq() > Real{};
        if (!body.moving) direction = motor.goal-tr->pos;
        body.facing = direction.lengthSq() > Real{} ? fxNormalize(direction) : Vec3{1_fx,{},{}};
        out.push_back(body);
    });

    const int panel = prototype("panel_view");
    if (panel >= 0) world.eachExistingConst<PalimpsestHistory>([&](Entity e, const PalimpsestHistory&) {
        if (!room(1)) return;
        const auto* anchor = time_view::visible(world,e,viewer);
        if (!anchor) return;
        const auto* state = world.tryGetConst<StructureState>(e);
        if (!state) return;
        const auto piece = state->pieces.find(1);
        if (piece == state->pieces.end() || piece->second.health <= 0 ||
            !validBox(piece->second.box)) return;
        const auto& bounds = piece->second.box;
        const Vec3 size = bounds.max-bounds.min;
        const Vec3 bottom = bounds.min + Vec3{size.x/2_fx,{},size.z/2_fx};
        out.push_back(time_view::box(panel,anchor->pos+bottom,size));
    });

    const int board = prototype("board_view");
    if (board >= 0) world.eachExistingConst<ParallaxPolicy>([&](Entity e, const ParallaxPolicy&) {
        if (!room(1)) return;
        const auto* anchor = time_view::visible(world,e,viewer);
        if (!anchor) return;
        const auto* prop = world.tryGetConst<CarryableDef>(e);
        const auto* pose = world.tryGetConst<CarryObjectPose>(e);
        if (!prop || !pose || pose->id != prop->id || !valid(*prop) || !physBounded(pose->position)) return;
        // The pad's local depth points along map +X and its width along -Z.
        const auto& p = pose->position;
        const auto& h = prop->half;
        const Vec3 bottom{p.z,p.y-h.y,-p.x};
        out.push_back(time_view::box(board,anchor->pos+bottom,Vec3{h.z,h.y,h.x}*2_fx));
    });

    const int openType = prototype("seam_view"), closedType = prototype("seam_closed_view");
    if (openType < 0 && closedType < 0) return;
    world.eachExistingConst<FoldPair>([&](Entity e, const FoldPair& pair) {
        if (!room(6)) return;
        const auto* anchor = time_view::visible(world,e,viewer);
        if (!anchor || pair.gates.size()!=2 || !pair.gates.contains(1) ||
            !pair.gates.contains(2) || !valid(pair.gates)) return;
        const auto& a = pair.gates.at(1);
        const auto& b = pair.gates.at(2);
        const bool closed = !a.open || !b.open;
        const int type = closed ? closedType : openType;
        if (type < 0 || !room(closed ? 8 : 6)) return; // never draw half a pair
        time_view::frame(out,type,a,anchor->pos,closed);
        time_view::frame(out,type,b,anchor->pos,closed);
    });
}

} // namespace aiverse::lib::mechanics::authoring
