#include "tests/ecs_library_access_check.h"
#include <aiverselib/BehaviorDecisionEcs.h>
#include <aiverselib/BehaviorDiagnostics.h>
#include <aiverselib/BehaviorAuthoredEcs.h>
#include <aiverselib/BehaviorCaptureEcs.h>
#include <aiverselib/BehaviorData.h>
#include "tests/AlwaysCheck.h"
#include <array>
#include <iostream>
#include <memory>

using namespace aiverse;
using namespace aiverse::lib;

struct TestReceipt {
    std::uint64_t id{};
    std::uint32_t tick{},action{};
};
inline void io(Archive& a,TestReceipt& r){a(r.id,r.tick,r.action);}

struct SharedAiHost final {
    explicit SharedAiHost(AiAuthoredPlanning authored):authored_(std::move(authored)){}
    AiAuthoredPlanning authored_;
    std::array<Entity,2> actors{};
    Entity model{kNullEntity};
    std::string name() const{return "shared-ai-channel-fixture";}
    void setup(Simulation& sim,const Json&,const Json&) {
        registerAiEnvironmentComponents(sim);
        registerAiAdaptiveComponents(sim);
        registerAiSocialComponents(sim);
        sim.registerPersistentComponent<TestReceipt>("test.ai.receipt",1);
        auto& world=sim.world();
        for (auto& actor:actors) actor=world.create();
        model=world.create();
        world.add<AiFrozenPolicyComponent>(model,AiFrozenPolicyComponent{
            {1,{{1,{-1,0,0,0,0,0,0,0}},{2,{1,0,0,0,0,0,0,0}}}}});
        auto source=world.create();
        auto known=society::Person{};known.knowledge=1;
        world.add<society::Person>(source,known);
        society::install(sim);
        sim.addSystem("test.observe",[agents=actors,modelEntity=model](Simulation& current){
            auto& w=current.world();
            for (std::size_t i=0;i<agents.size();++i) {
                const auto actor=agents[i];
                auto& p=w.get<AiBudgetParticipant>(actor);
                p.sampleTick=current.tick();p.revision=std::uint64_t(current.tick()/2)+1;
                auto& input=w.get<AiPlanningInputComponent>(actor);
                input.sampleTick=current.tick();input.revision=p.revision;
                w.get<AiDirectorInputComponent>(actor)={current.tick(),{900,900},true};
                w.get<AiLearnedInputComponent>(actor)={modelEntity,
                    {i?1000:-1000,0,0,0,0,0,0,0},current.tick(),3,true};
            }
        });
        bool refused=false;
        try {installAiAuthoredRuntime(sim,authored_);}
        catch (const std::invalid_argument&) {refused=true;}
        const World& read=world;
        AIVERSE_TEST_CHECK(refused && !read.resourceConst<AiSharedBudget>() &&
            !read.resourceConst<AiPlanningSchedule>() && !read.resourceConst<AiTrainingCapture>());
        installAiAuthoredRuntime(sim,authored_,true);
        for (std::size_t i=0;i<actors.size();++i) {
            const auto actor=actors[i];
            world.add<AiBudgetParticipant>(actor,AiBudgetParticipant{aiLegacyChannels});
            world.add<AiPlanningInputComponent>(actor,AiPlanningInputComponent{1,0,{1,0}});
            world.add<AiPlanningIntentComponent>(actor);
            world.add<AiDispatchComponent>(actor);
            world.add<AiEnvironmentQueryComponent>(actor,AiEnvironmentQueryComponent{1,{},16});
            world.add<AiEnvironmentResultComponent>(actor);
            world.add<AiInfluenceQueryComponent>(actor,AiInfluenceQueryComponent{1,16,i?12u:11u});
            world.add<AiInfluenceResultComponent>(actor);
            AiDirectorComponent director;director.config.interval=1;director.config.cooldown=1;
            world.add<AiDirectorComponent>(actor,director);
            world.add<AiDirectorInputComponent>(actor);
            world.add<AiDirectorIntentComponent>(actor);
            world.add<AiLearnedInputComponent>(actor);
            world.add<AiLearnedIntentComponent>(actor);
            world.add<AiSocialQueryComponent>(actor,AiSocialQueryComponent{1,16});
            world.add<AiSocialIntentComponent>(actor);
            world.add<AiNegotiationQueryComponent>(actor,AiNegotiationQueryComponent{1,16});
            world.add<AiNegotiationIntentComponent>(actor);
            world.add<society::Person>(actor);
            const auto contact=world.create();
            world.add<society::Contact>(contact,society::Contact{source,actor,1000,true});
            world.add<TestReceipt>(actor);
        }
        addAiEnvironmentSystem(sim,SystemAccess::named("ai.environment"),
            [](const World&,Entity,const AiEnvironmentQueryComponent&,std::uint32_t)
                ->std::optional<std::vector<AiQueryCandidate>> {
                return std::vector<AiQueryCandidate>{{77,0,1,0,10,true}};
            });
        addAiInfluenceSystem(sim,SystemAccess::named("ai.influence"),
            [](const World&,Entity,const AiInfluenceQueryComponent&,std::uint32_t)
                ->std::optional<AiInfluenceSample> {
                return AiInfluenceSample{{{1,100,10}},{{1,11,0}}};
            });
        addAiDirectorSystem(sim,"ai.director");
        addAiLearnedSystem(sim,"ai.learned");
        addAiSocialSystem(sim,SystemAccess::named("ai.social"),
            [](const World&,Entity,const AiSocialQueryComponent&,std::uint32_t)
                ->std::optional<std::vector<AiSocialOption>> {
                return std::vector<AiSocialOption>{{7,1,1000,0,10,true}};
            });
        addAiNegotiationSystem(sim,SystemAccess::named("ai.negotiation"),
            [](const World&,Entity,const AiNegotiationQueryComponent&,std::uint32_t)
                ->std::optional<AiNegotiationSample> {
                return AiNegotiationSample{{{1,0},{2,0}},{{UINT64_MAX,{{1,5},{2,5}}}}};
            });
        sim.addSystem("test.authoritative-command",[agents=actors](Simulation& current){
            auto& w=current.world();const World& read=w;
            const auto tick=current.tick();
            const auto* budget=read.resourceConst<AiSharedBudget>();
            AIVERSE_TEST_CHECK(budget && budget->grants.size()==1 &&
                budget->reservedCredits==9121 && budget->grants[0].value.used==aiLegacyChannels);
            const auto actor=Entity::fromPacked(budget->grants[0].value.entity);
            const auto other=agents[(tick+1)%2];
            AIVERSE_TEST_CHECK(actor==agents[tick%2]);
            const auto* eqs=currentAiEnvironment(current,actor);
            AIVERSE_TEST_CHECK(eqs && eqs->best==77 && !currentAiEnvironment(current,other));
            const auto* field=currentAiInfluence(current,actor);
            if (actor==agents[0]) {AIVERSE_TEST_CHECK(field && field->value==100);}
            else {AIVERSE_TEST_CHECK(!field);}
            const auto* proposal=read.tryGetConst<AiNegotiationIntentComponent>(actor);
            AIVERSE_TEST_CHECK(proposal && proposal->choice.offer==UINT64_MAX);
            const auto* input=read.tryGetConst<AiLearnedInputComponent>(actor);
            AIVERSE_TEST_CHECK(input);
            const auto features=input->features;
            unsigned committed=0;
            const auto commit=[&](Entity e,AiChannel channel,std::uint64_t action){
                if (e!=actor || channel!=AiChannel::Learned || action!=tick%2+1) return false;
                w.get<TestReceipt>(e)={std::uint64_t(tick)+1,tick,static_cast<std::uint32_t>(action)};
                ++committed;return true;
            };
            using R=AiDispatchStatus;
            AIVERSE_TEST_CHECK(dispatchAiDecision(current,other,AiChannel::Learned,commit)==R::Stale);
            AIVERSE_TEST_CHECK(dispatchAiDecision(current,actor,AiChannel::Environment,commit)==R::Stale);
            AIVERSE_TEST_CHECK(dispatchAiDecision(current,actor,AiChannel::Learned,commit)==R::Accepted);
            for (auto channel:{AiChannel::Planning,AiChannel::Director,AiChannel::Social,AiChannel::Negotiation})
                AIVERSE_TEST_CHECK(dispatchAiDecision(current,actor,channel,commit)==R::Duplicate);
            AIVERSE_TEST_CHECK(committed==1);
            const AiTrainingSample sample{std::uint64_t(tick)+1,features,tick%2+1};
            const auto verify=[](const World& snapshot,Entity e,std::uint32_t at,const AiTrainingSample& row){
                const auto* receipt=snapshot.tryGetConst<TestReceipt>(e);
                return receipt && receipt->id==row.id && receipt->tick==at &&
                    receipt->action==row.demonstrated;
            };
            AIVERSE_TEST_CHECK(recordCommittedAiSample(current,other,tick,sample,verify)==AiCaptureStatus::Refused);
            AIVERSE_TEST_CHECK(recordCommittedAiSample(current,actor,tick,sample,verify)==AiCaptureStatus::Recorded);
            AIVERSE_TEST_CHECK(recordCommittedAiSample(current,actor,tick,sample,verify)==AiCaptureStatus::Duplicate);
        });
    }
    void applyCommand(Simulation&,const Command&) {}
    void hashState(Simulation&,Hasher&) {}
    bool serializeState(Simulation&,Archive& a) {return a.ok();}
    int result(Simulation&) {return 0;}
};
static std::uint64_t exercise(const AiAuthoredPlanning& authored,bool cow) {
    Simulation sim(SimConfig{73,20,0,true},std::make_unique<SharedAiHost>(authored));
    sim.setup(Json::object(),Json::object());
    if (cow) sim.world().enableCowSnapshots(true);
    aiverse::test::auditedLibraryStep(sim);aiverse::test::auditedLibraryStep(sim);
    const auto& host=sim.module().as<SharedAiHost>();
    const auto beforeInspect=sim.checksum();
    const auto latest=inspectAiRuntime(sim,host.actors[1]);
    AIVERSE_TEST_CHECK(latest.getBool("available") && latest.getInt("completedTick")==1);
    AIVERSE_TEST_CHECK(latest["participant"].getInt("consumedMask")==aiLegacyChannels);
    AIVERSE_TEST_CHECK(latest["participant"].getBool("revisionMatches"));
    AIVERSE_TEST_CHECK(latest["sharedBudget"].getInt("reservedCredits")==9121);
    AIVERSE_TEST_CHECK(latest["planningProposal"].getBool("lastCompletedTick") &&
        latest["planningProposal"].getInt("action")==1);
    AIVERSE_TEST_CHECK(latest["negotiationProposal"].getStr("offer")=="18446744073709551615");
    AIVERSE_TEST_CHECK(latest["dispatchAttempt"].getBool("consumed"));
    const auto skipped=inspectAiRuntime(sim,host.actors[0]);
    AIVERSE_TEST_CHECK(!skipped["participant"].has("consumedMask") &&
        !skipped["planningProposal"].getBool("lastCompletedTick"));
    AIVERSE_TEST_CHECK(!inspectAiRuntime(sim,host.model).getBool("available"));
    AIVERSE_TEST_CHECK(sim.checksum()==beforeInspect);
    SimSnapshot snap;sim.saveState(snap);
    const auto bytes=sim.serialize();const auto digest=sim.checksum();
    AIVERSE_TEST_CHECK(!bytes.empty());
    const auto finish=[&](){
        aiverse::test::auditedLibraryStep(sim);aiverse::test::auditedLibraryStep(sim);
        const auto* capture=sim.world().resourceConst<AiTrainingCapture>();
        AIVERSE_TEST_CHECK(capture && capture->samples.size()==4);
        const auto trained=trainAiImitation({1,{{1,{}},{2,{}}}},capture->samples,4,1);
        AIVERSE_TEST_CHECK(trained.has_value());
        const auto dataset=writeAiDataset(capture->samples,*trained);
        AIVERSE_TEST_CHECK(readAiDataset(dataset,*trained).size()==4);
        return sim.checksum();
    };
    const auto expected=finish();
    sim.loadState(snap);AIVERSE_TEST_CHECK(sim.checksum()==digest && finish()==expected);
    std::string error;AIVERSE_TEST_CHECK(sim.deserialize(bytes,&error));
    AIVERSE_TEST_CHECK(sim.checksum()==digest && finish()==expected);
    return expected;
}

