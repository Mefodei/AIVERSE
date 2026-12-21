#pragma once
#include "Components.h"
#include "Mech.h"
#include "engine/sim/Command.h"
#include "engine/sim/CommonComponents.h"
#include <span>

namespace aiverse::game {

// Command barrier only. A queued interaction must still own a completed
// gate when it arrives. MapGrid owns occupancy and path invalidation.
// GPU-TWIN: exempt — dispatch of an existing lock command and grid edits.
template<class Grid>
void applyGateLockCommand(World& world,Grid& grid,std::span<const UnitType> types,const Command& cmd) {
    if(cmd.type!=kCmdLock || cmd.param<0 || cmd.param>2)return;
    for(Entity e:cmd.units) {
        const auto* owner=world.tryGetConst<Owner>(e);
        const auto* unit=world.tryGetConst<Unit>(e);
        if(!owner || owner->player!=cmd.player || !unit || unit->type>=types.size() ||
           !types[unit->type].mech.gate)continue;
        const auto* bridge=world.tryGetConst<BridgeLaid>(e);
        const auto* footprint=world.tryGetConst<Footprint>(e);
        if(!bridge || !footprint)continue;
        const bool lock=cmd.param==1 || (cmd.param==0 && bridge->laid);
        if(lock==!bridge->laid)continue;
        const auto f=*footprint;
        grid.block(f.x,f.y,f.w,f.h,lock?1:-1);
        for(int y=f.y;y<f.y+f.h;++y)
            for(int x=f.x;x<f.x+f.w;++x)
                if(grid.inside(x,y))grid.cellChanged(x,y);
        world.get<BridgeLaid>(e).laid=!lock;
    }
}

} // namespace aiverse::game
