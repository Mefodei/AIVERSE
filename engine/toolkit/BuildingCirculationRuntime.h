#pragma once
// Game-independent room routing and authoritative integer-time lift state.
// Consumes BuildingStructureGraph room/connection/socket data; does NOT own
// gameplay ECS, PHYSIS, NavMesh GPU state, or platform collider handles.
// Publish output transitions on the existing physics/navigation owner phase.
#include "BuildingStructureGraph.h"
#include "engine/core/ECS.h"
#include <stdexcept>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <map>
#include <optional>
#include <queue>
#include <string>
#include <utility>
#include <vector>

namespace aiverse::lib::systems {

enum class BuildingRouteAction : uint8_t {
    WalkThrough, ClimbStairs, RequestLift
};
struct BuildingRouteStep {
    std::string edgeId,fromRoom,toRoom;
    BuildingRouteAction action=BuildingRouteAction::WalkThrough;
};
struct BuildingRoomRoute {
    std::vector<BuildingRouteStep> steps;
    bool reachable=false;
    std::string error;
};

enum class BuildingLiftPhase : uint8_t {
    Open, Closing, Traveling, Opening, Offline
};
struct BuildingLiftSnapshot {
    uint32_t featureIndex=0;
    BuildingLiftPhase phase=BuildingLiftPhase::Open;
    uint32_t currentFloor=0,targetFloor=0;
    int64_t platformYmm=0;
    uint32_t phaseElapsedMs=0;
    uint64_t revision=1;
    uint32_t passengerCount=0;
    bool doorsOpen()const{return phase==BuildingLiftPhase::Open;}
    bool operator==(const BuildingLiftSnapshot&)const=default;
};
// Authoritative checkpoint, distinct from a network replica snapshot.
// Captured only after the physics owner consumed the pending movement.
struct BuildingLiftCheckpoint {
    BuildingLiftSnapshot state;
    int64_t travelRemainder=0;
    bool operator==(const BuildingLiftCheckpoint&)const=default;
};
struct BuildingLiftEvent {
    enum class Kind : uint8_t { DoorsClosed, Departed, Arrived, DoorsOpened };
    Kind kind=Kind::Arrived;
    uint32_t featureIndex=0,floor=0;
    uint64_t revision=0;
};
struct BuildingLiftPlatformMotion {
    uint32_t featureIndex=0;
    int64_t oldYmm=0,newYmm=0;
    float x0=0,z0=0,x1=0,z1=0,thickness=0.18f;
    uint64_t revision=0;
};
struct BuildingLiftPlatformPose {
    uint32_t featureIndex=0;
    int64_t yMm=0;
    float x0=0,z0=0,x1=0,z1=0;
    float thickness=0.18f;
    uint64_t revision=0;
};

// Only the identity needs a separate archive entry. The existing scene
// checkpoint supplies the integer state, authored geometry supplies the pose.
struct BuildingLiftCabin {
    uint64_t sceneId=0;
    BuildingLiftSnapshot state{};
    BuildingLiftPlatformPose pose{};
    int64_t travelRemainder=0;
    std::optional<BuildingLiftPlatformMotion> pendingMotion;
};

// Immutable initialization from generated static graph. Movement progresses
// in integer millimetres + milliseconds; the game replicates snapshots to
// clients, never relies on per-platform float animation as authoritative.
class BuildingLiftController {
public:
    BuildingLiftController()=default;
    // Preflight copies must never mutate a live cabin.
    BuildingLiftController(const BuildingLiftController& other)
        :floorsMm_(other.floorsMm_),detached_(other.cabin()){}
    BuildingLiftController& operator=(const BuildingLiftController& other){
        if(this!=&other){
            floorsMm_=other.floorsMm_;
            cabin()=other.cabin();
            cabin().sceneId=sceneId_;
        }
        return *this;
    }
    Entity entity()const{return entity_;}
    void bind(World& world,Entity e,uint64_t sceneId){
        if(!detached_)throw std::logic_error("Lift already bound");
        detached_->sceneId=sceneId;
        if(auto* c=world.tryGet<BuildingLiftCabin>(e))*c=*detached_;
        else world.add<BuildingLiftCabin>(e,*detached_);
        detached_.reset();
        world_=&world;entity_=e;sceneId_=sceneId;
    }
    static constexpr int64_t kSpeedMmPerSecond=1400;
    static constexpr uint32_t kDoorTimeMs=650;
    static constexpr uint32_t kMaxPassengers=8;

