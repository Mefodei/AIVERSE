#include "tests/ecs_library_access_check.h"
#include "aiverselib/mechanics/NexusHeat.h"
#include "aiverselib/systems/OathInventory.h"
#include "aiverselib/systems/Glyph.h"
#include "aiverselib/world/SocietyForensics.h"
#include <iostream>

using namespace aiverse;
using namespace aiverse::lib::systems;
namespace m=aiverse::lib::mechanics;

static void check(bool result,const char* why){if(!result)throw std::runtime_error(why);}

struct RuleHost {
    Entity hero{},citizen{},gate{},witness{},item{},cell{},heater{},receiver{};
    std::string name()const{return "rules";}
    void setup(Simulation& sim,const Json&,const Json&);
    void applyCommand(Simulation&,const Command&);
    void hashState(Simulation&,Hasher&){}
    int result(Simulation&){return 0;}
};

struct Effects { unsigned breaches=0; };

static constexpr GlyphVocabulary words{7,{1,2,4}};
static constexpr GlyphPhrase phrase{1,3};
static constexpr GlyphRule unlock{1,4,BuiltinInteraction::ToggleLock,2};
static bool reachable(game::MapGrid& map) {
    std::vector<Vec3> path;
    const auto goal=map.cellCenter(6,1);
    return map.findPath(map.cellCenter(0,1),goal,game::kLayerGround,path) &&
           !path.empty() && path.back().x==goal.x;
}

