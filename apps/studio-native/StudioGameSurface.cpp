#include "engine/compute/ComputeReport.h"
#include "aiverselib/world/EvolveVisualization.h"
#include "engine/world/TerraWeaveEcsAuthority.h"
#include "engine/world/TerraWeaveForestEcology.h"
#include "engine/world/TerraWeaveForestDeadwood.h"
#include "engine/physis/Physis.h"
#include "apps/studio-native/StudioGameSurface.h"
#include <aiverselib/BehaviorCaptureEcs.h>
#include <aiverselib/BehaviorEcs.h>
#include "apps/studio-native/StudioPlanetWorldProcesses.h"
#include "apps/studio-native/StudioPlanetLiveSnapshot.h"
#include "apps/studio-native/StudioPlanetForestSnapshot.h"
#include "apps/studio-native/StudioPlanetLiveTerrain.h"
#include "apps/studio-native/StudioPlanetLiveBudget.h"
#include "apps/studio-native/StudioPlanetAetherSnapshot.h"
#include "apps/studio-native/StudioPlanetFractureSnapshot.h"
#include "apps/studio-native/StudioPlanetMorphSnapshot.h"
#include "apps/studio-native/StudioPlanetEchoSnapshot.h"
#include "apps/studio-native/StudioPlanetCrowdSnapshot.h"
#include "apps/studio-native/StudioPlanetCircuitSnapshot.h"
#include "apps/studio-native/StudioPlanetSocietySnapshot.h"
#include "engine/sim/Simulation.h"
#include "apps/editor/core/SimTools.h"
#include <charconv>
#include <fstream>
#include <sstream>
#include "engine/sim/CommonComponents.h"
#include "engine/game/GameCore.h"
#include "engine/actor/ActorModule.h"
#include <utility>
#include "engine/render/StaticGeometryReport.h"
#include "engine/render/GlobalGeometryPool.h"
#include "engine/game/Script.h"
#include "engine/view/game/GameViewScript.h"
#include "engine/world/WorldPersistenceDiagnostics.h"
#include "engine/mechanics/world/SimulationLod.h"
#include "apps/studio-native/StudioRuntimeEdit.h"
#if !defined(NDEBUG)
#include "apps/studio-native/StudioMarkupObjectDraft.h"
#include "apps/studio-native/StudioMarkupObjectTransaction.h"
#include "engine/livepatch/ObjectPatch.h"
#include "engine/markup/MarkupEdits.h"
#endif
#include "apps/editor/core/PhysisDiagnosticFrame.h"
#include "engine/world/PhysisNaturePresentation.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <stdexcept>