    bool initialize(const BuildingStructureGraph& graph,
                    uint32_t featureIndex,std::string* error=nullptr) {
        auto fail=[&](const std::string& message){
            if(error)*error=message;
            return false;
        };
        std::map<uint32_t,int64_t> floors;
        for(const auto& socket:graph.sockets) {
            if(socket.kind!=BuildingFeatureKind::Elevator||
               socket.featureIndex!=featureIndex)continue;
            const int64_t mm=std::llround(double(socket.y)*1000.);
            if(!floors.emplace(socket.repeatIndex,mm).second)
                return fail("Duplicate lift landing floor");
        }
        if(floors.empty()||floors.begin()->first!=0)
            return fail("Lift has no ground floor socket");
        if(floors.size()>8||floors.rbegin()->first>=8)
            return fail("Too many lift landings");
        std::vector<int64_t> heights;
        heights.reserve(floors.size()+1);
        for(uint32_t i=0;i<=floors.rbegin()->first;++i){
            auto it=floors.find(i);
            if(it==floors.end())return fail("Lift landings are not consecutive");
            if(!heights.empty()&&it->second<=heights.back())
                return fail("Lift floor heights must rise strictly");
            heights.push_back(it->second);
        }
        // Vertical edges connect floor f to floor f+1; the highest floor
        // has no outgoing lift socket. Derive its actual landing from
        // the associated destination room's floor surface.
        const std::string topRoomPrefix="room/"+std::to_string(heights.size())+"/";
        int64_t topY=std::numeric_limits<int64_t>::min();
        for(const auto& room:graph.rooms)
            if(room.id.rfind(topRoomPrefix,0)==0) {
                const auto y=std::llround(double(room.y0)*1000.);
                if(topY==std::numeric_limits<int64_t>::min())topY=y;
                else if(topY!=y)return fail("Top lift floor has inconsistent height");
            }
        if(topY==std::numeric_limits<int64_t>::min()||
           topY<=heights.back())return fail("Lift missing upper landing");
        heights.push_back(topY);
        if(heights.size()<2||heights.size()>8)
            return fail("Lift needs 2 to 8 floors");

        bool platform=false;
        BuildingLiftPlatformPose pose;
        for(const auto& solid:graph.solids){
            if(solid.part!=BuildingGraphPart::ElevatorPlatform||
               solid.featureIndex!=featureIndex)continue;
            if(platform)return fail("More than one lift cabin platform");
            platform=true;
            pose={featureIndex,heights[0],solid.x0,solid.z0,
                  solid.x1,solid.z1,solid.y1-solid.y0,1};
        }
        if(!platform)return fail("Lift platform is missing");
        installInitialState(std::move(heights),pose);
        if(error)error->clear();
        return true;
    }

    // Explicit, reviewed authored geometry. The same controller owns all
    // phases and checkpoints; no generated graph or invented landing.
    // Heights are platform BOTTOM millimetres, not finished-floor elevations.
    // Initial registration only; live replacement requires host teardown.
    bool initializeAuthored(const std::vector<int64_t>& heights,
                            BuildingLiftPlatformPose pose,std::string* error=nullptr){
        auto fail=[&](const char* why){if(error)*error=why;return false;};
        if(!floorsMm_.empty()||heights.size()<2||heights.size()>8)
            return fail("Authored lift requires fresh controller and 2..8 stops");
        for(size_t i=0;i<heights.size();++i)
            if(heights[i]<-100000000||heights[i]>100000000||
               (i&&heights[i]<=heights[i-1]))return fail("Invalid authored platform elevations");
        for(float x:{pose.x0,pose.z0,pose.x1,pose.z1,pose.thickness})
            if(!std::isfinite(x)||std::abs(x)>100000.f)return fail("Invalid authored platform extent");
        if(!(pose.x1>pose.x0&&pose.z1>pose.z0&&pose.thickness>0.f&&pose.thickness<=10000.f))
            return fail("Invalid authored platform size");
        pose.yMm=heights.front();pose.revision=1;
        installInitialState(heights,pose);
        if(error)error->clear();
        return true;
    }