void RuleHost::setup(Simulation& sim,const Json&,const Json&) {
    auto& w=sim.world();
    hero=w.create();citizen=w.create();gate=w.create();witness=w.create();
    item=w.create();cell=w.create();heater=w.create();receiver=w.create();
    for(Entity e:{hero,citizen,gate})w.add<Owner>(e,Owner{1});
    w.add<Owner>(witness,Owner{2});
    w.add<GlyphBook>(hero,GlyphBook{7,1});
    w.add<GlyphBook>(witness,GlyphBook{7,2});
    for(Entity e:{hero,citizen})w.add<GlyphGateCursor>(e);
    w.add<game::Unit>(gate);
    w.add<game::BridgeLaid>(gate);
    w.add<game::Footprint>(gate,game::Footprint{3,0,1,3});
    auto& map=w.setResource<game::MapGrid>();
    map.init(7,3);
    map.block(3,0,1,3,1);
    check(!reachable(map),"sealed wall");

    w.add<m::NexusHeatEmitter>(heater,m::NexusHeatEmitter{1,receiver,3333});
    w.add<m::NexusHeatEmitter>(receiver,m::NexusHeatEmitter{2,heater,3333});
    w.setResource<m::HeatState>();
    w.add<Effects>(hero);
    w.add<OathUses>(hero);
    w.add<OathEquipCursor>(hero);
    check(acceptOath(w.add<OathState>(hero),{1,0,10,{},8,0,4,91},0,0,0),"oath acceptance");
    auto& catalog=w.setResource<m::InventoryCatalog>().byType;
    catalog.emplace(10,lib::gameplay::ItemType{10,2,0,3});
    catalog.emplace(11,lib::gameplay::ItemType{11,1,1,0});
    w.add<m::InventoryEquipment>(hero);
    w.add<m::InventoryComponent>(hero).items={{10,2}};
    w.add<m::InventoryComponent>(citizen).items={{11,1}};
    w.add<m::InventoryComponent>(witness).config.slots=0;
    w.setResource<m::InventoryCommandQueue>();
    w.setResource<m::InventoryResultQueue>();
    w.add<society::ForensicFile>(item);
    w.add<imprint::Cell>(cell).footprint=90;
    m::addInventoryTransactionSystem(sim,"inventory.commit");
    imprint::install(sim);
    sim.addSystem(SystemAccess::named("rules.commit").include(oathSettlementAccess())
        .include(society::evidenceTransferAccess()).include(m::nexusHeatAccess())
        .include(glyphGateAccess()).writeResource<game::MapGrid>().write<Effects>().stage("rules"),
        [this](Simulation& current) {
            auto& world=current.world();
            const auto tick=current.tick();
            auto dispatch=[&](Entity who,OathTermination end) {
                check(who==hero && end.consequence==91 && end.reason==OathEnd::Broken,"breach effect");
                ++world.get<Effects>(who).breaches;
            };
            check(settleOathUses(world,hero,tick,dispatch),"equipment decision");
            check(!settleOathUses(world,hero,tick,dispatch),"repeat decision");
            m::HeatNetwork network;
            for(int id:{1,2}) {
                network.rooms[id]={id,1};
                network.devices[id]={id,id};
            }
            auto pulse=[&](uint64_t id,int power,bool allow) {
                return m::stepNexusHeat(world,network,tick,0,heater,id,power,
                    [&](Entity e){return allow && (e==heater || e==receiver);});
            };
            check(!pulse(tick+1,101,false),"unauthorized pulse");
            if(tick)check(!pulse(tick,101,true),"replayed heat id on later tick");
            int power=tick==1?-101:101;
            auto heat=pulse(tick+1,power,true);
            check(heat && heat->deviceEnergy.at(1)+heat->deviceEnergy.at(2)==power,"heat sum");
            const auto share=tick==0?33:tick==1?-33:0;
            check(heat->deviceEnergy.at(2)==share && !pulse(tick+1,power,true),"heat share or repeat");

            auto permit=[&](Entity e,const society::CustodyEvent& event)->int64_t {
                return e==item && event.actor==hero && event.cell==cell &&
                    ((event.from==citizen && event.to==hero && event.kind==society::TransferKind::Theft) ||
                     (event.from==hero && event.to==witness && event.kind==society::TransferKind::Plant))?11:0;
            };
            if(!tick) {
                society::CustodyEvent theft{1,tick,citizen,hero,witness,cell,society::TransferKind::Theft};
                check(!society::transferEvidence(current,item,theft,permit),"spoofed theft");
                theft.actor=hero;
                check(society::transferEvidence(current,item,theft,permit) &&
                      !society::transferEvidence(current,item,theft,permit),"theft delivery");
                auto* grid=world.resource<game::MapGrid>();
                std::vector<game::UnitType> types(1);types[0].mech.gate=1;
                const Entity observers[]={hero,witness};
                auto allow=[&](Entity e,const Command& c){return e==citizen && c.player==1;};
                auto visible=[&](Entity e,Entity,Entity){return e==hero || reachable(*grid);};
                auto demonstrate=[&] {
                    return demonstrateGlyphGate(world,*grid,types,citizen,gate,1,words,phrase,unlock,
                                                 observers,allow,visible);
                };
                check(demonstrate() && reachable(*grid),"resident gate command and navigation");
                check(world.tryGetConst<GlyphBook>(hero)->lastObservation==1 &&
                      !world.tryGetConst<GlyphBook>(witness)->lastObservation,"hidden gesture");
                auto lock=[&]{
                    Command cmd;cmd.player=1;cmd.type=game::kCmdLock;cmd.param=1;cmd.units={gate};
                    game::applyGateLockCommand(world,*grid,types,cmd);
                };
                lock();
                check(!reachable(*grid) && !demonstrate(),"resident replay after relock");
                auto speak=[&](uint8_t player,bool admitted) {
                    return executeGlyphGate(world,*grid,types,hero,player,gate,2,words,phrase,unlock,
                        [&](Entity e,const Command&){return admitted && e==hero;});
                };
                check(!speak(2,true) && !speak(1,false) && !reachable(*grid),"privilege check");
                check(speak(1,true) && reachable(*grid),"learned phrase");
                lock();
                check(!speak(1,true) && !reachable(*grid),"replayed phrase");
            } else {
                society::CustodyEvent plant{2,tick,hero,witness,hero,cell,society::TransferKind::Plant};
                check(society::transferEvidence(current,item,plant,permit)==(tick==2),"capacity or planting");
            }
        });
}