namespace aiverse::studio {
#if !defined(NDEBUG)
struct StudioGameSurface::MarkupObjectRun {
    livepatch::Scope scope;
    StudioMarkupObjectTransaction transaction;
    std::optional<StudioMarkupObjectTransaction::PresentationReceipt> receipt;
    bool opened=false,refreshFailed=false,closeRequested=false;
};
#endif
StudioGameSurface::StudioGameSurface(std::unique_ptr<gfx::Device> device):device_(std::move(device)) {
    if (!device_) throw std::runtime_error("Game GPU device unavailable");
    lifetime_=std::make_unique<render::RenderDeviceLifetime>(*device_);
    host_=std::make_unique<client::HostedClient>();
}
StudioGameSurface::~StudioGameSurface() {
    // HostedClient stops and drains by a real GPU idle/fence before device dies.
    actor_.reset();
    host_.reset();
#if !defined(NDEBUG)
    // Old authority is no longer active; never attempt rollback against a replacement.
    if(markupObjectRun_)markupObjectRun_->transaction.ownerResetConfirmed();
    markupObjectRun_.reset();
#endif
    discardMarkupCapture();
    lifetime_->retire();
}
void StudioGameSurface::start(const StudioGameLaunch& plan,const std::string& assets) {
    error_.clear();launch_=plan;assets_=assets;matchObserved_=false;runtimeDebugEdited_=false;++runtimeEpoch_;worldProcessDiagnostics_.reset();
    if (plan.actorSession) {
        stop();
        actor_=client::HostedActorClient::open(*device_,plan.project,assets,plan.map.value_or(0));
        return;
    }
    stop(); // the previous client must be released before the new one initialises its UI
    host_->start(*device_,plan.project,assets,lifetime_->lease(),plan.map,plan.localSeat);
    if (plan.camera) { const auto& c=*plan.camera; host_->setStartCamera(c[0],c[1],c[2],c[3],c[4]); }
}
void StudioGameSurface::stop() {
    // Stop destroys/retires the old authority, not a transaction resume.
    host_->suspendInput();host_->stop();
#if !defined(NDEBUG)
    if(markupObjectRun_)markupObjectRun_->transaction.ownerResetConfirmed();
    markupObjectRun_.reset();
#endif
    discardMarkupCapture();aiTraceReader_={};aiTraceRef_.clear();aiTraceEpoch_.clear();
    actor_.reset();matchObserved_=false;runtimeDebugEdited_=false;++runtimeEpoch_;
    worldProcessDiagnostics_.reset();host_->collectGpuRetirements();drainRetiredClients();
}
// Each GameClient's UiLayer owns the process-wide RmlUi instance, so two live clients corrupt it (a second
// Rml::Shutdown at close faults). Studio stops outside a GPU frame, where the client gets no completion
// fence and collectGpuRetirements never frees it: release it here after a real GPU idle instead.
void StudioGameSurface::drainRetiredClients() {
    if (!host_->pendingRetiredClients() || !host_->canShutdown() || !device_->waitForSubmittedGpuWork()) return;
    try { host_->drainAfterGpuIdle(); }
    catch (const std::exception& e) { std::fprintf(stderr,"[studio] hosted client retirement deferred: %s\n",e.what()); }
}
void StudioGameSurface::setDevice(const StudioGameDevice& profile) {
    if(markupActive())throw std::runtime_error("Close MARKUP before changing the Game device");
    (void)profile.profile();suspend();profile_=profile;
}
void StudioGameSurface::setSimulationSpeed(double speed) {
    if(markupActive())throw std::runtime_error("Close MARKUP before changing simulation speed");
    if (!(speed >= 0.25 && speed <= 16)) throw std::runtime_error("Game speed must be between 0.25 and 16");
    if (actor_ || !host_->setSpeed(speed)) throw std::runtime_error("Speed requires a local match");
}
void StudioGameSurface::control(const std::string& action) {
    if (action=="restart") {
        if (!actor_ && !host_->active()) throw std::runtime_error("Start a game before restarting");
        start(launch_,assets_);return;
    }
    if(markupActive())throw std::runtime_error("Close MARKUP before controlling the game");
    if (actor_) {
        if (action=="pause" || action=="resume") actor_->pause(action=="pause");
        else if (action=="step" && actor_->paused()) actor_->step();
        else throw std::runtime_error("Step requires a paused local actor session");
        return;
    }
    if(action=="checkpointSave"||action=="checkpointRestore"){
        if(!host_->checkpoint(action=="checkpointRestore"))throw std::runtime_error("Checkpoint requires a paused local match and valid saved state");
        if(action=="checkpointRestore"){++runtimeEpoch_;worldProcessDiagnostics_.reset();aiTraceReader_={};aiTraceRef_.clear();aiTraceEpoch_.clear();}
        return;
    }
    if(action=="speed1"||action=="speed2"||action=="speed5"||action=="speed10"||action=="speed25"||action=="speed50"||action=="speed100"){
        if(!host_->setSpeed(std::stoi(action.substr(5))))throw std::runtime_error("Speed requires a local match");
        return;
    }
    const bool ok=action=="pause"?host_->setPaused(true):action=="resume"?host_->setPaused(false):
        action=="step"?host_->stepOnce():false;
    if (!ok) throw std::runtime_error("Control unavailable: use a loaded local match; Step requires editor Pause and a closed game menu");
}
void StudioGameSurface::suspend() {
    pollMarkupCapture();
    if (actor_) {
        platform::Event lost{};lost.type=platform::EventType::FocusLost;
        actor_->event(lost);
    } else {
        host_->suspendInput();host_->collectGpuRetirements();
    }
}
void StudioGameSurface::event(const platform::Event& event) {
    if(markupActive()) {
        if(event.type==platform::EventType::FocusLost)host_->suspendInput();
        return;
    }
    if (actor_) {
        auto local=event;
        local.x/=inputScale_;local.y/=inputScale_;
        actor_->event(local);return;
    }
    if (!host_->active()) return;
    if (event.type==platform::EventType::FocusLost) { suspend();return; }
    if (event.type==platform::EventType::MouseDown || event.type==platform::EventType::FocusGained)
        host_->place(0,0,inputScale_,true);
    host_->event(event);
}
void StudioGameSurface::frame(int w,int h,float pw,float ph,double dt,bool focused) {
    pollMarkupCapture();
    host_->collectGpuRetirements();
    // graph_gpu_owner_profile: completed scoped GPU queries of this device only (no frame timing APIs).
    for (const auto& timing : device_->takeLegacyGpuScopeTimings()) (void)graphGpuProfile_.complete(timing,device_->frameSerial());
    graphGpuProfile_.expire(device_->frameSerial());
    if ((!actor_ && !host_->active()) || w<2 || h<2) return;
#if !defined(NDEBUG)
    // During Object review only the verified redraw path may execute.
    if(markupObjectRun_&&(markupObjectRun_->refreshFailed||!markupVerifiedRefresh_))return;
#endif
    const auto logical=profile_.size(pw,ph);
    inputScale_=pw/std::max(1.0f,logical.first);
    if (actor_) {
        try {actor_->frame(w,h,logical.first,logical.second,std::clamp(dt,0.0,0.1));}
        catch(const std::exception& e) {error_=e.what();stop();}
        return;
    }
    host_->place(0,0,inputScale_,focused&&!markupActive());
    // scheduleMarkupCapture tags this exact frame. Arming a framebuffer-only
    // drawable after the first pass would copy a different serial on Metal.
    StudioMarkupDrawable readable(*device_,*host_,
        markupGate_.phase()==markup::PauseGate::Phase::AwaitFrame&&!markupReadback_&&
        !captureSlot_.busy()&&device_->info().backend==gfx::Backend::Metal);
    device_->beginFrame(w,h);
    try {
        // A loading step may not draw yet; initialize the actual drawable.
        gfx::PassDesc clear;device_->beginPass(clear);device_->endPass();
#if !defined(NDEBUG)
        const auto* markupSim=liveSimulation();
        const bool requestOwners=markupGate_.phase()==markup::PauseGate::Phase::AwaitFrame&&
            !markupReadback_&&!captureSlot_.busy()&&markupEpoch_==runtimeEpoch_&&markupSim&&
            markupSim->tick()==markupTick_&&device_->gpuHealthy()&&
            StudioMarkupFrame::validKey({markupEpoch_,device_->frameSerial(),std::uint32_t(w),std::uint32_t(h)})&&
            (markupVerifiedRefresh_||host_->requestMarkupOpaque(markupEpoch_));
#endif
#if !defined(NDEBUG)
        if(markupVerifiedRefresh_&&markupGate_.phase()==markup::PauseGate::Phase::AwaitFrame) {
            if(!markupReadback_&&!captureSlot_.busy()) {
                if(!requestOwners||!host_->refreshMarkupPresentation(markupEpoch_,w,h,logical.first,logical.second,
                        profile_.profile().touch,profile_.insets())) {
                    // A failed redraw must never publish a new image.
                    device_->endFrame();
                    if(markupObjectRun_)failMarkupObjectRefresh("Verified Object redraw refused; rollback or stop the game.");
                    else {markupCaptureError_="Verified paused redraw refused; MARKUP refresh closed."; (void)endMarkupCapture();}
                    return;
                }
                if(markupObjectRun_) {
                    StudioMarkupObjectTransaction::PresentationReceipt receipt;
                    const auto read=[&]()->std::optional<StudioMarkupStateStamp>{
                        auto* sim=liveSimulation();
                        if(!sim||!host_->studioObjectPatchBarrier())return {};
                        return StudioMarkupStateStamp{sim->checksum(),sim->executedCommands().size()};
                    };
                    const markup::FrameKey key{markupEpoch_,device_->frameSerial(),std::uint32_t(w),std::uint32_t(h)};
                    if(markupObjectRun_->transaction.presentationVerified(markupObjectBarrier(),key,read,receipt)!=livepatch::Result::Ok) {
                        (void)host_->takeMarkupOpaque();(void)host_->takeMarkupUiCoverage();
                        device_->endFrame();failMarkupObjectRefresh("Object presentation receipt refused; rollback or stop the game.");return;
                    }
                    markupObjectRun_->receipt=std::move(receipt);
                }
            } else {
                // In-flight image readback owns the slot. Do not execute a
                // normal client frame while awaiting verified capture.
                device_->endFrame();pollMarkupCapture();return;
            }
        } else
#endif
        {
            graph_gpu_profile::Scope graphScope(*device_,graphGpuProfile_,"play-viewport-render",2ULL);
            host_->frame(std::clamp(dt,0.0,0.1),{}, {},w,h,logical.first,logical.second,profile_.profile().touch,profile_.insets());
        }
#if !defined(NDEBUG)
        if(requestOwners) {
            markupOwnersPending_=host_->takeMarkupOpaque();
            markupUi_=host_->takeMarkupUiCoverage();
            // Bounds are sufficient for admission; do not retain the alpha image.
            if(markupUi_)markupUi_->alphaEvidence.reset();
        }
#endif
        scheduleMarkupCapture(w,h);
        device_->endFrame();
        pollMarkupCapture();
        const bool match=host_->inMatch();
        if(match && !matchObserved_){
            if (!actor_ && launch_.startSpeed!=1) setSimulationSpeed(launch_.startSpeed);
            ++runtimeEpoch_;runtimeDebugEdited_=false;
            setupRefs_.clear();playIds_.clear();graphHistory_.clear();graphWatch_.clear();
            if(auto* sim=liveSimulation();sim&&!actor_&&!launch_.sourceMap.empty()){
                // Map entity names ("id" in the map) for play_units / play_command, as the editor did at setup.
                try{
                    std::ifstream file(launch_.sourceMap,std::ios::binary);std::stringstream text;text<<file.rdbuf();
                    if(file)playIds_=editor::mapEntityIds(*sim,sim->module().as<game::GameCore>(),Json::parse(text.str()));
                }catch(...){playIds_.clear();}
            }
            if(auto* sim=liveSimulation()){
                const auto entities=sim->world().entityState();
                for(uint32_t i=0;i<entities.alive.size();++i)
                    if(entities.alive[i])setupRefs_.push_back(editor::worldRef(Entity{i,entities.gens[i]}));
                std::sort(setupRefs_.begin(),setupRefs_.end());
            }
        }
        if(!match&&matchObserved_){worldProcessDiagnostics_.reset();aiTraceReader_={};aiTraceRef_.clear();aiTraceEpoch_.clear();}
        matchObserved_=match;
        if (match) samplePlayers();
        captureGraphWatch();
        if (host_->quitRequested()) stop();
        if (!host_->errorText().empty()) error_=host_->errorText();
    } catch (const std::exception& e) {
        device_->endPass();device_->endFrame();error_=e.what();stop();
    }
}
Simulation* StudioGameSurface::liveSimulation() const {
    if (actor_) return &actor_->simulation();
    return host_->inMatch()?host_->simulation():nullptr;
}
bool StudioGameSurface::paused() const {return actor_?actor_->paused():host_->paused();}
bool StudioGameSurface::canControl() const {return actor_ || host_->canControl();}
bool StudioGameSurface::canStep() const {return !markupActive()&&(actor_?actor_->paused():host_->canStep());}
bool StudioGameSurface::captureNextFrame(gfx::Device::CaptureFn callback) {
    if(markupActive()||!callback)return false;
    auto ticket=captureSlot_.acquire();
    if(!ticket)return false;
    device_->captureNextFrame([ticket,callback=std::move(callback)](int w,int h,std::vector<std::uint8_t> rgba) mutable {
        StudioCaptureSlot::Complete complete{ticket};
        callback(w,h,std::move(rgba));
    });
    return true;
}
void StudioGameSurface::discardMarkupCapture() noexcept {
    // Stop/restart is a runtime replacement; never resume a new authority.
    markupGate_.runtimeReplaced();markupEpoch_=markupTick_=0;markupVerifiedRefresh_=false;
    markupReadback_.reset();markupFrame_.reset();markupDeadline_={};markupLeaseDeadline_={};
#if !defined(NDEBUG)
    markupOwnersPending_.reset();markupOwners_.reset();markupUi_.reset();
    markupObjectOutcome_.reset();
#endif
}
bool StudioGameSurface::beginMarkupCapture() {
    if(markupActive())return false;
    markupCaptureError_.clear();
    const auto* sim=liveSimulation();
    if(actor_||!matchObserved_||!sim||!host_->canDebug()||captureSlot_.busy()) {
        markupCaptureError_="MARKUP requires a loaded controllable local match and a free capture slot.";
        return false;
    }
    // An in-game menu or other pause owner is not an editor pause.
    if(host_->paused()&&!host_->canStep()) {
        markupCaptureError_="Close the game menu before MARKUP.";return false;
    }
    markupEpoch_=runtimeEpoch_;markupTick_=sim->tick();
    using A=markup::PauseGate::Action;
    const auto action=markupGate_.enter(markupEpoch_,true,host_->paused());
    if(action==A::Rejected){discardMarkupCapture();return false;}
    if(action==A::Pause) {
        // HostedClient::setPaused is synchronous; no pending async authority.
        if(!host_->setPaused(true)||!host_->paused()) {
            (void)markupGate_.pauseRejected(markupEpoch_);discardMarkupCapture();
            markupCaptureError_="Game pause refused.";return false;
        }
        if(markupGate_.pauseConfirmed(markupEpoch_,true)!=A::Capture) {
            markupCaptureError_="Game pause acknowledgement refused.";
            (void)endMarkupCapture();return false;
        }
    }
    host_->suspendInput();
    markupDeadline_=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    ++markupLeaseSerial_;
    markupLeaseDeadline_=std::chrono::steady_clock::now()+std::chrono::seconds(15);
    return true;
}
bool StudioGameSurface::markupRefreshAvailable() const {
#if !defined(NDEBUG)
    const auto* sim=liveSimulation();
    return !markupObjectRun_&&markupFrame_&&!captureSlot_.busy()&&sim&&markupEpoch_==runtimeEpoch_&&
        sim->tick()==markupTick_&&markupGate_.canDraw(markupEpoch_,host_->paused())&&
        host_->canRefreshMarkupPresentation();
#else
    return false;
#endif
}
bool StudioGameSurface::refreshMarkupCapture(const std::string& serial,const std::string& tick) {
#if !defined(NDEBUG)
    if(!markupRefreshAvailable()||serial!=std::to_string(markupFrame_->key.serial)||
       tick!=std::to_string(markupTick_)||!markupGate_.requestRefresh(markupFrame_->key,true))return false;
    markupFrame_.reset();markupReadback_.reset();
    markupOwnersPending_.reset();markupOwners_.reset();markupUi_.reset();
    markupVerifiedRefresh_=true;markupCaptureError_.clear();
    markupDeadline_=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    return true;
#else
    (void)serial;(void)tick;return false;
#endif
}
bool StudioGameSurface::renewMarkupLease(const std::string& lease) {
    pollMarkupCapture();
    if(lease.empty()||lease!=markupLease())return false;
    markupLeaseDeadline_=std::chrono::steady_clock::now()+std::chrono::seconds(15);
    return true;
}
bool StudioGameSurface::endMarkupCapture() {
    if(!markupActive())return true;
#if !defined(NDEBUG)
    if(markupObjectRun_) {
        markupObjectRun_->closeRequested=true;
        auto& tx=markupObjectRun_->transaction;
        if(tx.phase()==livepatch::Phase::Preview&&!tx.rollbackRefreshPending()) {
            const std::string id(tx.patchId());
            (void)markupObjectRollback(id);
        }
        if(!tx.resumeAllowed()||!finishMarkupObject()) {
            if(markupCaptureError_.empty())markupCaptureError_="Object transaction unresolved; waiting for rollback or Stop.";
            return false;
        }
    }
#endif
    markupFrame_.reset();markupReadback_.reset();
#if !defined(NDEBUG)
    markupOwnersPending_.reset();markupOwners_.reset();markupUi_.reset();
#endif
    if(markupEpoch_!=runtimeEpoch_||!liveSimulation()||!host_->canDebug()) {
        discardMarkupCapture();return true;
    }
    using A=markup::PauseGate::Action;using P=markup::PauseGate::Phase;
    const auto action=markupGate_.phase()==P::AwaitResume?A::Resume:markupGate_.leave(markupEpoch_,host_->paused());
    if(action==A::Rejected)return false;
    if(action==A::Resume) {
        if(host_->paused()&&!host_->setPaused(false)) {
            markupCaptureError_="Resume refused by the game owner; close or stop the session.";return false;
        }
        if(!markupGate_.resumeConfirmed(markupEpoch_,host_->paused()))return false;
    }
    host_->suspendInput();discardMarkupCapture();return true;
}
void StudioGameSurface::pollMarkupCapture() {
    if(!markupActive())return;
    using P=markup::PauseGate::Phase;
    if(markupGate_.phase()==P::AwaitResume)return; // explicit end retry, not automatic resume loop
    if(markupLeaseDeadline_!=std::chrono::steady_clock::time_point{}&&
       std::chrono::steady_clock::now()>=markupLeaseDeadline_) {
#if !defined(NDEBUG)
        if(markupObjectRun_) {
            if(!markupObjectRun_->closeRequested){
                markupCaptureError_="MARKUP panel lease expired; resolving Object transaction.";
                (void)endMarkupCapture();
            }
            if(!markupActive())return;
        } else
#endif
        {
            markupCaptureError_="MARKUP panel lease expired.";
            (void)endMarkupCapture();return;
        }
    }
    auto* sim=liveSimulation();
    if(markupEpoch_!=runtimeEpoch_||!sim||!host_->canDebug()||!host_->paused()||sim->tick()!=markupTick_) {
#if !defined(NDEBUG)
        if(markupObjectRun_) {failMarkupObjectRefresh("Object authority changed; Stop required.");return;}
#endif
        markupCaptureError_="Runtime or paused tick changed; MARKUP capture cancelled.";
        (void)endMarkupCapture();return;
    }
#if !defined(NDEBUG)
    if(markupObjectRun_&&markupObjectRun_->refreshFailed)return;
    if(markupFrame_&&markupOwnersPending_) {
        if(markupOwnersPending_->ready()) {
            auto owners=markupOwnersPending_->take(markupFrame_->key);
            markupOwnersPending_.reset();
            if(owners&&markup::validPixelOwnership(*owners,markupFrame_->key)&&
               studioMarkupOwnersCurrent(owners->frame,markupFrame_->key,1,owners->owners,
                 [&](std::uint32_t index,std::uint32_t generation){return sim->world().alive(Entity{index,generation});}))
                markupOwners_=std::move(*owners);
        } else if(std::chrono::steady_clock::now()>=markupDeadline_)markupOwnersPending_.reset();
    }
#endif
    if(markupGate_.phase()!=P::AwaitFrame)return;
    if(markupReadback_&&markupReadback_->ready()) {
        auto frame=markupReadback_->take(markupEpoch_,markupTick_,true);
        markupReadback_.reset();
#if !defined(NDEBUG)
        if(markupObjectRun_) {
            auto& run=*markupObjectRun_;
            const auto read=[&]()->std::optional<StudioMarkupStateStamp>{
                if(!host_->studioObjectPatchBarrier())return {};
                return StudioMarkupStateStamp{sim->checksum(),sim->executedCommands().size()};
            };
            if(!frame||!run.receipt||run.transaction.verifiedReadback(markupObjectBarrier(),*run.receipt,frame->key,read)!=livepatch::Result::Ok) {
                failMarkupObjectRefresh("Object readback receipt refused; rollback or Stop required.");return;
            }
            run.receipt.reset();
        }
#endif
        if(frame&&markupGate_.frameReady(frame->key,true)) {
            markupFrame_=std::move(*frame);markupVerifiedRefresh_=false;
#if !defined(NDEBUG)
            if(markupObjectRun_&&markupObjectRun_->transaction.resumeAllowed()) {
                const bool close=markupObjectRun_->closeRequested;
                if(!finishMarkupObject())failMarkupObjectRefresh("Object owner release refused; Stop required.");
                else if(close)(void)endMarkupCapture();
            }
#endif
            return;
        }
#if !defined(NDEBUG)
        if(markupObjectRun_){failMarkupObjectRefresh("Object frame gate refused; Stop required.");return;}
#endif
        markupCaptureError_="Tagged Game readback failed or did not match the requested frame.";
        (void)endMarkupCapture();return;
    }
    if(std::chrono::steady_clock::now()>=markupDeadline_) {
#if !defined(NDEBUG)
        if(markupObjectRun_){failMarkupObjectRefresh("Object capture timed out; rollback or Stop required.");return;}
#endif
        markupCaptureError_="Game MARKUP capture timed out.";
        (void)endMarkupCapture();
    }
}
std::optional<std::string> StudioGameSurface::markupOwnershipReport(const markup::Annotation& annotation) const {
#if !defined(NDEBUG)
    const auto* sim=liveSimulation();
    if(markupFrame_&&markupOwners_&&sim&&host_->canDebug()&&host_->paused()&&
       markupEpoch_==runtimeEpoch_&&sim->tick()==markupTick_&&annotation.frame==markupFrame_->key&&
       studioMarkupOwnersCurrent(markupOwners_->frame,annotation.frame,1,markupOwners_->owners,
         [&](std::uint32_t index,std::uint32_t generation){return sim->world().alive(Entity{index,generation});}))
        return markup::pixelOwnershipReport(annotation,*markupOwners_);
#else
    (void)annotation;
#endif
    return {};
}
StudioMarkupInspectorGate StudioGameSurface::markupInspectorCandidates(const markup::Annotation& annotation) const {
    StudioMarkupInspectorGate gate(annotation.frame);
#if !defined(NDEBUG)
    const auto* sim=liveSimulation();
    if(!markupFrame_||!markupOwners_||!markupUi_||!sim||!host_->canDebug()||!host_->paused()||
       markupEpoch_!=runtimeEpoch_||sim->tick()!=markupTick_||annotation.frame!=markupFrame_->key||
       !markupUi_->matches(annotation.frame)||
       !studioMarkupOwnersCurrent(markupOwners_->frame,annotation.frame,1,markupOwners_->owners,
         [&](std::uint32_t index,std::uint32_t generation){return sim->world().alive(Entity{index,generation});}))
        return gate;
    std::uint64_t budget=64000000;
    for(const auto& stroke:annotation.strokes) {
        const auto overlap=markupUi_->possibleOverlap(annotation.frame,stroke);
        if(!overlap||*overlap)continue;
        const auto region=markup::inspectPixelRegion(*markupOwners_,annotation.frame,stroke,budget);
        if(!region||region->budgetExceeded||region->invalidToken)continue;
        for(const auto& hit:region->hits)gate.offer(hit.owner.entity,hit.pixels,overlap,true);
        if(gate.refs().size()>=StudioMarkupInspectorGate::MaxCandidates)break;
    }
#endif
    return gate;
}
#if !defined(NDEBUG)
namespace {
std::optional<markup::FieldKind> markupFieldKind(const std::string& kind) {
    if(kind=="integer")return markup::FieldKind::Integer;
    if(kind=="number")return markup::FieldKind::Number;
    if(kind=="vec3")return markup::FieldKind::Vec3;
    return {};
}
std::optional<std::array<double,3>> markupObjectValue(const Json& value,markup::FieldKind kind,bool proposed) {
    const auto size=markup::fieldArity(kind);
    std::array<double,3> numbers{};
    if(size==3&&(!value.isArray()||value.size()!=size))return {};
    for(std::size_t i=0;i<size;++i) {
        const auto& item=size==1?value:value[i];
        if(!item.isNumber()||(proposed&&!studioMarkupObjectDecimal(item.numberLiteral())))return {};
        numbers[i]=item.toDouble();
    }
    return markup::checkedFieldValue(kind,std::span<const double>(numbers.data(),size));
}
Json markupObjectFields(const Simulation& sim,Entity entity) {
    const auto schema=livepatch::objectPatchSchema(sim);
    const auto values=livepatch::objectFieldValues(sim,entity);
    Json fields=Json::array();
    for(const auto& row:schema["fields"].items()) {
        if(fields.size()>=kStudioMarkupObjectMaxFields)break;
        const auto component=row.getStr("component"),field=row.getStr("field"),kindName=row.getStr("kind");
        const auto kind=markupFieldKind(kindName);
        if(!row.getBool("readable")||!kind||!markup::editName(component)||!markup::editName(field))continue;
        const auto& value=values[component][field];
        if(!markupObjectValue(value,*kind,false))continue;
        const auto current=value.dump(-1);
        if(current.empty()||current.size()>kStudioMarkupObjectMaxValueBytes)continue;
        Json entry=Json::object();
        entry.set("component",Json::string(component));entry.set("field",Json::string(field));
        entry.set("kind",Json::string(kindName));entry.set("current",Json::string(current));
        fields.push(std::move(entry));
    }
    return fields;
}
}
#endif
Json StudioGameSurface::markupInspect(const StudioMarkupInspectorGate& gate,const std::string& ref) {
#if !defined(NDEBUG)
    auto* sim=liveSimulation();
    if(markupFrame_&&markupOwners_&&markupUi_&&sim&&host_->canDebug()&&host_->paused()&&
       markupEpoch_==runtimeEpoch_&&sim->tick()==markupTick_&&markupUi_->matches(markupFrame_->key)&&
       gate.permits(markupFrame_->key,ref)&&
       studioMarkupOwnersCurrent(markupOwners_->frame,markupFrame_->key,1,markupOwners_->owners,
         [&](std::uint32_t index,std::uint32_t generation){return sim->world().alive(Entity{index,generation});})) {
        const auto epoch=std::to_string(runtimeEpoch_);
        const auto out=inspector_.inspect(sim,epoch,epoch,ref);
        Json result=Json::object();
        for(const auto* field:{"ref","epoch","tick","runtimeName","typeName","components","stats","ownership"})
            if(out.has(field))result.set(field,out[field]);
        // Read the existing domain values directly; canStep() intentionally
        // rejects writes during MARKUP. No edit adapter is invoked here.
        const auto entity=editor::worldEntity(std::stoull(ref));
        result.set("runtimeFields",StudioRuntimeEdit::describe(*sim,entity));
        result.set("livePatchFields",markupObjectFields(*sim,entity));
        result.set("runtimeEditAvailable",Json::fromBool(false));
        return result;
    }
#else
    (void)gate;(void)ref;
#endif
    throw std::runtime_error("MARKUP inspector candidate is unavailable or stale");
}
Json StudioGameSurface::markupObjectDraft(const StudioMarkupInspectorGate& gate,const Json& params) {
#if !defined(NDEBUG)
    // Inspection revalidates the reviewed frame, paused authority and all generations.
    if(!params["ref"].isString()||!params["component"].isString()||!params["field"].isString()||
       !params["expectedCurrent"].isString()||!params["proposed"].isString())
        throw std::runtime_error("Invalid MARKUP Object draft fields");
    const auto ref=params.getStr("ref"),component=params.getStr("component"),field=params.getStr("field");
    const auto expected=params.getStr("expectedCurrent"),proposed=params.getStr("proposed");
    if(ref.size()>20||!markup::editName(component)||!markup::editName(field)||
       proposed.empty()||proposed.size()>kStudioMarkupObjectMaxValueBytes||
       expected.empty()||expected.size()>kStudioMarkupObjectMaxValueBytes)
        throw std::runtime_error("Invalid MARKUP Object draft value");
    const auto detail=markupInspect(gate,ref);
    auto* sim=liveSimulation();
    if(!sim||!markupFrame_)throw std::runtime_error("MARKUP capture changed");
    for(const auto& row:detail["livePatchFields"].items()) {
        if(row.getStr("component")!=component||row.getStr("field")!=field)continue;
        const auto current=row.getStr("current");
        if(!studioMarkupObjectCurrentMatches(expected,current))
            throw std::runtime_error("LiveEdit field changed; inspect it again");
        const auto kind=markupFieldKind(row.getStr("kind"));
        if(!kind)break;
        const auto numbers=markupObjectValue(Json::parse(proposed),*kind,true);
        const auto before=markupObjectValue(Json::parse(current),*kind,false);
        const auto target=markup::entityTarget(std::stoull(ref));
        if(!numbers||!before||!target)throw std::runtime_error("Use a scalar or vec3 of bounded plain decimals (up to 4 fractional digits)");
        markup::EditSchema schema;
        schema.fields.push_back({component,field,field,*kind,*before});
        markup::ObjectEditBuilder builder(schema,*target);
        if(!builder.set(component,field,std::span<const double>(numbers->data(),markup::fieldArity(*kind))))
            throw std::runtime_error("Object draft value refused");
        const auto payload=builder.payload();
        if(!payload)throw std::runtime_error("Object draft payload refused");
        // Pure parse only: this is not prepare, authorization, publish or owner value acceptance.
        const auto bytes=std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(payload->data()),payload->size());
        if(!livepatch::parseObjectPatch(*sim,*target,bytes))
            throw std::runtime_error("Registered Object patch parser refused the draft");
        const auto canonical=Json::parse(*payload);
        Json result=Json::object();
        result.set("state",Json::string("draft_only"));
        result.set("target",Json::string(*target));result.set("payload",Json::string(*payload));
        result.set("before",Json::string(current));
        result.set("proposed",Json::string(canonical["ops"][std::size_t(0)]["value"].dump(-1)));
        result.set("epoch",Json::string(std::to_string(markupFrame_->key.epoch)));
        result.set("serial",Json::string(std::to_string(markupFrame_->key.serial)));
        result.set("tick",Json::string(std::to_string(markupFrame_->tick)));
        return result;
    }
    throw std::runtime_error("Field is not a readable registered LiveEdit field for this entity");
#else
    (void)gate;(void)params;
    throw std::runtime_error("Object drafts require a Debug Studio host");
#endif
}
#if !defined(NDEBUG)
livepatch::Barrier StudioGameSurface::markupObjectBarrier() const {
    const auto* sim=liveSimulation();
    const bool same=markupObjectRun_&&sim&&markupEpoch_==runtimeEpoch_&&sim->tick()==markupTick_;
    return {markupObjectRun_?markupObjectRun_->scope:livepatch::Scope{},sim?sim->tick():0,
        same&&host_->canDebug(),same&&host_->paused(),same&&host_->studioObjectPatchBarrier()};
}
bool StudioGameSurface::finishMarkupObject() {
    if(!markupObjectRun_)return true;
    auto& run=*markupObjectRun_;
    if(!run.transaction.resumeAllowed())return false;
    if(run.opened) {
        if(run.transaction.close(markupObjectBarrier())!=livepatch::Result::Ok)return false;
        run.opened=false;
    }
    if(!host_->releaseStudioObjectPatch())return false;
    if(run.transaction.outcome())markupObjectOutcome_=run.transaction.outcome();
    markupObjectRun_.reset();return true;
}
bool StudioGameSurface::queueMarkupObjectRefresh() {
    if(!markupObjectRun_)return false;
    if(markupFrame_) {
        if(!markupGate_.requestRefresh(markupFrame_->key,host_->paused()))return false;
    } else if(markupGate_.phase()!=markup::PauseGate::Phase::AwaitFrame)return false;
    markupFrame_.reset();markupReadback_.reset();
    markupOwnersPending_.reset();markupOwners_.reset();markupUi_.reset();
    markupObjectRun_->receipt.reset();markupObjectRun_->refreshFailed=false;
    markupVerifiedRefresh_=true;markupCaptureError_.clear();
    markupDeadline_=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    return true;
}
void StudioGameSurface::failMarkupObjectRefresh(const char* reason) {
    if(!markupObjectRun_)return;
    // Do not release the pause or publish an uncertified image.
    markupObjectRun_->refreshFailed=true;markupObjectRun_->receipt.reset();
    if(markupFrame_)(void)markupGate_.requestRefresh(markupFrame_->key,host_->paused());
    markupFrame_.reset();markupReadback_.reset();markupOwnersPending_.reset();markupOwners_.reset();markupUi_.reset();
    markupCaptureError_=reason;
}
bool StudioGameSurface::markupObjectPreview(const livepatch::Scope& scope,const StudioMarkupInspectorGate& gate,
                                            const Json& params,const Json& reviewedDraft) {
    using R=livepatch::Result;
    if(markupObjectRun_||!scope.valid()||scope.runtimeEpoch!=markupEpoch_||!markupRefreshAvailable())return false;
    // The native caller owns real immutable build/project/session provenance
    // and the reviewed draft. This method has no raw payload or scope RPC.
    markupObjectOutcome_.reset();
    const auto current=markupObjectDraft(gate,params);
    if(!(current==reviewedDraft))return false;
    auto run=std::make_unique<MarkupObjectRun>();run->scope=scope;
    auto owner=host_->acquireStudioObjectPatch();
    if(!owner)return false;
    markupObjectRun_=std::move(run);
    const auto read=[&]()->std::optional<StudioMarkupStateStamp>{
        auto* sim=liveSimulation();
        if(!sim||!host_->studioObjectPatchBarrier())return {};
        return StudioMarkupStateStamp{sim->checksum(),sim->executedCommands().size()};
    };
    auto& tx=markupObjectRun_->transaction;
    const auto frame=markupFrame_->key;
    try {
        const bool ran=host_->withStudioObjectPatch([&]{
        if(tx.open(markupObjectBarrier(),frame)!=R::Ok){
            if(!finishMarkupObject())failMarkupObjectRefresh("Object owner release refused; Stop required.");
            return false;
        }
        markupObjectRun_->opened=true;
        if(tx.stage(markupObjectBarrier(),frame,gate,params.getStr("ref"),current.getStr("payload"),*owner,read)!=R::Ok){
            if(!finishMarkupObject())failMarkupObjectRefresh("Object staging cleanup refused; Stop required.");
            return false;
        }
        const std::string id(tx.patchId());
        const auto preview=tx.preview(markupObjectBarrier(),id,frame,read);
        if(preview!=R::Ok) {
            if(tx.phase()==livepatch::Phase::Staged)(void)tx.discard(markupObjectBarrier(),id);
            if(tx.resumeAllowed()&&finishMarkupObject())return false;
            (void)queueMarkupObjectRefresh();
            failMarkupObjectRefresh("Object Preview refused or indeterminate; rollback or Stop required.");return false;
        }
        if(!queueMarkupObjectRefresh()){
            failMarkupObjectRefresh("Object refresh admission refused; rollback or Stop required.");return false;
        }
        return true;
        });
        if(!ran&&markupObjectRun_&&!markupObjectRun_->refreshFailed) {
            if(!finishMarkupObject())failMarkupObjectRefresh("Object native barrier refused; Stop required.");
        }
        return ran;
    }catch(...) {
        // An exception is never evidence that publication did not happen.
        failMarkupObjectRefresh("Object transaction exception; Stop required.");return false;
    }
}
bool StudioGameSurface::markupObjectAccept(const std::string& patchId,const std::string& serial) {
    if(!markupObjectRun_||markupObjectRun_->refreshFailed||markupObjectRun_->closeRequested||
       !markupFrame_||serial!=std::to_string(markupFrame_->key.serial))return false;
    const auto read=[&]()->std::optional<StudioMarkupStateStamp>{
        auto* sim=liveSimulation();
        if(!sim||!host_->studioObjectPatchBarrier())return {};
        return StudioMarkupStateStamp{sim->checksum(),sim->executedCommands().size()};
    };
    return host_->withStudioObjectPatch([&]{
        if(markupObjectRun_->transaction.accept(markupObjectBarrier(),patchId,markupFrame_->key,read)!=livepatch::Result::Ok)return false;
        runtimeDebugEdited_=true;
        if(!finishMarkupObject()){failMarkupObjectRefresh("Accepted Object owner release refused; Stop required.");return false;}
        return true;
    });
}
bool StudioGameSurface::markupObjectRollback(const std::string& patchId) {
    if(!markupObjectRun_)return false;
    const auto read=[&]()->std::optional<StudioMarkupStateStamp>{
        auto* sim=liveSimulation();
        if(!sim||!host_->studioObjectPatchBarrier())return {};
        return StudioMarkupStateStamp{sim->checksum(),sim->executedCommands().size()};
    };
    const bool restored=host_->withStudioObjectPatch([&]{
        if(markupObjectRun_->transaction.rollback(markupObjectBarrier(),patchId,read)!=livepatch::Result::Ok)return false;
        if(!queueMarkupObjectRefresh()){
            failMarkupObjectRefresh("Restored Object frame admission refused; Stop required.");return false;
        }
        return true;
    });
    if(!restored&&markupObjectRun_&&!markupObjectRun_->refreshFailed)markupCaptureError_="Object rollback refused; simulation remains paused.";
    return restored;
}
Json StudioGameSurface::markupObjectStatus() const {
    Json result=Json::object();
    const bool active=bool(markupObjectRun_);
    result.set("active",Json::fromBool(active));
    if(active) {
        const auto& run=*markupObjectRun_;
        const auto& tx=run.transaction;
        const auto phase=tx.phase();
        const char* state=phase==livepatch::Phase::RecoveryRequired?"recovery":
            tx.rollbackRefreshPending()?"restoring":
            phase==livepatch::Phase::Preview?"preview":
            phase==livepatch::Phase::Staged?"staged":"resolving";
        result.set("state",Json::string(state));
        result.set("patchId",Json::string(std::string(tx.patchId())));
        result.set("refreshFailed",Json::fromBool(run.refreshFailed));
        result.set("acceptAvailable",Json::fromBool(phase==livepatch::Phase::Preview&&markupFrame_&&
            !run.refreshFailed&&!run.closeRequested&&!markupVerifiedRefresh_));
        result.set("rollbackAvailable",Json::fromBool(phase==livepatch::Phase::Preview));
    }
    return result;
}
#endif
void StudioGameSurface::scheduleMarkupCapture(int w,int h) {
    if(markupGate_.phase()!=markup::PauseGate::Phase::AwaitFrame||markupReadback_)return;
    const auto* sim=liveSimulation();
    if(markupEpoch_!=runtimeEpoch_||!sim||!host_->canDebug()||!host_->paused()||sim->tick()!=markupTick_)return;
    const markup::FrameKey key{markupEpoch_,device_->frameSerial(),std::uint32_t(w),std::uint32_t(h)};
    if(!StudioMarkupFrame::validKey(key)||!device_->gpuHealthy()) {
#if !defined(NDEBUG)
        if(markupObjectRun_){failMarkupObjectRefresh("Object device cannot capture; rollback or Stop required.");return;}
#endif
        markupCaptureError_="Game device has no eligible tagged capture frame.";
        (void)endMarkupCapture();return;
    }
    auto ticket=captureSlot_.acquire();
    if(!ticket)return; // watchdog handles an unexpectedly occupied device slot
    auto readback=std::make_shared<StudioMarkupReadback>(key,markupTick_);
    markupReadback_=readback;
    device_->captureNextFrameTagged([ticket,readback](std::uint64_t serial,int width,int height,std::vector<std::uint8_t> rgba) {
        StudioCaptureSlot::Complete complete{ticket};
        readback->finish(serial,width,height,std::move(rgba));
    });
}
std::shared_ptr<const world::NaturePresentationFrame> StudioGameSurface::natureFrame(float x,float z,float radius) {
    const auto* sim=canControl()?liveSimulation():nullptr;
    if(!sim||sim->tick()==0)return {};
    if(natureCache_.epoch==runtimeEpoch_&&natureCache_.tick==sim->tick()&&
       natureCache_.x==x&&natureCache_.z==z&&natureCache_.radius==radius){
        if(auto cached=natureCache_.frame.lock())return cached;
    }
    world::NaturePresentationPolicy policy;
    policy.centerX=x;policy.centerZ=z;policy.radiusMeters=radius;policy.maxRegionCells=404;
    policy.maxFlames=0;policy.maxClusters=0;
    auto sample=world::buildNaturePresentation(sim->world(),policy);
    if(!sample.valid)return {};
    auto frame=std::make_shared<const world::NaturePresentationFrame>(std::move(sample));
    natureCache_={runtimeEpoch_,uint64_t(sim->tick()),x,z,radius,frame};
    return frame;
}
Json StudioGameSurface::physisFieldEdit(const editor::Workspace& ws,const Json& request,bool apply) {
    if(apply&&markupActive())throw std::runtime_error("Close MARKUP before editing live fields");
    // Field edits intentionally accept authored changes since launch, on the same map only.
    auto* sim=canControl() && launchedMapCurrent() && launch_.project==ws.project.dir &&
        launch_.sourceMap==ws.map.path ? liveSimulation():nullptr;
    const auto map=apply?ws.map.toJson():Json{};
    return physisFields_.inspectOrApply(sim,runtimeEpoch_,ws.map.revision,request,apply?&map:nullptr);
}
const World* StudioGameSurface::localPhysisWorld() const {
    const auto* sim=canControl()?liveSimulation():nullptr;
    return sim && sim->tick()>0 && sim->world().resourceConst<physis::State>()?&sim->world():nullptr;
}
std::optional<uint64_t> StudioGameSurface::physisTick() const {
    const auto* world=localPhysisWorld();
    const auto* state=world?world->resourceConst<physis::State>():nullptr;
    if (!state) return {};
    return state->tick;
}
Json StudioGameSurface::physisFrame(const Json& params) const {
    const auto* sim = canControl() ? liveSimulation() : nullptr;
    return editor::readPhysisGameFrame(sim && sim->tick()>0 ? &sim->world() : nullptr,params);
}
Json StudioGameSurface::planetForestState(const std::string& focusBody,const std::optional<StudioForestCameraFocus>& camera){
    Simulation* sim=host_&&host_->inMatch()&&host_->canControl()?host_->simulation():nullptr;
    if(sim&&sim->tick()>0)if(const auto* game=sim->module().getIf<const game::GameCore>())
        if(const auto* surface=game->surface(*sim))
            {
                const auto config=game->native().loadedConfiguration("world_processes");
                const auto weather=studioForestWeatherMappings(sim->world(),*surface,config?*config:Json{},game->matchMap());
                return sampleStudioPlanetForest(sim->world(),*surface,sim->tick()-1,128,weather,focusBody,camera);
            }
    Json out=Json::object();out.set("active",Json::fromBool(false));return out;
}
Json StudioGameSurface::worldProcessDiagnostics(int cap,const std::string& focus){
    // Restrict diagnostics to a loaded local match, no remote world inspection.
    Simulation* sim=host_&&host_->inMatch()&&host_->canControl()?host_->simulation():nullptr;
    if(sim)if(const auto* game=sim->module().getIf<const game::GameCore>())
        if(const auto* surface=game->surface(*sim))
            return planet_wp::sample(worldProcessDiagnostics_,sim->world(),*surface,
                std::to_string(runtimeEpoch_),sim->tick(),cap,focus);
    return worldProcessDiagnostics_.sample(sim?&sim->world():nullptr,
        std::to_string(runtimeEpoch_),sim?sim->tick():0,cap,focus);
}
Json StudioGameSurface::staticGeometryReport(const editor::Workspace& ws) const {
    if(launch_.project!=ws.project.dir)return {};
    if(actor_){
        if(launch_.sourceMap!=ws.map.path)return {};
        const auto* scene=actor_->staticGeometry();
        return scene ? render::staticGeometryReport(*scene) : Json{};
    }
    if(ws.map.data.worldSpace || ws.map.data.planet())return {};
    return host_->staticGeometryReport();
}

