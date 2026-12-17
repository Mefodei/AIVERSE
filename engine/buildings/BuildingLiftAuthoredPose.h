#pragma once
// Immutable synthetic BIM pose binding for the existing lift controller.
// This is derived presentation data, not a second controller or collider owner.
#include "engine/toolkit/BuildingCirculationRuntime.h"
#include "engine/data/Json.h"
#include "engine/core/Fixed.h"
#include <array>
#include <charconv>
#include <set>
#include <stdexcept>
#include <system_error>

namespace aiverse::building {
struct BuildingLiftAuthoredNodePose {
    std::string id;
    std::array<double,3> translationM{};
    float openFraction=0;
    Vec3 translationFixed{}; // derived from the same rational position as presentation
};
struct BuildingLiftAuthoredFrame {
    std::vector<BuildingLiftAuthoredNodePose> nodes;
    uint64_t revision=0;
};

class BuildingLiftAuthoredLayout {
    using Controller=lib::systems::BuildingLiftController;
    using Pose=lib::systems::BuildingLiftPlatformPose;
    enum class Group { Shaft,Cabin,CabinDoor,LandingDoor };
    struct Node {
        std::string id;
        Group group=Group::Shaft;
        std::array<int64_t,3> closed{},slide{};
        uint32_t mask=0;
    };
    static int64_t number(const Json& j){
        if(!j.isNumber())throw std::invalid_argument("expected integer millimetres");
        const auto& s=j.numberLiteral();int64_t x=0;
        const auto result=std::from_chars(s.data(),s.data()+s.size(),x);
        if(result.ec!=std::errc{}||result.ptr!=s.data()+s.size()||x<-100000000||x>100000000)
            throw std::invalid_argument("invalid integer millimetre field");
        return x;
    }
    static std::string identity(const Json& j){
        auto s=j.str();
        if(s.empty()||s.size()>96)throw std::invalid_argument("invalid layout identity");
        return s;
    }
    template<size_t N> static std::array<int64_t,N> numbers(const Json& j){
        if(!j.isArray()||j.size()!=N)throw std::invalid_argument("invalid layout vector");
        std::array<int64_t,N> a{};
        for(size_t i=0;i<N;++i)a[i]=number(j[i]);
        return a;
    }
    static bool pair(const std::vector<const Node*>& p){
        if(p.size()!=2||p[0]->mask!=p[1]->mask)return false;
        const auto& a=p[0]->slide;const auto& b=p[1]->slide;
        return (a[0]&&b[0]&&((a[0]<0)!=(b[0]<0))&&!a[2]&&!b[2])||
               (a[2]&&b[2]&&((a[2]<0)!=(b[2]<0))&&!a[0]&&!b[0]);
    }
public:
    // The feature index belongs to the existing host, never to an imported ID.
    static std::optional<BuildingLiftAuthoredLayout> read(const Json& j,uint32_t feature,std::string* error=nullptr){
        try {
            if(!j.isObject()||number(j["schema"])!=1||j["format"].str()!="aiverse-lift-motion-layout"||
               !j["synthetic"].boolean()||j["units"].str()!="mm"||j["axis"].str()!="Y-up")
                throw std::invalid_argument("expected synthetic authored lift layout");
            BuildingLiftAuthoredLayout out;
            const auto& anchor=j["sourceAnchorM"];
            if(!anchor.isArray()||anchor.size()!=3)throw std::invalid_argument("invalid source anchor");
            for(const auto& x:anchor.items())
                if(!x.isNumber()||!std::isfinite(x.toDouble())||std::abs(x.toDouble())>1e8)
                    throw std::invalid_argument("invalid source anchor");
            out.reference_=number(j["referencePlatformYmm"]);
            const auto thick=number(j["floorThicknessMm"]);
            const auto bounds=numbers<4>(j["platformXZMm"]);
            if(thick<=0||thick>10000000||bounds[0]>=bounds[2]||bounds[1]>=bounds[3])
                throw std::invalid_argument("invalid platform bounds");
            const auto& floors=j["floors"];const auto& nodes=j["nodes"];
            if(!floors.isArray()||floors.size()<2||floors.size()>8||!nodes.isArray()||nodes.size()>82)
                throw std::invalid_argument("authored lift layout budget");
            std::set<std::string> ids;
            for(const auto& f:floors.items()){
                if(!ids.insert(identity(f["id"])).second)throw std::invalid_argument("duplicate stop ID");
                auto y=number(f["platformYmm"]);
                if(!out.floors_.empty()&&y<=out.floors_.back())throw std::invalid_argument("nonincreasing stops");
                out.floors_.push_back(y);
            }
            const auto metres=[](int64_t mm){return float(double(mm)/1000.);};
            out.platformBoundsMm_=bounds;out.floorThicknessMm_=thick;
            out.platform_={feature,out.floors_.front(),metres(bounds[0]),metres(bounds[1]),
                          metres(bounds[2]),metres(bounds[3]),metres(thick),1};
            const uint32_t validMask=(1u<<out.floors_.size())-1u;
            size_t cabinCount=0,shaftCount=0;
            for(const auto& n:nodes.items()){
                Node node;node.id=identity(n["id"]);
                if(!ids.insert(node.id).second)throw std::invalid_argument("duplicate node ID");
                auto group=n["group"].str();
                if(group=="shaft"){node.group=Group::Shaft;++shaftCount;}
                else if(group=="cabin"){node.group=Group::Cabin;++cabinCount;}
                else if(group=="cabin-door")node.group=Group::CabinDoor;
                else if(group=="landing-door")node.group=Group::LandingDoor;
                else throw std::invalid_argument("unknown lift node group");
                node.closed=numbers<3>(n["closedMm"]);node.slide=numbers<3>(n["slideMm"]);
                auto mask=number(n["stopMask"]);
                if(mask<0||uint64_t(mask)>validMask)throw std::invalid_argument("invalid stop mask");
                node.mask=uint32_t(mask);
                const bool leaf=node.group==Group::CabinDoor||node.group==Group::LandingDoor;
                if(leaf){
                    if(!node.mask||node.slide[1]||((node.slide[0]!=0)==(node.slide[2]!=0))||
                       (node.group==Group::LandingDoor&&(node.mask&(node.mask-1))))
                        throw std::invalid_argument("invalid door binding");
                }else if(node.mask||node.slide!=std::array<int64_t,3>{})
                    throw std::invalid_argument("unexpected static node motion");
                out.nodes_.push_back(std::move(node));
            }
            if(cabinCount!=6||shaftCount!=4)throw std::invalid_argument("incomplete cabin or shaft node inventory");
            for(size_t i=0;i<out.floors_.size();++i){
                std::vector<const Node*> c,l;
                for(const auto& n:out.nodes_)if(n.mask&(1u<<i))
                    (n.group==Group::CabinDoor?c:l).push_back(&n);
                if(!pair(c)||!pair(l)||((c[0]->slide[0]!=0)!=(l[0]->slide[0]!=0)))
                    throw std::invalid_argument("incomplete or inconsistent door pairs");
            }
            std::sort(out.nodes_.begin(),out.nodes_.end(),[](const Node& a,const Node& b){return a.id<b.id;});
            if(error)error->clear();
            return out;
        }catch(const std::invalid_argument& e){if(error)*error=e.what();return {};}
    }
    // Exact imported platform footprint in fixed-point coordinates.
    // These are support bounds, not a claim about overhead/door clearance.
    bool supportsPassenger(const Controller& controller,Vec3 minimum,Vec3 maximum,
                           Real feetTolerance)const{
        const auto& state=controller.snapshot();
        if(!controller.readyAt(state.currentFloor)||!project(controller)||
           minimum.x>=maximum.x||minimum.y>=maximum.y||minimum.z>=maximum.z||
           feetTolerance<Real::fromInt(0)||feetTolerance>Real::fromRatio(100,1000))return false;
        const auto mm=[](int64_t n){return Real::fromRatio(n,1000);};
        const auto top=mm(state.platformYmm+floorThicknessMm_);
        return minimum.x>=mm(platformBoundsMm_[0])&&maximum.x<=mm(platformBoundsMm_[2])&&
               minimum.z>=mm(platformBoundsMm_[1])&&maximum.z<=mm(platformBoundsMm_[3])&&
               fxAbs(minimum.y-top)<=feetTolerance;
    }
    // Active landing leaves are resolved by stop mask, not naming conventions.
    // Order is negative slide then positive slide along the opening axis.
    struct DoorPair { std::string negative,positive; bool alongX=false; };
    std::optional<DoorPair> landingDoorPair(uint32_t floor)const{
        if(floor>=floors_.size())return {};
        DoorPair result;
        for(const auto& n:nodes_){
            if(n.group!=Group::LandingDoor||!(n.mask&(1u<<floor)))continue;
            const bool x=n.slide[0]!=0;
            const auto slide=x?n.slide[0]:n.slide[2];
            if((!result.negative.empty()||!result.positive.empty())&&result.alongX!=x)return {};
            result.alongX=x;
            auto& id=slide<0?result.negative:result.positive;
            if(!slide||!id.empty())return {};
            id=n.id;
        }
        if(result.negative.empty()||result.positive.empty())return {};
        return result;
    }
    bool initialize(Controller& controller,std::string* error=nullptr)const{
        return controller.initializeAuthored(floors_,platform_,error);
    }
    // Read the existing authoritative owner. No commands, movement, collision,
    // permission or persistence mutations occur here.
    std::optional<BuildingLiftAuthoredFrame> project(const Controller& controller)const{
        using lib::systems::BuildingLiftPhase;
        if(controller.floorCount()!=floors_.size())return {};
        for(uint32_t i=0;i<controller.floorCount();++i)
            if(controller.floorHeightMm(i)!=floors_[i])return {};
        const auto& p=controller.platformPose();const auto& s=controller.snapshot();
        if(s.featureIndex!=platform_.featureIndex||p.x0!=platform_.x0||p.z0!=platform_.z0||
           p.x1!=platform_.x1||p.z1!=platform_.z1||p.thickness!=platform_.thickness||
           p.yMm!=s.platformYmm||!s.revision||s.currentFloor>=floors_.size()||s.targetFloor>=floors_.size()||
           s.platformYmm<floors_.front()||s.platformYmm>floors_.back()||s.phase>BuildingLiftPhase::Offline)return {};
        if((s.phase==BuildingLiftPhase::Open||s.phase==BuildingLiftPhase::Opening||s.phase==BuildingLiftPhase::Closing)&&
           s.platformYmm!=floors_[s.currentFloor])return {};
        const int64_t duration=Controller::kDoorTimeMs;
        if(s.phaseElapsedMs>duration)return {};
        int64_t opened=0;
        if(s.phase==BuildingLiftPhase::Open)opened=duration;
        else if(s.phase==BuildingLiftPhase::Opening)opened=s.phaseElapsedMs;
        else if(s.phase==BuildingLiftPhase::Closing)opened=duration-s.phaseElapsedMs;
        BuildingLiftAuthoredFrame frame;frame.revision=s.revision;frame.nodes.reserve(nodes_.size());
        for(const auto& n:nodes_){
            BuildingLiftAuthoredNodePose pose;pose.id=n.id;
            const bool moves=n.group==Group::Cabin||n.group==Group::CabinDoor;
            const int64_t fraction=(n.mask&(1u<<s.currentFloor))?opened:0;
            pose.openFraction=float(fraction)/float(duration);
            std::array<Real,3> fixed;
            for(size_t i=0;i<3;++i){
                const int64_t base=n.closed[i]+(moves&&i==1?s.platformYmm-reference_:0);
                const int64_t numerator=base*duration+n.slide[i]*fraction;
                pose.translationM[i]=double(numerator)/double(duration*1000);
                fixed[i]=Real::fromRatio(numerator,duration*1000);
            }
            pose.translationFixed={fixed[0],fixed[1],fixed[2]};
            frame.nodes.push_back(std::move(pose));
        }
        return frame;
    }
private:
    std::array<int64_t,4> platformBoundsMm_{};
    int64_t floorThicknessMm_=0;
    int64_t reference_=0;
    Pose platform_{};
    std::vector<int64_t> floors_;
    std::vector<Node> nodes_;
};
} // namespace aiverse::building