struct SharedLodHost final {
    std::array<Entity,2> actors{};
    std::string name() const{return "shared-ai-lod-fixture";}
    void setup(Simulation& sim,const Json&,const Json&) {
        registerAiDecisionLodComponent(sim);
        auto& world=sim.world();
        for (auto& actor:actors) actor=world.create();
        world.add<AiDecisionLodComponent>(actors[1]);
        sim.addSystem("test.lod.observe",[agents=actors](Simulation& current){
            auto& w=current.world();
            for(auto e:agents) {
                auto& p=w.get<AiBudgetParticipant>(e);
                p.sampleTick=current.tick();p.revision=std::uint64_t(current.tick())+1;
            }
            world::SimulationLodConfig c;c.enabled=true;
            AIVERSE_TEST_CHECK(sampleAiDecisionLod(current,agents[1],c,100,2,current.tick()==4));
        });
        AiSharedBudgetConfig config;config.tickCredits=1;config.caps.fill(0);config.caps[0]=1;
        installAiSharedBudget(sim,"test.lod.budget",config);
        for(auto e:actors) world.add<AiBudgetParticipant>(e,AiBudgetParticipant{aiChannelBit(AiChannel::Planning)});
        sim.addSystem("test.lod.check",[agents=actors](Simulation& current){
            const auto& w=static_cast<const World&>(current.world());
            const auto* b=w.resourceConst<AiSharedBudget>();
            AIVERSE_TEST_CHECK(b && b->grants.size()==1 && b->reservedCredits==1);
            const auto tick=current.tick();
            const auto expected=(tick==1 || tick==4)?agents[1]:agents[0];
            AIVERSE_TEST_CHECK(b->grants[0].value.entity==expected.packed());
            AIVERSE_TEST_CHECK(consumeAiChannel(current.world(),expected,tick,AiChannel::Planning,1));
            const auto* lod=w.tryGetConst<AiDecisionLodComponent>(agents[1]);
            if (tick==1 || tick==4) AIVERSE_TEST_CHECK(lod && lod->cadence.lastGrantTick==tick);
        });
    }
    void applyCommand(Simulation&,const Command&) {}
    void hashState(Simulation&,Hasher&) {}
    bool serializeState(Simulation&,Archive& a) {return a.ok();}
    int result(Simulation&) {return 0;}
};
static std::uint64_t exerciseLod(bool cow) {
    Simulation sim(SimConfig{73,20,0,true},std::make_unique<SharedLodHost>());
    sim.setup(Json::object(),Json::object());
    if(cow) sim.world().enableCowSnapshots(true);
    aiverse::test::auditedLibraryStep(sim);aiverse::test::auditedLibraryStep(sim);
    const auto& host=sim.module().as<SharedLodHost>();
    const auto digest=sim.checksum();
    const auto projection=inspectAiRuntime(sim,host.actors[1]);
    AIVERSE_TEST_CHECK(projection["decisionLod"].getInt("lastGrantTick")==1 &&
        projection["decisionLod"].getInt("period")==16 && sim.checksum()==digest);
    SimSnapshot snap;sim.saveState(snap);
    const auto bytes=sim.serialize();
    AIVERSE_TEST_CHECK(!bytes.empty());
    const auto finish=[&](){for(int i=0;i<4;++i)aiverse::test::auditedLibraryStep(sim);return sim.checksum();};
    const auto expected=finish();
    sim.loadState(snap);AIVERSE_TEST_CHECK(sim.checksum()==digest && finish()==expected);
    std::string error;AIVERSE_TEST_CHECK(sim.deserialize(bytes,&error));
    AIVERSE_TEST_CHECK(sim.checksum()==digest && finish()==expected);
    return expected;
}