bool StudioGameSurface::planetMatch() const {
    auto* sim=host_&&host_->inMatch()?host_->simulation():nullptr;
    if(sim)if(const auto* game=sim->module().getIf<const game::GameCore>())
        return game->surface(*sim)!=nullptr;
    return false;
}
bool StudioGameSurface::launchedMapCurrent() const {
    return host_&&launch_.map.has_value()&&host_->currentMapIndex()==launch_.map;
}
bool StudioGameSurface::planetSnapshotCurrent(const Json& snapshot) const {
    return host_&&host_->canControl()&&planetMatch()&&launchedMapCurrent()&&
        snapshot.getBool("active")&&snapshot.getStr("topology")=="planet"&&
        snapshot.getStr("epoch")==std::to_string(runtimeEpoch_);
}
Json StudioGameSurface::ecologyState(const StudioWorldProcessLiveOptions& options,const std::string& focusBody,const std::optional<StudioForestCameraFocus>& camera,Json* forestRender){
    Json previousForestRender;
    if(forestRender){previousForestRender=std::move(*forestRender);*forestRender=Json{};}
    Simulation* sim=host_&&host_->inMatch()?host_->simulation():nullptr;
    Json out=Json::object(),regions=Json::array();
    out.set("active",Json::fromBool(sim!=nullptr));
    if(sim)if(const auto* game=sim->module().getIf<const game::GameCore>())
        if(const auto* surface=game->surface(*sim)){
            // Planar ecology rows cannot be interpreted as spherical positions.
            // No remote world inspection and no sample before the first completed tick.
            out.set("topology",Json::string("planet"));
            out.set("active",Json::fromBool(host_->canControl()));
            out.set("tick",Json::number(int64_t(sim->tick())));
            out.set("epoch",Json::string(std::to_string(runtimeEpoch_)));
            for(const char* key:{"regions","plants","weather","logs","soil"})
                out.set(key,Json::array());
            if(host_->canControl()&&sim->tick()>0){
                const bool ecology=!options.live||options.layer!="off";
                const bool granular=options.granularCellCm>0;
                const bool forestTerrain=options.forest&&!focusBody.empty();
                const size_t layers=size_t(ecology)*2+granular+options.gravity+options.fracture+forestTerrain+
                    options.echo+options.circuit+options.society+options.forest+options.crowd+options.morph+(options.aetherLayer!="off");
                if(layers){
                    PlanetLivePayloadBudget budget(layers);
                    const auto cap=[&](size_t n){return budget.ownerLimit(n);};
                    const auto tick=sim->tick()-1;
                    if(ecology){
                        budget.add(out,"imprint",samplePlanetImprint(sim->world(),*surface,tick,cap(1024)));
                        budget.add(out,"evolve",samplePlanetEvolve(sim->world(),*surface,tick,cap(64)));
                    }
                    if(options.gravity)budget.add(out,"gravity",samplePlanetGravity(sim->world(),*surface,tick));
                    if(options.fracture)budget.add(out,"fracture",samplePlanetFracture(sim->world(),*surface,tick,cap(256),cap(512)));
                    if(options.echo)budget.add(out,"echo",samplePlanetEcho(sim->world(),*surface,tick,cap(256),cap(512),cap(256),cap(256)));
                    if(options.circuit)budget.add(out,"circuit",samplePlanetCircuit(sim->world(),*surface,tick,cap(256),cap(512),cap(128)));
                    if(options.forest){
                        const auto config=game->native().loadedConfiguration("world_processes");
                        const auto weather=studioForestWeatherMappings(sim->world(),*surface,config?*config:Json{},game->matchMap());
                        budget.add(out,"forest",sampleStudioPlanetForest(sim->world(),*surface,tick,cap(kStudioForestDiagnosticLimit),weather,focusBody,camera));
                        // Native Scene only: independent budget, same completed tick and body.
                        if(forestRender&&!focusBody.empty()){
                            const bool sameEpoch=previousForestRender.getStr("epoch")==std::to_string(runtimeEpoch_);
                            *forestRender=sampleStudioPlanetForest(sim->world(),*surface,tick,kStudioForestRenderLimit,weather,focusBody,camera,true,sameEpoch?&previousForestRender:nullptr);
                            forestRender->set("epoch",Json::string(std::to_string(runtimeEpoch_)));
                            // Independent native terrain payload; never forwarded to MCP or browser.
                            if(forestTerrain)forestRender->set("nativeTerrain",sampleStudioPlanetTerrain(*surface,tick,focusBody,384u*1024u,camera,sameEpoch?&previousForestRender["nativeTerrain"]["grid"]:nullptr));
                        }
                        if(forestTerrain)budget.add(out,"forestTerrain",sampleStudioPlanetTerrain(*surface,tick,focusBody,planetLiveShare(kPlanetLivePayloadBytes-kPlanetLiveRootReserve,layers)));
                    }
                    if(options.society)budget.add(out,"society",samplePlanetSociety(sim->world(),*surface,tick,cap(256),cap(512),cap(128)));
                    if(options.crowd){
                        const auto config=game->native().loadedConfiguration("world_processes");
                        budget.add(out,"crowd",samplePlanetCrowd(sim->world(),*surface,tick,config&&config->getBool("crowdGravitySupport"),game,cap(256),cap(512),cap(2048)));
                    }
                    if(options.morph){
                        const auto config=game->native().loadedConfiguration("world_processes");
                        budget.add(out,"morph",samplePlanetMorph(sim->world(),*surface,tick,config&&config->getBool("morphGravity"),cap(256),cap(512)));
                    }
                    if(options.aetherLayer!="off"){
                        auto policy=AetherDiagnosticPolicy::Unknown;
                        if(const auto config=game->native().loadedConfiguration("world_processes"))
                            policy=config->getBool("aetherStratification")?AetherDiagnosticPolicy::Stratified:AetherDiagnosticPolicy::Diffusion;
                        budget.add(out,"aether",samplePlanetAether(sim->world(),*surface,tick,policy,cap(256),cap(512)));
                    }
                    if(granular)budget.add(out,"granular",samplePlanetGranular(sim->world(),*surface,tick,options.granularCellCm,cap(512)));
                    budget.finish(out);
                }
            }
            return out;
        }
    if(sim){
        out.set("tick",Json::number(int64_t(sim->tick())));
        for(const auto& v:evolve::visualRegions(sim->world())){
            Json r=Json::object();
            r.set("id",Json::string(std::to_string(v.bounds.region.packed())));
            r.set("minXcm",Json::number(v.bounds.minXcm));r.set("minZcm",Json::number(v.bounds.minZcm));
            r.set("maxXcm",Json::number(v.bounds.maxXcm));r.set("maxZcm",Json::number(v.bounds.maxZcm));
            r.set("fertility",Json::number(v.fertility));r.set("pollution",Json::number(v.pollution));
            r.set("succession",Json::number(v.succession));r.set("durability",Json::number(v.durability));
            regions.push(std::move(r));
        }
    }
    Json plants=Json::array(),weather=Json::array();
    if(sim){
        const auto& world=sim->world();
        if(const auto* authority=world.resourceConst<terraweave::TerraWeaveAuthorityResource>()){
            const auto* ecology=world.resourceConst<terraweave::ForestEcologyResource>();
            for(const auto& p:authority->rooted){
                if(plants.size()>=4096)break;
                Json row=Json::object();
                row.set("x",Json::number(p.anchor.xCm));row.set("z",Json::number(p.anchor.zCm));
                row.set("fallen",Json::fromBool(p.fallen));
                row.set("ageTicks",Json::string(std::to_string(p.environment.ageTicks)));
                row.set("matureTicks",Json::string(std::to_string(p.environment.matureTicks)));
                row.set("mature",Json::fromBool(p.environment.ageTicks>=p.environment.matureTicks));
                row.set("id",Json::string(std::to_string(p.anchor.speciesId)+":"+std::to_string(p.anchor.plantKey)));
                if(ecology){
                    const terraweave::AnchoredPlantId id{p.anchor.speciesId,p.anchor.plantKey};
                    const auto it=std::lower_bound(ecology->plants.begin(),ecology->plants.end(),id,
                        [](const auto& a,const auto& b){return a.id<b;});
                    if(it!=ecology->plants.end()&&it->id==id){
                        row.set("dead",Json::fromBool(it->dead));
                        row.set("recruited",Json::fromBool(it->recruited));
                        row.set("shadeStress",Json::string(std::to_string(it->shadeStressTicks)));
                        row.set("floodStress",Json::string(std::to_string(it->floodStressTicks)));
                        row.set("droughtStress",Json::string(std::to_string(it->droughtStressTicks)));
                    }
                }
                plants.push(std::move(row));
            }
            out.set("plantCount",Json::number(int64_t(authority->rooted.size())));
        }
        if(const auto* state=world.resourceConst<physis::State>()){
            for(int z=0;z<state->settings.height&&weather.size()<4096;++z)
                for(int x=0;x<state->settings.width&&weather.size()<4096;++x){
                    physis::Sample sample;
                    const int gx=x+state->settings.originX,gz=z+state->settings.originZ;
                    if(!physis::sample(world,gx,gz,sample))continue;
                    const int64_t size=int64_t(state->settings.cellSizeMeters)*100;
                    Json row=Json::object();
                    row.set("x",Json::number(gx*size));row.set("z",Json::number(gz*size));
                    row.set("size",Json::number(size));
                    row.set("rain",Json::number(sample.atmosphere.rain.toDouble(),3));
                    row.set("temperature",Json::number(sample.atmosphere.temperature.toDouble(),2));
                    row.set("wetness",Json::number(sample.surface.wetness.toDouble(),3));
                    weather.push(std::move(row));
                }
        }
    }
    Json logs=Json::array(),soil=Json::array();
    if(sim)if(const auto* d=sim->world().resourceConst<terraweave::ForestDeadwoodResource>()){
        for(const auto& log:d->logs){
            if(logs.size()>=4096)break;
            if(!log.remainingUnits)continue;
            Json row=Json::object();
            row.set("x",Json::number(log.xCm));row.set("z",Json::number(log.zCm));
            row.set("ratio",Json::number(log.initialUnits?double(log.remainingUnits)/double(log.initialUnits):0.,4));
            logs.push(std::move(row));
        }
        for(const auto& cell:d->soil){
            if(soil.size()>=4096)break;
            Json row=Json::object();
            row.set("x",Json::number(cell.x*terraweave::ForestDeadwoodResource::kNutrientCellCm));
            row.set("z",Json::number(cell.z*terraweave::ForestDeadwoodResource::kNutrientCellCm));
            row.set("units",Json::string(std::to_string(cell.availableUnits)));
            soil.push(std::move(row));
        }
        out.set("absorbedUnits",Json::string(std::to_string(d->totalAbsorbedUnits)));
        out.set("respiredUnits",Json::string(std::to_string(d->totalRespiredUnits)));
    }
    out.set("logs",std::move(logs));out.set("soil",std::move(soil));
    out.set("plants",std::move(plants));out.set("weather",std::move(weather));
    out.set("regions",std::move(regions));return out;
}
std::function<Json(uint64_t)> StudioGameSurface::buildingGraphReader(){
    auto* sim=liveSimulation();
    return sim?sim->openDiagnosticSource("building.graph"):std::function<Json(uint64_t)>{};
}
std::function<Json(uint64_t)> StudioGameSurface::buildingModuleReader(){
    auto* sim=liveSimulation();
    return sim?sim->openDiagnosticSource("building.modules"):std::function<Json(uint64_t)>{};
}
bool StudioGameSurface::canReview(const editor::Workspace& ws) const {
    if(markupActive()||!studioPlaySourceMatches(launch_,ws))return false;
    if(actor_)return launch_.actorSession && actor_->paused() && ws.map.data.worldSpace &&
        actor_->localPlayerSlot()!=0 && actor_->localPlayerSlot()<=ws.map.data.extra["spawns"].size();
    return host_->canStep() && host_->currentMapIndex()==launch_.map;
}
Json StudioGameSurface::mapEntityStates() {
    Simulation* sim=liveSimulation();
    if(actor_) {
        const unsigned slot=actor_->localPlayerSlot();
        if(!sim || !actor_->paused() || !slot || slot>200)
            throw std::runtime_error("Pause a local actor session with a connected player");
        const auto& authority=actor::host(std::as_const(*sim));
        const auto player=authority.snapshot(*sim,uint8_t(slot));
        if(player.health<=0 || player.downed || player.vehicle || !player.grounded ||
           player.climbing || player.crouched || player.prone)
            throw std::runtime_error("Stand upright on the ground outside a vehicle before capturing a spawn");
        Json xyz=Json::array();
        for(auto value:{player.pos.x,player.pos.y,player.pos.z}) {
            if(fxAbs(value)>authority.config().worldLimit)
                throw std::runtime_error("Player is outside the map limits");
            xyz.push(Json::number(value));
        }
        Json spawn=Json::object();
        spawn.set("slot",Json::number(int64_t(slot)));
        spawn.set("position",std::move(xyz));
        spawn.set("life",Json::number(int64_t(player.life)));
        Json result=Json::object();
        result.set("spawn",std::move(spawn));
        result.set("entities",Json::array());
        result.set("tick",Json::number(int64_t(sim->tick())));
        return result;
    }
    auto* mod=sim?sim->module().getIf<game::GameCore>():nullptr;
    if(!mod)throw std::runtime_error("No game with map entities is running");
    auto& w=sim->world();
    Json out=Json::array();
    const auto& placed=game::mapPlaced(sim->world());
    for(size_t i=0;i<placed.size();++i){
        const Entity e=placed[i];
        if(!e.valid())continue;   // static collider: not a live entity
        Json o=Json::object();
        o.set("index",Json::number(int64_t(i)));
        if(!w.alive(e)){o.set("removed",Json::fromBool(true));out.push(std::move(o));continue;}
        if(const auto* u=w.tryGet<game::Unit>(e))o.set("type",Json::string(mod->rules().types[u->type].id));
        if(const auto* t=w.tryGet<Transform>(e)){o.set("x",Json::number(t->pos.x.toDouble(),3));o.set("z",Json::number(t->pos.z.toDouble(),3));}
        if(const auto* rs=w.tryGet<game::ResourceStock>(e);rs&&!rs->infinite){
            o.set("amount",Json::number(rs->amount.toDouble(),2));
            if(const auto* u=w.tryGet<game::Unit>(e))o.set("defaultAmount",Json::number(mod->rules().types[u->type].resourceAmount.toDouble(),2));
        }
        out.push(std::move(o));
    }
    Json r=Json::object();r.set("entities",std::move(out));r.set("tick",Json::number(int64_t(sim->tick())));
    return r;
}
// Explicit operator snapshot, not a per-frame scan or a durable-save claim.
Json StudioGameSurface::regions() const {
    const Simulation* sim=liveSimulation();
    Json out=Json::object();
    const auto* ledger=sim?sim->world().resourceConst<world::RegionEntityLedger>():nullptr;
    if(ledger) {
        out=world::ledgerStatus(*ledger,sim->world());
        if(out.has("error"))throw std::runtime_error(out.getStr("error"));
        out.set("durabilityKnown",Json::fromBool(false));
        out.set("simulationLod",world::simulationLodDiagnosticsJson(sim->world().resourceConst<world::SimulationLodDiagnostics>()));
    }else{
        out.set("reason",Json::string(sim?"Region ownership is not enabled in this match":"No local match is running"));
    }
    out.set("active",Json::fromBool(sim!=nullptr));
    out.set("available",Json::fromBool(ledger!=nullptr));
    out.set("epoch",Json::string(std::to_string(runtimeEpoch_)));
    out.set("tick",Json::number(int64_t(sim?sim->tick():0)));
    return out;
}
Json StudioGameSurface::aiDataset(const std::string& epoch,uint32_t expectedTick) const {
    // Match scope and exact completed-tick barrier; no remote/replay/actor
    // host data and no capture from a manually edited debugging session.
    if(actor_||!host_->canDebug()||!canStep()||runtimeDebugEdited_)
        throw std::runtime_error("Export requires an unedited paused local non-replay match");
    const auto* sim=liveSimulation();
    if(!sim||epoch!=std::to_string(runtimeEpoch_)||expectedTick!=sim->tick())
        throw std::runtime_error("AI dataset session or tick changed; refresh after pausing");
    auto out=lib::exportAiTrainingCapture(*sim);
    out.set("epoch",Json::string(epoch));return out;
}
Json StudioGameSurface::computeProfile(const std::string& action,const std::string& twin,const std::string& mode,uint32_t frames) {
    compute::ComputeRuntime* rt=host_?host_->computeRuntime():nullptr;
    if(action!="status"){
        if(!rt||!canControl())throw std::runtime_error("Compute profiling requires a controllable local match");
        compute::applyComputeAction(*rt,action,twin,mode,frames);
    }
    Json out=compute::computeReportJson(rt);
    out.set("epoch",Json::string(std::to_string(runtimeEpoch_)));
    out.set("controllable",Json::fromBool(rt&&canControl()));
    if(!rt)out.set("reason",Json::string(host_&&host_->active()?"The match has not started yet":"Start a local match"));
    return out;
}