void RuleHost::applyCommand(Simulation& sim,const Command& cmd) {
    if(cmd.type!=27 || cmd.target!=hero)return;
    const auto tick=sim.tick();
    const auto id=uint64_t(tick)+1;
    auto authorize=[&](Entity e,int64_t type,uint32_t)->std::optional<OathEquipTerms> {
        if(e!=hero || type!=10 || cmd.player!=sim.world().tryGetConst<Owner>(e)->player)return {};
        return OathEquipTerms{8,tick==1};
    };
    auto equip=[&] {return queueOathEquip(sim.world(),hero,tick,id,10,tick==0?3:tick-1,authorize);};
    check(bool(equip())==(cmd.player==1),"seat check");
    check(!equip(),"repeated gear request");
}

static void scenario(bool cow) {
    auto adapter=std::make_unique<RuleHost>();
    auto* h=adapter.get();
    Simulation sim(SimConfig{67,20,0,true},std::move(adapter));
    sim.setup(Json::object(),Json::object());
    auto& w=sim.world();
    w.enableCowSnapshots(cow);
    auto step=[&] {
        auto tick=sim.tick();
        for(uint8_t player:{2,1}) {
            Command cmd;cmd.type=27;cmd.player=player;cmd.tick=tick;cmd.target=h->hero;cmd.seq=tick;
            sim.submit(cmd);
        }
        test::auditedLibraryStep(sim);
        check(w.tryGetConst<m::InventoryEquipment>(h->hero)->slots.size()==tick,"equipment");
        check(oathRewardTags(*w.tryGetConst<OathState>(h->hero))==(tick<2?4u:0u),"oath ward");
        check(w.tryGetConst<Effects>(h->hero)->breaches==(tick==2?1u:0u),"consequence count");
        const auto* file=w.tryGetConst<society::ForensicFile>(h->item);
        check(file->transferCount==(tick<2?1:2) && file->transfers[0].footprint==80,"private history");
        check(w.tryGetConst<m::InventoryComponent>(h->witness)->items.empty()==(tick<2),"transfer rollback");
    };
    step();step();
    check(w.resourceConst<m::HeatState>()->temperature.at(1)==0,"cooling balance");
    auto equipped=w.get<m::InventoryEquipment>(h->hero);
    auto oath=w.get<OathEquipCursor>(h->hero);
    auto glyph=w.get<GlyphGateCursor>(h->hero);
    auto heat=w.get<m::NexusHeatEmitter>(h->heater);
    std::string bytes;
    Archive write(&bytes);
    write(equipped,oath,glyph,heat);
    check(write.ok(),"write equipment and cursors");
    equipped={};oath={};glyph={};heat={};
    Archive read(static_cast<const std::string&>(bytes));
    read(equipped,oath,glyph,heat);
    check(read.ok() && equipped.slots.size()==1 && equipped.slots.front().type==10 &&
          oath.lastRequest==2 && glyph.lastEvent==2 && heat.lastEvent==2 &&
          heat.peer==h->receiver,"restore equipment and channel cursors");
    equipped.slots.push_back(equipped.slots.front());
    std::string bad;
    Archive malformed(&bad);
    malformed(equipped);
    check(!malformed.ok(),"duplicate equipment slot accepted");
    SimSnapshot before;
    sim.saveState(before);
    for(int pass=0;pass!=2;++pass) {
        if(pass)sim.loadState(before);
        w.destroy(h->receiver);
        auto replacement=w.create();
        check(replacement.index==h->receiver.index,"recycled receiver");
        w.add<m::NexusHeatEmitter>(replacement,m::NexusHeatEmitter{2,h->heater,10000});
        w.get<m::InventoryComponent>(h->witness).config.slots=1;
        step();
        check(w.resourceConst<m::HeatState>()->temperature.at(1)==101,"stale peer remains local");
        check(w.tryGetConst<m::InventoryComponent>(h->hero)->items.empty(),"unmatched bag");
    }
}
int main() {
    scenario(false);scenario(true);
    std::cout<<"PASS Simulation NEXUS heat / OATH equip / FORENSICS custody / GLYPH gate path and replay\n";
}