struct LivingBudgetHost final {
    Entity actor{},group{};
    std::string name() const{return "living-budget-fixture";}
    void setup(Simulation& sim,const Json&,const Json&) {
        registerAiMemoryComponent(sim);registerAiPersonalityComponent(sim);
        registerAiBlackboardComponents(sim);registerAiGroupComponent(sim);
        auto& w=sim.world();actor=w.create();group=w.create();
        w.add<AiPersonalityComponent>(actor);w.add<AiMemoryComponent>(actor);
        w.add<AiBlackboardComponent>(group);w.add<AiBlackboardRefComponent>(actor,AiBlackboardRefComponent{group});
        w.add<AiGroupPlanComponent>(group);
        auto authored=readAiPlanning(Json::parse(R"({"schema":1,"tickCredits":320,"sharedBudget":{"planning":64,"environment":0,"influence":0,"director":0,"learned":0,"social":0,"negotiation":0,"motivation":32,"group":64},"definitions":[{"id":1,"kind":"goap","workBudget":64,"stateBudget":16,"actions":[{"id":1,"cost":1,"set":"1"},{"id":2,"cost":1,"set":"2"}]}]})"));
        sim.addSystem("test.living.observe",[e=actor,g=group](Simulation& current){
            auto& w=current.world();const auto tick=current.tick();
            for(auto id:{e,g}){auto& p=w.get<AiBudgetParticipant>(id);p.sampleTick=tick;p.revision=std::uint64_t(tick)+1;}
            auto& input=w.get<AiPlanningInputComponent>(e);
            input.sampleTick=tick;input.revision=std::uint64_t(tick)+1;
        });
        installAiAuthoredRuntime(sim,std::move(authored),false,
            SystemAccess{}.read<AiPersonalityComponent,AiMemoryComponent,AiBudgetParticipant,AiDispatchComponent,AiBlackboardRefComponent,AiBlackboardComponent>()
                .write<AiPlanningInputComponent,AiGroupPlanComponent>().writeResource<AiSharedBudget>(),
            [e=actor,g=group](Simulation& current){
            auto& w=current.world();
            AiMotivationGoal first;first.id=1;first.eligible=true;
            AiMotivationGoal second;second.id=2;second.eligible=true;second.baseUtility=10;
            const std::array goals{first,second};
            const auto resolve=[](std::uint32_t id)->std::optional<AiMotivatedPlanBinding>{
                if(id==1||id==2)return AiMotivatedPlanBinding{1,{id,0}};
                return {};
            };
            const auto choice=bindAiMotivationToPlanning(current,e,goals,32,resolve);
            AIVERSE_TEST_CHECK(choice.valid&&choice.goal==2);
            AIVERSE_TEST_CHECK(!chooseAiMotivationForGrant(current,e,goals,32).valid);
            AiGroupMember member;member.id=e.packed();member.leaderEligible=true;member.eligibleRoles=1;
            const std::array members{member};const std::array<AiGroupRole,1> roles{{{1,1}}};
            const auto allow=[](auto,auto,auto,auto,auto){return true;};
            const auto revision=w.get<AiGroupPlanComponent>(g).plan.revision;
            AIVERSE_TEST_CHECK(updateAiGroupPlan(current,g,revision,1,4,members,roles,0,64,allow)==AiGroupStatus::Complete);
            AIVERSE_TEST_CHECK(updateAiGroupPlan(current,g,revision+1,1,4,members,roles,0,64,allow)==AiGroupStatus::BudgetExceeded);
            const auto plan=readAiGroupPlan(current,e);
            AIVERSE_TEST_CHECK(plan&&plan->assignments.size()==1&&plan->assignments[0].member==e.packed());
        });
        w.add<AiBudgetParticipant>(actor,AiBudgetParticipant{aiChannelBit(AiChannel::Planning)|aiChannelBit(AiChannel::Motivation)});
        w.add<AiBudgetParticipant>(group,AiBudgetParticipant{aiChannelBit(AiChannel::Group)});
        w.add<AiPlanningInputComponent>(actor,AiPlanningInputComponent{1,0,{1,0}});
        w.add<AiPlanningIntentComponent>(actor);w.add<AiDispatchComponent>(actor);
        sim.addSystem("test.living.commit",[e=actor,g=group](Simulation& current){
            const auto& w=current.world();const auto tick=current.tick();
            AIVERSE_TEST_CHECK(evaluatedAiChannel(w,e,tick,AiChannel::Motivation)&&evaluatedAiChannel(w,g,tick,AiChannel::Group));
            const auto* b=w.resourceConst<AiSharedBudget>();AIVERSE_TEST_CHECK(b&&b->reservedCredits==320);
            unsigned called=0;
            AIVERSE_TEST_CHECK(dispatchAiIntent(current,e,[&](Entity actor,std::uint32_t action){++called;return actor==e&&action==2;})==AiDispatchStatus::Accepted);
            AIVERSE_TEST_CHECK(called==1);
        });
    }
    void applyCommand(Simulation&,const Command&) {}
    void hashState(Simulation&,Hasher&) {}
    bool serializeState(Simulation&,Archive& a) {return a.ok();}
    int result(Simulation&) {return 0;}
};
static void exerciseLivingBudget(){
    Simulation sim(SimConfig{73,20,0,true},std::make_unique<LivingBudgetHost>());
    sim.setup(Json::object(),Json::object());sim.world().enableCowSnapshots(true);
    aiverse::test::auditedLibraryStep(sim);const auto bytes=sim.serialize();const auto digest=sim.checksum();
    AIVERSE_TEST_CHECK(!bytes.empty());aiverse::test::auditedLibraryStep(sim);const auto expected=sim.checksum();
    std::string error;AIVERSE_TEST_CHECK(sim.deserialize(bytes,&error)&&sim.checksum()==digest);
    aiverse::test::auditedLibraryStep(sim);AIVERSE_TEST_CHECK(sim.checksum()==expected);
}
int main(int argc,char** argv){
    AIVERSE_TEST_CHECK(argc==2);
    const auto authored=readAiPlanning(Json::parseFile(argv[1]));
    AIVERSE_TEST_CHECK(authored.sharedBudget && authored.capture && authored.tickCredits==9121);
    AIVERSE_TEST_CHECK(exercise(authored,false)==exercise(authored,true));
    AIVERSE_TEST_CHECK(exerciseLod(false)==exerciseLod(true));
    exerciseLivingBudget();
    std::cout<<"PASS shared AI channels, global credits, accepted receipts, binary restore and COW\n";
}