Json StudioGameSurface::profile(const std::string& action,uint32_t steps) {
    Json out=Json::object();
    out.set("epoch",Json::string(std::to_string(runtimeEpoch_)));
    auto* sim=canControl()?liveSimulation():nullptr;
    out.set("available",Json::fromBool(sim!=nullptr));
    if(!sim){
        if(action!="status")throw std::runtime_error("Profiling requires a controllable local match");
        out.set("reason",Json::string("Start a controllable local match"));return out;
    }
    if(action=="start"){
        const auto clock=[]()->int64_t{return std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();};
        if(!sim->beginProfileWindow(clock,steps))throw std::runtime_error("Profiler is busy or capture size invalid");
    }else if(action=="stop")sim->endProfileWindow();
    out.set("active",Json::fromBool(sim->profileWindowActive()));
    out.set("target",Json::number(int64_t(sim->profileWindowTarget())));
    out.set("tick",Json::number(int64_t(sim->tick())));
    out.set("tickRate",Json::number(int64_t(sim->tickRate())));
    out.set("paused",Json::fromBool(paused()));
    Json history=Json::array(),rows=Json::array();
    double totalMs=0,systemsMs=0;
    for(const auto ns:sim->profileStepTimes()){
        const double ms=double(ns)/1000000.0;history.push(Json::number(ms,6));totalMs+=ms;
    }
    // Return the first 256 systems in schedule order. Sum covers all registered systems.
    const auto count=sim->profileWindowTarget()?sim->systemCount():size_t(0);
    for(size_t i=0;i<count;++i){
        const double ms=double(sim->systemTime(i))/1000000.0;systemsMs+=ms;
        if(i>=256)continue;
        Json row=Json::object();row.set("index",Json::number(int64_t(i)));
        row.set("name",Json::string(sim->systemName(i)));row.set("totalMs",Json::number(ms,6));
        // ECS-only rule: declared access (SystemAccess) or debt. Counts only; type names stay in tools.
        const auto& access=sim->systemAccess(i);
        row.set("declared",Json::fromBool(sim->systemDeclared(i)));
        row.set("stage",Json::string(access.stageName));
        row.set("reads",Json::number(int64_t(access.reads.size()+access.resourceReads.size())));
        row.set("writes",Json::number(int64_t(access.writes.size()+access.resourceWrites.size())));
        row.set("structural",Json::fromBool(access.structural));
        rows.push(std::move(row));
    }
    out.set("historyMs",std::move(history));out.set("rows",std::move(rows));
    out.set("declaredSystems",Json::number(int64_t(sim->declaredSystemCount())));
    out.set("systemCount",Json::number(int64_t(count)));
    out.set("totalMs",Json::number(totalMs,6));out.set("systemsMs",Json::number(systemsMs,6));
    return out;
}
Json StudioGameSurface::entities(int offset,int limit,const std::string& query,const StudioRuntimeInspect::GroupQuery& group) {
    return inspector_.entities(liveSimulation(),std::to_string(runtimeEpoch_),offset,limit,query,group,setupRefs_);
}
std::optional<render::float3> StudioGameSurface::selectedEntityPosition() const {
    auto* sim=liveSimulation();
    if(!sim)return {};
    const auto ref=inspector_.selectedRef(sim,std::to_string(runtimeEpoch_));
    if(ref.empty())return {};
    const auto entity=editor::worldEntity(std::stoull(ref));
    const auto position=actor::ActorHost::regionPositionReader()(sim->world(),entity);
    if(!position)return {};
    return render::float3{float(position->x.toDouble()),float(position->y.toDouble()),float(position->z.toDouble())};
}
size_t StudioGameSurface::selectEntities(const Json& docs,const Json& refs,const std::string& epoch) {
    auto* sim=liveSimulation();
    auto* mod=sim?sim->module().getIf<game::GameCore>():nullptr;
    if(!mod)throw std::runtime_error("No inspectable game is running");
    std::vector<std::string> selection;
    for(const auto& value:docs.items()){
        const double index=value.toDouble(-1);
        if(!value.isNumber() || !(index>=0 && index<game::mapPlaced(sim->world()).size() && std::floor(index)==index))
            throw std::runtime_error("Unknown live map entity index");
        selection.push_back(std::to_string(editor::worldRef(game::mapPlaced(sim->world())[size_t(index)])));
    }
    for(const auto& value:refs.items()){
        if(value.isString())selection.push_back(value.str());
        else if(value.isNumber() && value.toDouble()>0 && value.toDouble()<=9007199254740991.0 && std::floor(value.toDouble())==value.toDouble())
            selection.push_back(std::to_string(value.integer()));
        else throw std::runtime_error("Expected an exact world reference");
    }
    return inspector_.selectMany(sim,std::to_string(runtimeEpoch_),epoch,selection);
}
void StudioGameSurface::selectEntity(const std::string& epoch,const std::string& ref,const std::string& mode) {
    auto* sim = liveSimulation();
    const auto currentEpoch = std::to_string(runtimeEpoch_);
    if (mode == "replace") {
        inspector_.select(sim,currentEpoch,epoch,ref);
        return;
    }
    if (mode != "add" && mode != "toggle") throw std::runtime_error("Invalid selection mode");
    auto refs = inspector_.selectedRefs(sim,currentEpoch);
    const auto found = std::find(refs.begin(),refs.end(),ref);
    if (found == refs.end()) refs.push_back(ref);
    else if (mode == "toggle") refs.erase(found);
    inspector_.selectMany(sim,currentEpoch,epoch,refs);
}
Json StudioGameSurface::queryWorld(const editor::Workspace& ws,const Json& params,bool list) {
    auto* sim=liveSimulation();
    auto* module=sim?sim->module().getIf<game::GameCore>():nullptr;
    if(!module)throw std::runtime_error("No inspectable game is running");
    std::vector<uint64_t> links;
    for(auto e:game::mapPlaced(sim->world()))links.push_back(e.valid()?editor::worldRef(e):0);
    editor::WorldModel world;
    const auto config=studioHierarchyConfig(ws.project.manifest);
    editor::readWorld(*sim,*module,config,links,setupRefs_,&ws.map.data,world,{false});
    if(list){
        if(auto* scripts=module->scripts()){
            std::string blob;
            for(auto& row:world.rows)
                if(scripts->peekData(*sim,row.e,blob))editor::setWorldRowData(config,blob,row);
        }
        return editor::listWorldRows(world,module->rules(),&ws.map.data,params,"play");
    }
    return editor::inspectWorldRow(*sim,*module,world,ws.project.rulesJson,&ws.map.data,params);
}
Json StudioGameSurface::inspect(const std::string& epoch,const std::string& ref,const std::string& traceAction,const Json& breakpoint) {
    auto* sim=liveSimulation();
    Json out=inspector_.inspect(sim,std::to_string(runtimeEpoch_),epoch,ref);
    if(!traceAction.empty()){
        if(markupActive()&&traceAction!="status")throw std::runtime_error("Close MARKUP before changing AI trace state");
        if(traceAction!="start"&&traceAction!="status"&&traceAction!="stop"&&traceAction!="break"&&
           traceAction!="continue"&&traceAction!="step")
            throw std::runtime_error("Invalid AI trace action");
        if((traceAction=="break")!=!breakpoint.isNull())throw std::runtime_error("AI breakpoint fields require break action");
        const bool localDebug=!actor_&&host_->canDebug();
        Json trace=Json::object();
        trace.set("available",Json::fromBool(false));
        trace.set("status",Json::string("unavailable"));
        if(canControl()&&sim){
            const auto entity=editor::worldEntity(std::stoull(out.getStr("ref")));
            if(aiTraceEpoch_!=epoch){aiTraceReader_={};aiTraceRef_.clear();aiTraceEpoch_.clear();}
            if(traceAction=="start"||traceAction=="break"){
                if(traceAction=="break"&&!localDebug)throw std::runtime_error("AI breakpoints require a controllable local non-replay match");
                if(traceAction=="break"){
                    const auto* input=sim->world().tryGetConst<lib::AiPlanningInputComponent>(entity);
                    if(!input||!breakpoint["definition"].isNumber()||breakpoint["definition"].toDouble()!=input->definition)
                        throw std::runtime_error("AI breakpoint definition differs from current entity");
                }
                auto next=sim->openDiagnosticSource("ai.planning.trace",breakpoint);
                if(!next)throw std::runtime_error("AI planning trace is not installed in this runtime");
                aiTraceReader_=std::move(next);aiTraceRef_=ref;aiTraceEpoch_=epoch;
            }else if(traceAction=="stop"&&aiTraceRef_==ref){
                aiTraceReader_={};aiTraceRef_.clear();aiTraceEpoch_.clear();
            }
            if(aiTraceReader_&&aiTraceRef_==ref)trace=aiTraceReader_(entity.packed());
            else {trace.set("status",Json::string("idle"));}
            const bool stoppedAtHit=localDebug&&canStep()&&trace["breakpoint"].getBool("hit")&&
                sim->tick()>0&&trace["tick"].isNumber()&&trace["tick"].toDouble()==sim->tick()-1;
            if(traceAction=="continue"||traceAction=="step"){
                if(!localDebug||!stoppedAtHit)throw std::runtime_error("AI breakpoint is not the current paused tick");
                control(traceAction=="continue"?"resume":"step");
            }
            trace.set("breakpointSupported",Json::fromBool(localDebug));
            trace.set("breakpointPaused",Json::fromBool(stoppedAtHit&&traceAction!="continue"&&traceAction!="step"));
        }else if(traceAction!="status")throw std::runtime_error("AI trace requires a controllable local match");
        out.set("aiTrace",std::move(trace));
    }
    out.set("runtimeDebugEdited",Json::fromBool(runtimeDebugEdited_));
    out.set("runtimeEditAvailable",Json::fromBool(canStep()));
    if(canStep()&&sim){
        const auto entity=editor::worldEntity(std::stoull(out.getStr("ref")));
        out.set("runtimeFields",StudioRuntimeEdit::describe(*sim,entity));
    }
    return out;
}
Json StudioGameSurface::editRuntime(const Json& params){
    // canStep means an editor-paused, controllable local match, not a game menu/network mirror.
    if(!canStep()||!liveSimulation())throw std::runtime_error("Pause the local match in Studio before editing");
    auto* sim=liveSimulation();
    if(!sim||params.getStr("epoch")!=std::to_string(runtimeEpoch_))throw std::runtime_error("Runtime session changed");
    const auto ref=params.getStr("ref");uint64_t packed=0;
    if(ref.empty()||ref.size()>20)throw std::runtime_error("Invalid runtime reference");
    const auto parsed=std::from_chars(ref.data(),ref.data()+ref.size(),packed);
    if(parsed.ec!=std::errc{}||parsed.ptr!=ref.data()+ref.size()||!packed)throw std::runtime_error("Invalid runtime reference");
    const auto tick=params["expectedTick"].toDouble();
    if(!params["expectedTick"].isNumber()||!(tick>=0&&tick<=4294967295.0)||double(uint32_t(tick))!=tick)
        throw std::runtime_error("Invalid expected tick");
    if(!params["field"].isString()||!params["expectedRaw"].isString()||!params["value"].isString())
        throw std::runtime_error("Invalid runtime edit parameters");
    const auto changed=StudioRuntimeEdit::apply(*sim,editor::worldEntity(packed),uint32_t(tick),
        params.getStr("field"),params.getStr("expectedRaw"),params.getStr("value"));
    runtimeDebugEdited_=true;
    Json out=Json::object();out.set("field",changed);out.set("runtimeDebugEdited",Json::fromBool(true));return out;
}
Json StudioGameSurface::animationRuntimeStatus() const {
    const auto* scripts=host_ && !actor_ && host_->inMatch()?host_->viewScripts():nullptr;
    return game::animationRuntimeStatus(scripts?scripts->entityFx().get():nullptr);
}