    const BuildingLiftSnapshot& snapshot()const{return cabin().state;}
    const BuildingLiftPlatformPose& platformPose()const{return cabin().pose;}
    uint32_t floorCount()const{return uint32_t(floorsMm_.size());}
    std::optional<int64_t> floorHeightMm(uint32_t floor)const{
        if(floor>=floorsMm_.size())return {};
        return floorsMm_[floor];
    }
    // Consumed by the existing ECS/physics owner, after one or more ticks.
    // A continuous series of movements coalesces to old -> newest pose.
    std::optional<BuildingLiftPlatformMotion> takePlatformMotion(){
        auto movement=std::move(cabin().pendingMotion);
        cabin().pendingMotion.reset();
        return movement;
    }
    bool captureCheckpoint(BuildingLiftCheckpoint& out)const{
        if(floorsMm_.empty()||cabin().pendingMotion)return false;
        out={cabin().state,cabin().travelRemainder};return true;
    }
    // Restore into an initialized controller before registering its collider.
    // No synthetic motion or actor delta: the ECS checkpoint already contains
    // the actors at the saved physical height.
    bool restoreCheckpoint(const BuildingLiftCheckpoint& saved){
        const auto& s=saved.state;
        if(floorsMm_.empty()||cabin().pendingMotion||s.featureIndex!=cabin().state.featureIndex||
           !s.revision||s.revision==UINT64_MAX||
           s.currentFloor>=floorsMm_.size()||s.targetFloor>=floorsMm_.size()||
           s.phase>BuildingLiftPhase::Offline||s.passengerCount>kMaxPassengers||
           s.platformYmm<floorsMm_.front()||s.platformYmm>floorsMm_.back()||
           saved.travelRemainder<0||saved.travelRemainder>=1000)return false;
        const bool timed=s.phase==BuildingLiftPhase::Closing||s.phase==BuildingLiftPhase::Opening;
        if(timed?s.phaseElapsedMs>=kDoorTimeMs:s.phaseElapsedMs!=0)return false;
        if((s.phase==BuildingLiftPhase::Open||timed)&&
           s.platformYmm!=floorsMm_[s.currentFloor])return false;
        if((s.phase==BuildingLiftPhase::Open||s.phase==BuildingLiftPhase::Opening)&&
           s.currentFloor!=s.targetFloor)return false;
        cabin().state=s;cabin().pose.yMm=s.platformYmm;cabin().pose.revision=s.revision;
        cabin().travelRemainder=saved.travelRemainder;
        return true;
    }
    // Client-side replication accepts only a validated newer snapshot.
    // Authoritative simulation must never use remote snapshots.
    bool canApplyReplicatedSnapshot(const BuildingLiftSnapshot& snapshot)const{
        if(floorsMm_.empty()||snapshot.revision<=cabin().state.revision||
           snapshot.featureIndex!=cabin().state.featureIndex||
           snapshot.currentFloor>=floorsMm_.size()||
           snapshot.targetFloor>=floorsMm_.size()||
           snapshot.phase>BuildingLiftPhase::Offline||
           snapshot.phaseElapsedMs>kDoorTimeMs||
           snapshot.passengerCount>kMaxPassengers||
           snapshot.platformYmm<floorsMm_.front()||
           snapshot.platformYmm>floorsMm_.back())return false;
        // At an open/closing/opening station the cabin must already be
        // at the actual floor height. Never accept forged landing poses.
        if((snapshot.phase==BuildingLiftPhase::Open||
            snapshot.phase==BuildingLiftPhase::Closing||
            snapshot.phase==BuildingLiftPhase::Opening) &&
           snapshot.platformYmm!=floorsMm_[snapshot.currentFloor])return false;
        return true;
    }
    bool applyReplicatedSnapshot(const BuildingLiftSnapshot& snapshot){
        if(!canApplyReplicatedSnapshot(snapshot))return false;
        const int64_t old=cabin().state.platformYmm;
        cabin().state=snapshot;
        cabin().pose.yMm=snapshot.platformYmm;
        cabin().pose.revision=snapshot.revision;
        queueMotion(old,cabin().state.platformYmm);
        return true;
    }
    bool online()const{
        return !floorsMm_.empty()&&cabin().state.phase!=BuildingLiftPhase::Offline;
    }
    bool readyAt(uint32_t floor)const{
        return online()&&cabin().state.phase==BuildingLiftPhase::Open&&
               cabin().state.currentFloor==floor;
    }
    // Station call moves an EMPTY cabin to the pickup floor. Once boarded,
    // the rider calls a destination using requestDestination().
    bool board(uint32_t floor,uint32_t passengerCount=1){
        if(!readyAt(floor)||passengerCount==0||
           passengerCount>kMaxPassengers-cabin().state.passengerCount)return false;
        cabin().state.passengerCount+=passengerCount;
        touch();return true;
    }
    bool disembark(uint32_t floor,uint32_t passengerCount=1){
        if(!readyAt(floor)||passengerCount==0||
           passengerCount>cabin().state.passengerCount)return false;
        cabin().state.passengerCount-=passengerCount;
        touch();return true;
    }
    bool requestDestination(uint32_t destination){
        if(cabin().state.passengerCount==0)return false;
        return beginTrip(destination);
    }
    // Authoritative door safety sensor: if a landing or cabin doorway
    // becomes obstructed while Closing, return to Open. The physics owner
    // must provide the actual occupant/proximity check; no geometry
    // generator can infer a live actor from the static StructureGraph.
    bool interruptClosing(){
        if(!online()||cabin().state.phase!=BuildingLiftPhase::Closing)return false;
        cabin().state.phase=BuildingLiftPhase::Open;
        cabin().state.targetFloor=cabin().state.currentFloor;
        cabin().state.phaseElapsedMs=0;
        cabin().travelRemainder=0;
        touch();return true;
    }
    // Authored physical doors reverse from their current opening fraction.
    // Keep legacy interruptClosing() semantics for existing generated callers.
    bool reverseClosing(){
        if(!online()||cabin().state.phase!=BuildingLiftPhase::Closing)return false;
        const auto opened=kDoorTimeMs-cabin().state.phaseElapsedMs;
        cabin().state.phase=opened==kDoorTimeMs?BuildingLiftPhase::Open:BuildingLiftPhase::Opening;
        cabin().state.phaseElapsedMs=cabin().state.phase==BuildingLiftPhase::Open?0:opened;
        cabin().state.targetFloor=cabin().state.currentFloor;
        cabin().travelRemainder=0;
        touch();return true;
    }
    bool call(uint32_t floor){
        // A building actor may summon the empty lift to a pickup floor,
        // but cannot redirect a cabin currently occupied by other actors.
        if(cabin().state.passengerCount>0)return false;
        return beginTrip(floor);
    }
    void setOffline(bool value){
        if(floorsMm_.empty())return;
        if(value)cabin().state.phase=BuildingLiftPhase::Offline;
        else {
            // A resumed lift cannot expose its doors while between floors.
            auto it=std::min_element(floorsMm_.begin(),floorsMm_.end(),
                [&](auto a,auto b){return std::llabs(a-cabin().state.platformYmm)<
                                         std::llabs(b-cabin().state.platformYmm);});
            cabin().state.targetFloor=uint32_t(it-floorsMm_.begin());
            cabin().state.phase=BuildingLiftPhase::Traveling;
        }
        cabin().state.phaseElapsedMs=0;touch();
    }

