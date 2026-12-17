// Real GameCore command -> captured event -> Lua handler -> Owner.player.
#include "apps/client/MatchFiles.h"
#include "engine/game/GameCore.h"
#include "engine/game/ScriptInternal.h"
#include "engine/markup/MarkupRepro.h"
#include "engine/data/JsonCompose.h"
#include "tests/AlwaysCheck.h"
#include <iostream>

using namespace aiverse;
namespace {
constexpr std::uint16_t grant=28763;

std::unique_ptr<Simulation> match(const Json& rules,const Json& map) {
    auto sim=std::make_unique<Simulation>(SimConfig{17,20,1,true},std::make_unique<game::GameCore>());
    AIVERSE_TEST_CHECK(sim->registerSharedCommandHandler(grant,[](Simulation& s,const Command& c){
        if(!s.world().alive(c.target)||!s.world().has<game::Unit>(c.target))return;
        s.module().as<game::GameCore>().setUnitOwner(s,c.target,2);
    }));
    sim->setup(rules,map);
    return sim;
}
}

int main(int argc,char** argv) {
    if(argc!=2)return 77;
    const std::string base=std::string(argv[1])+"/";
    auto rules=readComposedJson(base+"rules.json",fileReader());
    const auto map=Json::parseFile(base+"maps/valley.json");
    auto names=Json::array(),scripts=Json::object();
    names.push(Json::string("trace.lua"));
    scripts.set("trace.lua",Json::string(R"(
        on("captured", function(e)
          if e.owner == 2 then
            state.captured = e.owner
            game.data(e.unit).captured = e.owner
            game.set_owner(e.unit, e.old_owner)
          end
        end)
    )"));
    rules.set("scripts",names);rules.set("$scriptSources",scripts);
    auto observed=match(rules,map),control=match(rules,map);
    Entity entity=kNullEntity;
    observed->world().each<Owner,game::Unit>([&](Entity e,Owner& o,game::Unit&){
        if(!entity.valid()&&o.player==1)entity=e;
    });
    AIVERSE_TEST_CHECK(entity.valid());
    AIVERSE_TEST_CHECK(observed->traceField(entity,"Owner","player"));
    Command c;c.type=grant;c.player=1;c.seq=13;c.tick=1;c.target=entity;
    for(auto* s:{observed.get(),control.get()}){s->inject(c);s->step();s->step();}
    // E4.3a publishes both stores at tick end. Looking at a checksum or
    // serializing before this assertion could mask a missing flush.
    const auto* state=observed->world().resourceConst<game::ScriptStore>();
    const auto* data=observed->world().tryGetConst<game::ScriptData>(entity);
    const auto* otherState=control->world().resourceConst<game::ScriptStore>();
    const auto* otherData=control->world().tryGetConst<game::ScriptData>(entity);
    AIVERSE_TEST_CHECK(state&&data&&otherState&&otherData);
    const auto globals=state->state,local=data->blob;
    AIVERSE_TEST_CHECK(game::script::blobHasKey(globals,"captured")&&globals==otherState->state);
    AIVERSE_TEST_CHECK(game::script::blobHasKey(local,"captured")&&local==otherData->blob);
    AIVERSE_TEST_CHECK(control->checksum()==observed->checksum());
    const auto* afterState=observed->world().resourceConst<game::ScriptStore>();
    const auto* afterData=observed->world().tryGetConst<game::ScriptData>(entity);
    AIVERSE_TEST_CHECK(afterState&&afterData&&afterState->state==globals&&afterData->blob==local);
    const auto& core=observed->module().as<game::GameCore>();
    AIVERSE_TEST_CHECK(core.scripts()&&core.scripts()->errorCount()==0);
    using K=ExecutionTrace::Kind;
    const auto& watch=*observed->executionTrace();
    bool found=false;
    for(const auto& change:watch.nodes()) {
        if(change.kind!=K::Change||change.before.components[0]!=2||change.after.components[0]!=1)continue;
        const auto* delivery=watch.find(change.parent);
        AIVERSE_TEST_CHECK(delivery&&delivery->kind==K::Delivery);
        const auto* system=watch.find(delivery->context);
        AIVERSE_TEST_CHECK(system&&system->kind==K::System&&system->system=="scripts");
        const auto* event=watch.find(delivery->parent);
        AIVERSE_TEST_CHECK(event&&event->kind==K::Event&&event->type==game::kEvCaptured&&event->a==entity);
        const auto* origin=watch.find(event->parent);
        AIVERSE_TEST_CHECK(origin&&origin->kind==K::Command&&origin->type==grant&&origin->seq==13&&origin->tick==1);
        found=true;
    }
    AIVERSE_TEST_CHECK(found);
    const auto marked=markup::reproPoint(*observed);
    const auto replay=markup::reproReplay(*observed,{"game","rules.json","maps/valley.json",0},marked);
    AIVERSE_TEST_CHECK(replay&&marked.causes);
    const auto dir=std::filesystem::temp_directory_path()/("markup-causes-"+std::to_string(std::random_device{}()));
    AIVERSE_TEST_CHECK(std::filesystem::create_directory(dir));
    client::MatchFile slot,loaded;
    slot.map=replay->mapPath;slot.setup="{}";slot.replay=*replay;slot.seed=replay->seed;
    std::string error;
    AIVERSE_TEST_CHECK(client::MatchFiles::write(dir,"repro",true,slot,error));
    const auto manifest=markup::reproManifest(*replay,{1,2,512,640},0,"repro.avreplay",&marked,
        markup::ReproSelection{entity.packed(),false});
    {std::ofstream out(dir/"repro.json");out<<manifest;out.close();AIVERSE_TEST_CHECK(out.good());}
    AIVERSE_TEST_CHECK(client::MatchFiles::read(dir,"repro",true,loaded,error));
    const auto saved=Json::parseFile((dir/"repro.json").string());
    auto fresh=match(rules,map);
    AIVERSE_TEST_CHECK(fresh->traceField(entity,"Owner","player"));
    AIVERSE_TEST_CHECK(markup::reproReaches(*fresh,loaded.replay));
    AIVERSE_TEST_CHECK(markup::CauseReport(*fresh->executionTrace()).json().dump()==saved["causalTrace"].dump());
    AIVERSE_TEST_CHECK(std::filesystem::remove(dir/"repro.avreplay"));
    AIVERSE_TEST_CHECK(std::filesystem::remove(dir/"repro.json"));
    AIVERSE_TEST_CHECK(std::filesystem::remove(dir));
    std::cout<<"Owner.player 2 -> 1 via scripts, captured, command 28763 at tick 1. Both Lua stores flushed before checksum. Replay matched.\n";
}