Json StudioGameSurface::scriptLog(bool errorsOnly) const {
    Json rows = Json::array();
    auto* sim = liveSimulation();
    if (!sim) return rows;
    const auto* game = sim->module().getIf<const game::GameCore>();
    const auto* scripts = game ? game->scripts() : nullptr;
    const auto* view = actor_ ? nullptr : host_->viewScripts();
    struct Message { const game::ScriptLogEntry* entry; const char* source; };
    std::vector<Message> messages;
    const auto collect = [&](const auto* vm, const char* source) {
        if (!vm) return;
        for (const auto& entry : vm->log())
            if (!errorsOnly || entry.error) messages.push_back({&entry,source});
    };
    if (!errorsOnly || (scripts && scripts->errorCount())) collect(scripts,"simulation");
    collect(view,"view");
    std::stable_sort(messages.begin(),messages.end(),[](const Message& a,const Message& b) {
        return a.entry->tick < b.entry->tick;
    });
    for (const auto& [entry,source] : messages) {
        Json row = Json::object();
        row.set("tick", Json::number(int64_t(entry->tick)));
        row.set("text", Json::string(entry->text));
        row.set("error", Json::fromBool(entry->error));
        row.set("source", Json::string(source));
        rows.push(std::move(row));
    }
    return rows;
}
static Json playerCounts(Simulation& sim, const auto& rules, bool history) {
    std::array<int,256> units{},structures{};
    sim.world().each<game::Unit,Owner>([&](Entity,game::Unit& unit,Owner& owner){
        (rules.types[unit.type].structure?structures:units)[owner.player]++;
    });
    Json players=Json::array();
    for (const auto& player:sim.players()) {
        Json row=Json::object(),resources=Json::object();
        if (history) row.set("slot",Json::number(int64_t(player.slot)));
        row.set("name",Json::string(player.name));
        row.set("alive",Json::fromBool(player.alive));
        row.set("units",Json::number(int64_t(units[player.slot])));
        row.set("structures",Json::number(int64_t(structures[player.slot])));
        const auto& stock=game::sideEconomy(std::as_const(sim.world()),player.slot).stock;
        for (size_t i=0;i<rules.resources.size();++i)
            resources.set(rules.resources[i].id,history ? Json::number(stock[i].toDouble(),6) : Json::number(stock[i].toInt()));
        row.set("resources",std::move(resources));
        players.push(std::move(row));
    }
    return players;
}