    // One owner tick; max 1000ms per call prevents accidental time-jumps.
    // Events emitted at the exact state changes. No direct physics mutation.
    bool advance(uint32_t elapsedMs,std::vector<BuildingLiftEvent>* events=nullptr){
        if(!online()||elapsedMs==0||elapsedMs>1000)return false;
        auto& current=cabin();
        bool changed=false;
        auto emit=[&](BuildingLiftEvent::Kind k){
            touch();changed=true;
            if(events)events->push_back({k,current.state.featureIndex,
                current.state.currentFloor,current.state.revision});
        };
        uint32_t remaining=elapsedMs;
        while(remaining>0) {
            if(current.state.phase==BuildingLiftPhase::Open)break;
            if(current.state.phase==BuildingLiftPhase::Closing||
               current.state.phase==BuildingLiftPhase::Opening){
                const uint32_t left=kDoorTimeMs-current.state.phaseElapsedMs;
                const uint32_t take=std::min(left,remaining);
                remaining-=take;
                current.state.phaseElapsedMs+=take;
                if(current.state.phaseElapsedMs<kDoorTimeMs)break;
                current.state.phaseElapsedMs=0;
                if(current.state.phase==BuildingLiftPhase::Closing){
                    current.state.phase=BuildingLiftPhase::Traveling;
                    emit(BuildingLiftEvent::Kind::DoorsClosed);
                    emit(BuildingLiftEvent::Kind::Departed);
                }else{
                    current.state.phase=BuildingLiftPhase::Open;
                    emit(BuildingLiftEvent::Kind::DoorsOpened);
                }
                continue;
            }
            if(current.state.phase==BuildingLiftPhase::Traveling){
                const int64_t target=floorsMm_[current.state.targetFloor];
                const int64_t delta=target-current.state.platformYmm;
                if(delta==0){
                    current.state.currentFloor=current.state.targetFloor;
                    current.state.phase=BuildingLiftPhase::Opening;
                    emit(BuildingLiftEvent::Kind::Arrived);
                    continue;
                }
                // Retain mm rounding residual across variable frame sizes.
                const int64_t advanceNumerator=current.travelRemainder+
                    int64_t(remaining)*kSpeedMmPerSecond;
                const int64_t step=std::max<int64_t>(1,advanceNumerator/1000);
                current.travelRemainder=advanceNumerator%1000;
                const int64_t move=std::min<int64_t>(std::llabs(delta),step);
                const int64_t previous=current.state.platformYmm;
                current.state.platformYmm+=delta<0?-move:move;
                current.pose.yMm=current.state.platformYmm;
                touch();changed=true;
                queueMotion(previous,current.state.platformYmm);
                remaining=0;
                if(current.state.platformYmm==target){
                    current.state.currentFloor=current.state.targetFloor;
                    current.state.phase=BuildingLiftPhase::Opening;
                    current.state.phaseElapsedMs=0;
                    current.travelRemainder=0;
                    emit(BuildingLiftEvent::Kind::Arrived);
                }
            }
        }
        return changed;
    }
private:
    void installInitialState(std::vector<int64_t> heights,BuildingLiftPlatformPose pose){
        floorsMm_=std::move(heights);
        cabin().pendingMotion.reset();
        cabin().travelRemainder=0;
        cabin().state={pose.featureIndex,BuildingLiftPhase::Open,0,0,floorsMm_[0],0,1};
        cabin().pose=pose;
    }
    bool beginTrip(uint32_t floor){
        if(!online()||floor>=floorsMm_.size()||
           (cabin().state.phase!=BuildingLiftPhase::Open&&
            cabin().state.phase!=BuildingLiftPhase::Opening))return false;
        if(readyAt(floor))return true;
        cabin().state.targetFloor=floor;
        cabin().state.phase=BuildingLiftPhase::Closing;
        cabin().state.phaseElapsedMs=0;
        touch();
        return true;
    }
    void queueMotion(int64_t before,int64_t after){
        if(before==after)return;
        if(cabin().pendingMotion){
            cabin().pendingMotion->newYmm=after;
            cabin().pendingMotion->revision=cabin().state.revision;
            return;
        }
        cabin().pendingMotion=BuildingLiftPlatformMotion{
            cabin().state.featureIndex,before,after,cabin().pose.x0,cabin().pose.z0,
            cabin().pose.x1,cabin().pose.z1,cabin().pose.thickness,cabin().state.revision};
    }
    void touch(){
        ++cabin().state.revision;
        cabin().pose.revision=cabin().state.revision;
    }
    std::vector<int64_t> floorsMm_;
    std::optional<BuildingLiftCabin> detached_{std::in_place};
    World* world_=nullptr;
    Entity entity_{};
    uint64_t sceneId_=0;
    const BuildingLiftCabin& cabin()const{
        if(detached_)return *detached_;
        const auto* c=world_->tryGetConst<BuildingLiftCabin>(entity_);
        if(!c||c->sceneId!=sceneId_)throw std::logic_error("Stale lift entity");
        return *c;
    }
    BuildingLiftCabin& cabin(){
        if(detached_)return *detached_;
        (void)std::as_const(*this).cabin();
        return world_->get<BuildingLiftCabin>(entity_);
    }
};

// Presentation-only fraction shared by generated and authored models.
inline float buildingLiftOpenFraction(const BuildingLiftSnapshot& state){
    const float t=std::clamp(float(state.phaseElapsedMs)/float(BuildingLiftController::kDoorTimeMs),0.f,1.f);
    switch(state.phase){
      case BuildingLiftPhase::Open:return 1.f;
      case BuildingLiftPhase::Closing:return 1.f-t;
      case BuildingLiftPhase::Opening:return t;
      case BuildingLiftPhase::Traveling:
      case BuildingLiftPhase::Offline:return 0.f;
    }
    return 0.f;
}

struct BuildingRoutePolicy {
    bool allowStairs=true,allowElevators=true;
    // The graph only describes authored connections. A live navmesh may still
    // veto a corridor on collision/actor clearance grounds.
    bool requireAvailableLift=true;
};

// Room-level graph route (not a NavMesh movement path): preserves edge kind
// and correct action so clients cannot teleport up a staircase/elevator.
// Elevator requests are permitted only if its registered controller is online.
inline BuildingRoomRoute planBuildingRoomRoute(
    const BuildingStructureGraph& graph,
    const std::string& start,const std::string& goal,
    const BuildingRoutePolicy& policy={},
    const std::map<uint32_t,BuildingLiftController>* lifts=nullptr){
    BuildingRoomRoute result;
    if(start.empty()||goal.empty()||graph.rooms.empty()||!graph)
        {result.error="Invalid room route request";return result;}
    std::map<std::string,size_t> rooms;
    for(size_t i=0;i<graph.rooms.size();++i)
        if(!rooms.emplace(graph.rooms[i].id,i).second){
            result.error="Duplicate room ID";return result;
        }
    auto a=rooms.find(start),b=rooms.find(goal);
    if(a==rooms.end()||b==rooms.end()){
        result.error="Unknown room ID";return result;
    }
    if(start==goal){result.reachable=true;return result;}
    std::vector<std::vector<std::pair<size_t,size_t>>> adj(rooms.size());
    for(size_t i=0;i<graph.connections.size();++i){
        const auto& edge=graph.connections[i];
        // Exterior ladders have no room-route movement acknowledgement yet.
        if(edge.kind==BuildingConnectionKind::Ladder)continue;
        if(edge.kind==BuildingConnectionKind::Stair&&!policy.allowStairs)continue;
        if(edge.kind==BuildingConnectionKind::Elevator){
            if(!policy.allowElevators)continue;
            if(policy.requireAvailableLift){
                // Stable vertical edge naming convention from Stage 13.
                if(edge.id.rfind("vertical/",0)!=0)continue;
                const auto slash=edge.id.find('/',9);
                if(slash==std::string::npos)continue;
                uint32_t feature=0;
                const auto token=edge.id.substr(9,slash-9);
                if(token.empty()||token.size()>9)continue;
                bool digits=true;
                for(char c:token)if(c<'0'||c>'9'){digits=false;break;}
                if(!digits)continue;
                for(char c:token)feature=feature*10u+uint32_t(c-'0');
                const auto it=lifts?lifts->find(feature):std::map<uint32_t,BuildingLiftController>::const_iterator{};
                if(!lifts||it==lifts->end()||!it->second.online())continue;
            }
        }
        auto from=rooms.find(edge.from),to=rooms.find(edge.to);
        if(from==rooms.end()||to==rooms.end())continue;
        adj[from->second].push_back({to->second,i});
        adj[to->second].push_back({from->second,i});
    }
    for(auto& row:adj)std::sort(row.begin(),row.end(),
        [&](auto x,auto y){
            if(x.first!=y.first)return x.first<y.first;
            return graph.connections[x.second].id<graph.connections[y.second].id;
        });
    std::vector<int64_t> parent(rooms.size(),-1),via(rooms.size(),-1);
    std::queue<size_t> q;
    q.push(a->second);
    parent[a->second]=int64_t(a->second);
    while(!q.empty()&&parent[b->second]<0){
        const size_t cur=q.front();q.pop();
        for(const auto& [next,idx]:adj[cur])if(parent[next]<0){
            parent[next]=int64_t(cur);
            via[next]=int64_t(idx);
            q.push(next);
        }
    }
    if(parent[b->second]<0){
        result.error="No available room connection";
        return result;
    }
    for(size_t cur=b->second;cur!=a->second;cur=size_t(parent[cur])){
        const auto& edge=graph.connections[size_t(via[cur])];
        const size_t previous=size_t(parent[cur]);
        const auto action=edge.kind==BuildingConnectionKind::Stair?
            BuildingRouteAction::ClimbStairs:
            edge.kind==BuildingConnectionKind::Elevator?
                BuildingRouteAction::RequestLift:
                BuildingRouteAction::WalkThrough;
        result.steps.push_back({edge.id,graph.rooms[previous].id,
            graph.rooms[cur].id,action});
    }
    std::reverse(result.steps.begin(),result.steps.end());
    result.reachable=true;
    return result;
}
} // namespace aiverse::lib::systems