void StudioGameSurface::samplePlayers() {
    if (playerSampleEpoch_ != runtimeEpoch_) {
        playerSamples_.clear();
        playerSampleEpoch_ = runtimeEpoch_;
    }
    auto* sim = liveSimulation();
    if (!sim || !canControl()) return;
    const uint64_t tick = sim->tick();
    if (!playerSamples_.empty() && tick < playerSamples_.back().tick) playerSamples_.clear();
    if (!playerSamples_.empty() && tick - playerSamples_.back().tick < sim->tickRate()) return;
    const auto* module = sim->module().getIf<const game::GameCore>();
    const auto* state = sim->world().resourceConst<game::GameState>();
    if (!module || !state) return;
    playerSamples_.push_back({tick, playerCounts(*sim,module->rules(),true)});
    if (playerSamples_.size() > 3600) playerSamples_.pop_front();
}

Json StudioGameSurface::playerHistory(int64_t afterTick, const std::string& epoch) const {
    Json out = Json::object(), samples = Json::array();
    out.set("epoch",Json::string(std::to_string(runtimeEpoch_)));
    const auto* sim = liveSimulation();
    if (sim && canControl() && playerSampleEpoch_ == runtimeEpoch_) {
        if (!actor_) out.set("assetResidency", host_->assetResidencyReport());
        const auto pool = render::geometryPoolStats(*device_);
        Json geometry = Json::object();
        geometry.set("allocatedBytes", Json::number(int64_t(pool.allocatedBytes)));
        geometry.set("occupiedBytes", Json::number(int64_t(pool.occupiedBytes)));
        geometry.set("pages", Json::number(int64_t(pool.pages)));
        geometry.set("models", Json::number(int64_t(pool.liveModels)));
        out.set("geometryPool", std::move(geometry));
        out.set("tickRate",Json::number(int64_t(sim->tickRate())));
        out.set("units",Json::number(int64_t(sim->world().countExisting<game::Unit>())));
        out.set("projectiles",Json::number(int64_t(sim->world().countExisting<game::Projectile>())));
        if (epoch != std::to_string(runtimeEpoch_)) afterTick = -1;
        if (afterTick < 0) {
            if (const auto* module = sim->module().getIf<const game::GameCore>()) {
                Json labels = Json::object();
                for (const auto& resource : module->rules().resources)
                    labels.set(resource.id, Json::string(resource.name));
                out.set("resourceNames",std::move(labels));
            }
        }
        for (const auto& sample : playerSamples_) {
            if (int64_t(sample.tick) <= afterTick) continue;
            Json row = Json::object();
            row.set("tick",Json::number(int64_t(sample.tick)));
            row.set("players",sample.players);
            samples.push(std::move(row));
        }
    }
    out.set("samples",std::move(samples));
    return out;
}

Json StudioGameSurface::playStatus() const {
    Json out=Json::object();
    auto* sim=liveSimulation();
    const bool client=(actor_ || host_->active()) && !launch_.map.has_value();
    out.set("playing",Json::fromBool(!client && sim));
    if (client) {
        out.set("client",Json::fromBool(true));
        out.set("loading",Json::fromBool(host_->loading()));
        out.set("inMatch",Json::fromBool(sim!=nullptr));
    }
    if (!sim) return out;
    out.set("seconds",Json::number(double(sim->tick())/sim->tickRate(),1));
    out.set("result",Json::number(int64_t(sim->result())));
    const auto* module=sim->module().getIf<const game::GameCore>();
    if (client || !module) return out;
    const auto& rules=module->rules();
    const auto* state=sim->world().resourceConst<game::GameState>();
    if (!state) return out;
    out.set("players",playerCounts(*sim,rules,false));
    if (auto* scripts=module->scripts()) {
        Json errors=Json::array();
        for (const auto& entry:scripts->log()) if (entry.error)
            errors.push(Json::string("t="+std::to_string(entry.tick)+" "+entry.text));
        out.set("scriptErrors",std::move(errors));
    }
    return out;
}
Json StudioGameSurface::state(bool includeScriptErrors) const {
    Json out=Json::object();out.set("device",profile_.json());
    out.set("active",Json::fromBool(actor_ || host_->active()));
    out.set("epoch",Json::string(std::to_string(runtimeEpoch_)));
    out.set("paused",Json::fromBool(paused()));
    out.set("runtimeDebugEdited",Json::fromBool(runtimeDebugEdited_));
    out.set("markupActive",Json::fromBool(markupActive()));
    out.set("canControl",Json::fromBool(canControl()));
    if (!actor_ && host_->canControl()) out.set("simulationSpeed",Json::number(host_->simulationSpeed()));
    out.set("canStep",Json::fromBool(canStep()));
    out.set("loading",Json::fromBool(!actor_ && host_->loading()));
    out.set("progress",Json::number(actor_?1.0:double(host_->progress())));
    out.set("inMatch",Json::fromBool(liveSimulation()!=nullptr));
    out.set("error",Json::string(error_));
    auto* sim=liveSimulation();
    if (sim && launch_.localSeat) {
        if (const auto* player=*launch_.localSeat ? sim->player(*launch_.localSeat) : nullptr)
            out.set("roleLabel",Json::string(player->name));
        else out.set("roleLabel",Json::string("Bots vs bots"));
    }
    out.set("tick",Json::number(int64_t(sim?sim->tick():0)));
    const auto selected=inspector_.selectedRefs(sim,std::to_string(runtimeEpoch_));
    if(!selected.empty()){
        out.set("selectedLiveRef",Json::string(selected.front()));
        Json refs=Json::array();
        Json names=Json::object();
        for(const auto& ref:selected){
            refs.push(Json::string(ref));
            if(selected.size()>1){
                const auto name=editor::runtimeEntityName(sim->world(),editor::worldEntity(std::stoull(ref)));
                if(!name.empty())names.set(ref,Json::string(name));
            }
        }
        if(names.size())out.set("selectedLiveNames",std::move(names));
        out.set("selectedLiveRefs",std::move(refs));
    }
    if (includeScriptErrors) out.set("scriptErrors", scriptLog(true));
    return out;
}
// ---------------------------------------------------------------- agent tools (formerly ImGui editor)
namespace {
uint64_t packedEntity(const std::string& id){
    uint64_t key=0;const auto parsed=std::from_chars(id.data(),id.data()+id.size(),key);
    if(id.empty()||parsed.ec!=std::errc{}||parsed.ptr!=id.data()+id.size())
        throw std::invalid_argument("entity must be an exact decimal packed ID string");
    return key;
}
}
Json StudioGameSurface::playUnits(const Json& params){
    auto* sim=liveSimulation();
    if(actor_||!sim)throw std::runtime_error("no play-test running (play_start)");
    editor::SimRefs refs{*sim,sim->module().as<game::GameCore>(),playIds_};
    auto result=editor::playUnitsJson(refs,params);
    result.set("epoch",Json::string(std::to_string(runtimeEpoch_)));
    return result;
}
Json StudioGameSurface::playCommand(const Json& params){
    auto* sim=liveSimulation();
    if(actor_||!sim)throw std::runtime_error("no play-test running (play_start)");
    if(!host_->canControl())throw std::runtime_error("play_command requires a controllable local match");
    editor::SimRefs refs{*sim,sim->module().as<game::GameCore>(),playIds_};
    const uint8_t human=host_->humanSlot();
    const auto command=editor::commandFromJson(refs,params,human>0?human:uint8_t(1));
    if(!host_->submitCommand(command))throw std::runtime_error("play_command requires a controllable local match");
    Json r=Json::object();
    r.set("ok",Json::fromBool(true));
    r.set("summary",Json::string("Command "+params.getStr("command")+" from player "+std::to_string(command.player)));
    r.set("player",Json::number(int64_t(command.player)));
    r.set("tick",Json::number(int64_t(sim->tick())));
    r.set("units",Json::number(int64_t(command.units.size())));
    return r;
}
Json StudioGameSurface::regionOwnershipDiagnostics() const {
    const Simulation* sim=liveSimulation();
    auto r=editor::regionOwnershipJson(sim?&sim->world():nullptr);
    r.set("epoch",Json::string(std::to_string(runtimeEpoch_)));
    r.set("tick",Json::number(int64_t(sim?sim->tick():0)));
    return r;
}
Json StudioGameSurface::graphOwnerSnapshot(const Json& params){
    const auto domain=params.getStr("domain");
    Json r=Json::object();
    r.set("domain",Json::string(domain));r.set("scope",Json::string("studio-game-presentation"));
    r.set("gpuTimingAvailable",Json::fromBool(false));
    if(domain=="motionweave"){
        const auto key=packedEntity(params.getStr("entity"));
        auto* sim=liveSimulation();
        if(actor_||!sim||!sim->world().alive(Entity::fromPacked(key))){
            r.set("available",Json::fromBool(false));
            r.set("reason",Json::string("No running play-test or entity generation is no longer alive"));
            return r;
        }
        auto snapshot=host_->animationGraphSnapshot(key,runtimeEpoch_,params.getBool("captureHistory")?&graphHistory_:nullptr);
        snapshot.set("domain",Json::string(domain));snapshot.set("gpuTimingAvailable",Json::fromBool(false));
        return snapshot;
    }
    if(domain!="spectrafx")throw std::invalid_argument("unsupported live domain");
    if(actor_||!host_->inMatch()){
        r.set("available",Json::fromBool(false));r.set("reason",Json::string("No running play-test"));return r;
    }
    auto stats=host_->particleStats();
    for(const auto& key:{"particles","instances","dropped","culled","drawCalls"})r.set(key,stats[key]);
    r.set("available",Json::fromBool(true));r.set("scope",Json::string("studio-game-particle-system"));
    r.set("note",Json::string("Aggregate owner counters of the Game window match, not per-graph or per-entity."));
    return r;
}
Json StudioGameSurface::graphOwnerProfile(const Json& params){
    const auto action=params.getStr("action");
    if(action!="enable"&&action!="read"&&action!="reset"&&action!="disable")throw std::invalid_argument("unknown profile action");
    const auto key=packedEntity(params.getStr("entity"));
    auto* sim=liveSimulation();
    if(actor_||!sim||!sim->world().alive(Entity::fromPacked(key))){
        Json r=Json::object();r.set("available",Json::fromBool(false));r.set("reason",Json::string("Live entity unavailable"));return r;
    }
    return host_->animationGraphProfile(key,runtimeEpoch_,action);
}
Json StudioGameSurface::graphWatchSample(const std::string& domain,const std::string& entity){
    Json r=Json::object();r.set("available",Json::fromBool(false));
    auto* sim=liveSimulation();
    if(domain!="motionweave"||actor_||!sim)return r;
    uint64_t key=0;const auto parsed=std::from_chars(entity.data(),entity.data()+entity.size(),key);
    if(entity.empty()||parsed.ec!=std::errc{}||parsed.ptr!=entity.data()+entity.size()||!sim->world().alive(Entity::fromPacked(key)))return r;
    return host_->animationGraphSnapshot(key,runtimeEpoch_,nullptr);
}
void StudioGameSurface::captureGraphWatch() noexcept {
    if(!graphWatch_.running())return;
    try{
        if(!liveSimulation()){graphWatch_.stop("play-ended");return;}
        graphWatch_.capture(graphWatchSample(graphWatch_.domain(),graphWatch_.entity()));
    }catch(...){graphWatch_.stop("capture-failed");}
}
Json StudioGameSurface::graphOwnerWatch(const Json& params){
    const auto action=params.getStr("action");
    if(action=="start"){
        const auto domain=params.getStr("domain"),entity=params.getStr("entity");
        if(domain=="spectrafx")throw std::invalid_argument("Studio publishes no shared SpectraFX preview instance; watch a motionweave entity");
        graphWatch_.start(domain,entity,graphWatchSample(domain,entity));
    }else if(action=="stop")graphWatch_.stop();
    else if(action!="status")throw std::invalid_argument("unknown watch action");
    return graphWatch_.status();
}
Json StudioGameSurface::graphGpuProfile(const Json& params,const std::string& project){
    const auto action=params.getStr("action");
    if(!device_||project.empty()){
        Json r=Json::object();r.set("available",Json::fromBool(false));r.set("reason",Json::string("Studio Game window graphics owner unavailable"));return r;
    }
    graphGpuProfile_.checkProject(project);
    if(action=="start")graphGpuProfile_.start(device_->info(),project,params.getBool("textureGroupDetail"));
    else if(action=="stop")graphGpuProfile_.stop();
    else if(action!="read")throw std::invalid_argument("unknown GPU profile action");
    auto report=graphGpuProfile_.report();
    report.set("scope",Json::string("studio-game-window"));
    return report;
}
}

