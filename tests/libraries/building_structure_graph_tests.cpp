// Standalone C++20 test. BuildingStructureGraph is independent of engine
// materials, rendering, game modules and editor runtime.
#include <engine/toolkit/BuildingStructureGraph.h>
#include <engine/toolkit/BuildingRouteExecutor.h>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <unordered_set>
using namespace aiverse::lib::systems;
#define CHECK(x) do{if(!(x))throw std::runtime_error( \
    std::string(__FILE__)+":"+std::to_string(__LINE__)+": " #x);}while(false)

static bool intersects(const BuildingStructureGraph& g,float x,float y,float z,
                       BuildingGraphPart part){
    for(const auto& s:g.solids)
        if(s.part==part&&x>s.x0&&x<s.x1&&y>s.y0&&y<s.y1&&z>s.z0&&z<s.z1)return true;
    return false;
}
int main(){
    try{
        for(const auto& rows:std::vector<std::vector<std::string>>{
            {"100","100","111"},{"111","010","010"},{"101","101","111"},
            {"101","111","101"},{"111","101","111"}}){
            FunctionalBuildingRecipe shape;shape.width=24;shape.depth=24;shape.height=10;
            shape.floors=2;shape.roomsX=shape.roomsZ=3;shape.footprint=rows;
            const auto graph=buildFunctionalStructureGraph(shape);CHECK(graph);
            size_t active=0;
            for(int z=0;z<3;++z)for(int x=0;x<3;++x){
                const bool present=rows[size_t(z)][size_t(x)]=='1';active+=present?1:0;
                const float cx=(x+.5f)*8,cz=(z+.5f)*8;
                CHECK(intersects(graph,cx,.12f,cz,BuildingGraphPart::Floor)==present);
                CHECK(intersects(graph,cx,5.f,cz,BuildingGraphPart::Floor)==present);
                CHECK(intersects(graph,cx,9.9f,cz,BuildingGraphPart::Roof)==present);
            }
            CHECK(graph.rooms.size()==active*2);
            for(const auto& edge:graph.connections){
                bool from=false,to=false;
                for(const auto& room:graph.rooms){from|=room.id==edge.from;to|=room.id==edge.to;}
                CHECK(from&&to);
            }
        }
        for(auto profile:{FunctionalRoofProfile::Gable,FunctionalRoofProfile::Shed,FunctionalRoofProfile::Barrel,
             FunctionalRoofProfile::Hip,FunctionalRoofProfile::Dome,FunctionalRoofProfile::Terrace,FunctionalRoofProfile::Pagoda}){
            FunctionalBuildingRecipe cap;cap.width=24;cap.depth=24;cap.height=12;
            cap.roomsX=cap.roomsZ=3;cap.footprint={"111","101","111"};cap.roofProfile=profile;cap.roofRise=2;
            const auto graph=buildFunctionalStructureGraph(cap);CHECK(graph&&graph.roofSections.size()>1);
            float area=0,highest=0;
            for(const auto& section:graph.roofSections){
                area+=(section.x1-section.x0)*(section.z1-section.z0);
                CHECK(!(section.x0<16&&section.x1>8&&section.z0<16&&section.z1>8));
            }
            for(const auto& solid:graph.solids)if(solid.part==BuildingGraphPart::Roof){
                highest=std::max(highest,solid.y1);
                CHECK(!(solid.x0<16&&solid.x1>8&&solid.z0<16&&solid.z1>8));
                if(solid.roofTop[0]>=0)for(float y:solid.roofTop)CHECK(y>=solid.y0&&y<=solid.y1+.001f);
            }
            CHECK(std::abs(area-512)<.01f&&std::abs(highest-12)<.001f);
            CHECK(!intersects(graph,12,10.5f,12,BuildingGraphPart::Roof));
        }
        FunctionalBuildingRecipe courtyard;courtyard.width=24;courtyard.depth=24;courtyard.height=8;
        courtyard.roomsX=courtyard.roomsZ=3;courtyard.footprint={"111","101","111"};
        BuildingFeature courtDoor;courtDoor.side=BuildingFeatureSide::Back;courtDoor.wallLine=1;
        courtDoor.position=12;courtDoor.width=1.2f;courtDoor.height=2.4f;courtDoor.open=1;
        courtyard.features={courtDoor};
        const auto court=buildFunctionalStructureGraph(courtyard);CHECK(court);
        CHECK(court.sockets.size()==1&&std::abs(court.sockets[0].wallPlane-8)<.001f);
        CHECK(std::abs(court.sockets[0].z-9)<.001f);
        CHECK(!intersects(court,12,1,7.8f,BuildingGraphPart::Wall));
        CHECK(intersects(court,9,1,7.8f,BuildingGraphPart::Wall));
        CHECK(court.exteriorApertures.size()==1&&court.exteriorApertures[0].roomId=="room/0/1/0");
        courtyard.features[0].position=3;CHECK(!buildFunctionalStructureGraph(courtyard));
        FunctionalBuildingRecipe stepped;stepped.width=24;stepped.depth=24;stepped.height=12;
        stepped.roomsX=stepped.roomsZ=3;stepped.floors=3;
        stepped.floorFootprints={{"111","111","111"},{"010","111","010"},{"000","010","000"}};
        BuildingFeature upper;upper.kind=BuildingFeatureKind::Window;upper.floor=2;
        upper.side=BuildingFeatureSide::Front;upper.wallLine=1;upper.position=12;upper.width=1.2f;upper.height=1.f;
        stepped.features={upper};
        const auto stairStep=buildFunctionalStructureGraph(stepped);CHECK(stairStep);
        CHECK(stairStep.rooms.size()==15&&stairStep.sockets.size()==1);
        CHECK(std::abs(stairStep.sockets[0].wallPlane-8)<.001f);
        const float level=.24f+(12.f-.52f)/3.f;
        CHECK(intersects(stairStep,4,level+.12f,4,BuildingGraphPart::Roof));
        CHECK(!intersects(stairStep,4,level+.12f,4,BuildingGraphPart::Floor));
        CHECK(!intersects(stairStep,4,11.9f,4,BuildingGraphPart::Roof));
        CHECK(intersects(stairStep,12,11.9f,12,BuildingGraphPart::Roof));
        stepped.floorFootprints[2]={"100","000","000"};CHECK(!buildFunctionalStructureGraph(stepped));
        FunctionalBuildingRecipe deck;deck.width=24;deck.depth=24;deck.height=10;deck.floors=2;
        deck.roomsX=deck.roomsZ=3;deck.floorFootprints={{"111","111","111"},{"000","010","000"}};
        deck.walkableSetbacks=true;
        BuildingFeature deckDoor;deckDoor.floor=1;deckDoor.side=BuildingFeatureSide::Front;
        deckDoor.wallLine=1;deckDoor.position=12;deckDoor.open=1;
        deck.features={deckDoor};
        const auto deckGraph=buildFunctionalStructureGraph(deck);CHECK(deckGraph);
        CHECK(deckGraph.terraces.size()==8&&deckGraph.terraceAccess.size()==1);
        CHECK(deckGraph.exteriorApertures.empty()&&deckGraph.terraceAccess[0].roomId=="room/1/1/1");
        const float deckY=.24f+(10.f-.52f)/2.f+.24f;
        CHECK(std::abs(deckGraph.sockets[0].openingBottom-deckY)<.001f);
        CHECK(intersects(deckGraph,12,deckY-.12f,4,BuildingGraphPart::Floor));
        CHECK(intersects(deckGraph,12,deckY+.5f,.07f,BuildingGraphPart::Trim));
        CHECK(!intersects(deckGraph,12,deckY+.5f,8.1f,BuildingGraphPart::Wall));
        deck.walkableSetbacks=false;CHECK(!buildFunctionalStructureGraph(deck));
        deck.walkableSetbacks=true;deck.features[0].wallLine=0;CHECK(!buildFunctionalStructureGraph(deck));
        FunctionalBuildingRecipe balcony;balcony.width=24;balcony.depth=24;balcony.height=10;balcony.floors=2;
        balcony.roomsX=balcony.roomsZ=3;balcony.floorFootprints={{"111","101","111"},{"111","101","111"}};
        BuildingFeature balconyDoor;balconyDoor.floor=1;balconyDoor.side=BuildingFeatureSide::Back;
        balconyDoor.wallLine=1;balconyDoor.position=12;balconyDoor.open=1;balconyDoor.balconyDepth=1.8f;
        balcony.features={balconyDoor};
        const float balconyY=.24f+(10.f-.52f)/2.f+.24f;
        const auto cantilever=buildFunctionalStructureGraph(balcony);CHECK(cantilever);
        CHECK(cantilever.balconies.size()==1&&cantilever.terraceAccess.size()==1);
        CHECK(intersects(cantilever,12,balconyY-.1f,9,BuildingGraphPart::Floor));
        CHECK(intersects(cantilever,12,balconyY+.5f,9.73f,BuildingGraphPart::Trim));
        CHECK(!intersects(cantilever,12,balconyY-.1f,12,BuildingGraphPart::Floor));
        balcony.features[0].balconySupport=BuildingBalconySupport::Columns;
        balcony.features[0].balconyDepth=2.5f;
        const auto columns=buildFunctionalStructureGraph(balcony);CHECK(columns);
        CHECK(intersects(columns,11.04f,1.f,10.26f,BuildingGraphPart::Trim));
        balcony.features[0].balconySupport=BuildingBalconySupport::Cantilever;
        CHECK(!buildFunctionalStructureGraph(balcony));
        FunctionalBuildingRecipe octagon;octagon.width=24;octagon.depth=24;octagon.height=8;
        octagon.roomsX=octagon.roomsZ=2;octagon.cornerChamfers={3,3,3,3};
        const auto oct=buildFunctionalStructureGraph(octagon);CHECK(oct&&oct.footprintPolygon.size()==8);
        CHECK(!oct.visualPrisms.empty());
        CHECK(!intersects(oct,.4f,.12f,.4f,BuildingGraphPart::Floor));
        CHECK(!intersects(oct,.4f,1,.4f,BuildingGraphPart::Wall));
        CHECK(intersects(oct,1.65f,1,1.65f,BuildingGraphPart::Wall));
        CHECK(intersects(oct,12,.12f,12,BuildingGraphPart::Floor));
        BuildingFeature tooClose;tooClose.position=1.5f;octagon.features={tooClose};
        CHECK(!buildFunctionalStructureGraph(octagon));
        FunctionalBuildingRecipe furnished;furnished.width=24;furnished.depth=24;furnished.height=8;
        furnished.roomsX=furnished.roomsZ=2;furnished.interiorProfile=BuildingInteriorProfile::Residential;
        furnished.furnitureDensity=4;furnished.roomUses={{0,0,0,BuildingRoomUse::Bedroom}};
        const auto interior=buildFunctionalStructureGraph(furnished);CHECK(interior);
        CHECK(interior.roomUses.size()==4&&interior.furniture.size()==16);
        CHECK(interior.furnitureSockets.size()==16);
        for(const auto& socket:interior.furnitureSockets){
            CHECK(!intersects(interior,socket.x,socket.y+.8f,socket.z,BuildingGraphPart::Trim));
            CHECK(intersects(interior,socket.x,socket.y-.1f,socket.z,BuildingGraphPart::Floor));
        }
        CHECK(interior.roomUses[0].use==BuildingRoomUse::Bedroom);
        auto customized=furnished;
        customized.roomUses[0].furnitureDensity=0;
        customized.roomUses[0].lighting=1;
        customized.roomUses[0].decor=0;
        auto customInterior=buildFunctionalStructureGraph(customized);CHECK(customInterior);
        const auto roomId=customInterior.roomUses[0].roomId;
        CHECK(customInterior.furniture.size()==12);
        CHECK(std::none_of(customInterior.furniture.begin(),customInterior.furniture.end(),[&](const auto& i){return i.roomId==roomId;}));
        CHECK(!customInterior.interiorLights.empty());
        CHECK(std::all_of(customInterior.interiorLights.begin(),customInterior.interiorLights.end(),[&](const auto& i){return i.roomId==roomId;}));
        customized.roomUses[0].furnitureDensity=5;
        CHECK(!buildFunctionalStructureGraph(customized));
        for(const auto& item:interior.furniture){
            const auto room=std::find_if(interior.rooms.begin(),interior.rooms.end(),[&](const auto& r){return r.id==item.roomId;});
            CHECK(room!=interior.rooms.end());
            const float mx=(room->x0+room->x1)*.5f,mz=(room->z0+room->z1)*.5f;
            CHECK(item.x1<=mx-.75f||item.x0>=mx+.75f);
            CHECK(item.z1<=mz-.75f||item.z0>=mz+.75f);
            CHECK(item.x0>=room->x0+1.55f&&item.z0>=room->z0+1.55f);
        }
        BuildingFeature entry;entry.position=6;furnished.features={entry};
        const auto accessible=buildFunctionalStructureGraph(furnished);CHECK(accessible);
        CHECK(accessible.roomUses[0].use==BuildingRoomUse::Circulation&&accessible.furniture.size()==12);
        furnished.interiorProfile=BuildingInteriorProfile::None;CHECK(!buildFunctionalStructureGraph(furnished));
        FunctionalBuildingRecipe damaged;damaged.width=24;damaged.depth=24;damaged.height=8;
        damaged.damageZones={{BuildingDamageKind::Wall,{10,.24f,0},{14,2.8f,.36f}},
                             {BuildingDamageKind::Roof,{9,7.72f,9},{15,8,15}}};
        const auto ruin=buildFunctionalStructureGraph(damaged);CHECK(ruin&&ruin.removedDamage.size()==2);
        CHECK(!intersects(ruin,12,1,.18f,BuildingGraphPart::Wall));
        CHECK(intersects(ruin,8,1,.18f,BuildingGraphPart::Wall));
        CHECK(intersects(ruin,12,3.2f,.18f,BuildingGraphPart::Wall));
        CHECK(!intersects(ruin,12,7.9f,12,BuildingGraphPart::Roof));
        CHECK(intersects(ruin,7,7.9f,12,BuildingGraphPart::Roof));
        damaged.damageZones.push_back(damaged.damageZones.front());
        CHECK(!buildFunctionalStructureGraph(damaged));
        damaged.damageZones.clear();
        BuildingFeature pane;pane.kind=BuildingFeatureKind::Window;pane.position=12;pane.width=1.6f;pane.height=1.1f;
        damaged.features={pane};damaged.damageZones={{BuildingDamageKind::Window,{11,1,0},{13,3,.36f}}};
        const auto broken=buildFunctionalStructureGraph(damaged);CHECK(broken&&broken.removedDamage.size()==1);
        CHECK(broken.sockets.size()==1&&!intersects(broken,12,1.5f,.18f,BuildingGraphPart::WindowPane));
        FunctionalBuildingRecipe disconnected;disconnected.roomsX=disconnected.roomsZ=3;
        disconnected.footprint={"100","010","001"};CHECK(!buildFunctionalStructureGraph(disconnected));
        FunctionalBuildingRecipe r;
        r.width=24;r.height=14;r.depth=18;r.floors=2;r.roomsX=2;r.roomsZ=2;
        BuildingFeature gate;gate.kind=BuildingFeatureKind::LargeGate;gate.width=4.5f;
        gate.height=3.7f;gate.position=7;gate.open=1;
        BuildingFeature window;window.kind=BuildingFeatureKind::Window;
        window.side=BuildingFeatureSide::Left;window.count=2;
        window.floor=1;window.sill=1.05f;window.width=1.6f;window.height=1.2f;
        window.position=9;window.spacing=1.2f;
        BuildingFeature roof;roof.kind=BuildingFeatureKind::SlidingRoof;
        roof.width=5;roof.depth=5;roof.position=13;roof.positionZ=10;roof.open=1;
        r.features={gate,window,roof};

        auto a=buildFunctionalStructureGraph(r),b=buildFunctionalStructureGraph(r);
        CHECK(a&&b);
        CHECK(a.solids.size()==b.solids.size());
        CHECK(a.rooms.size()==8&&a.connections.size()==8);
        CHECK(a.sockets.size()==4);
        std::unordered_set<std::string> ids;
        for(const auto& socket:a.sockets){
            CHECK(ids.insert(socket.id).second);
            if(socket.kind==BuildingFeatureKind::Window)
                CHECK(std::abs(socket.y-(0.24f+(14.f-0.52f)/2.f+0.24f+1.05f))<0.002f);
        }
        for(const auto& room:a.rooms){
            CHECK(room.x1>room.x0&&room.y1>room.y0&&room.z1>room.z0);
            CHECK(ids.insert(room.id).second);
        }
        for(const auto& edge:a.connections){
            CHECK(edge.width>=1.19f&&edge.height>=2.f);
            CHECK(ids.insert(edge.id).second);
            CHECK(!intersects(a,edge.x,edge.y+1.0f,edge.z,BuildingGraphPart::Partition));
        }
        size_t panes=0,slabs=0;
        for(const auto& s:a.solids){
            if(s.part==BuildingGraphPart::WindowPane){
                ++panes;
                CHECK(s.y0>7.f); // upper floor
                CHECK((s.x1-s.x0)<0.36f); // thin pane along X on the left wall
            }
            if(s.part==BuildingGraphPart::Floor)++slabs;
        }
        CHECK(panes==2&&slabs==2);
        CHECK(!intersects(a,7.f,2.f,0.15f,BuildingGraphPart::Wall));
        // Wall bands below/above windows and above entrances must remain
        // structural Wall solids, never opaque fill over the clear opening.
        CHECK(intersects(a,7.f,5.f,0.15f,BuildingGraphPart::Wall));
        for(const auto& socket:a.sockets){
            if(socket.kind!=BuildingFeatureKind::Window)continue;
            CHECK(intersects(a,0.18f,socket.y-0.2f,socket.z,BuildingGraphPart::Wall));
            CHECK(!intersects(a,0.18f,socket.y+0.5f,socket.z,BuildingGraphPart::Wall));
            CHECK(intersects(a,0.18f,socket.y+0.5f,socket.z,BuildingGraphPart::WindowPane));
            CHECK(intersects(a,0.18f,socket.y+socket.height+0.2f,socket.z,BuildingGraphPart::Wall));
        }
        CHECK(!intersects(a,13.f,13.86f,10.f,BuildingGraphPart::Roof));
        CHECK(!intersects(a,13.f,13.86f,10.f,BuildingGraphPart::RoofPanel));
        auto bad=r;bad.floors=7;CHECK(!buildFunctionalStructureGraph(bad));
        bad=r;bad.features[1].floor=2;CHECK(!buildFunctionalStructureGraph(bad));
        bad=r;bad.features[0].position=-0.25f;CHECK(!buildFunctionalStructureGraph(bad));
        // Vertical circulation: both shafts remove REAL upper floor slab
        // collision, stairs have bounded physical steps and landings,
        // and graph edges connect only adjacent storeys.
        FunctionalBuildingRecipe vertical=r;
        vertical.features.clear();
        BuildingFeature stairs;
        stairs.kind=BuildingFeatureKind::Stairs;
        stairs.width=2.6f;stairs.depth=6.6f;
        stairs.position=6.f;stairs.positionZ=4.5f;
        BuildingFeature lift;
        lift.kind=BuildingFeatureKind::Elevator;
        lift.width=2.f;lift.depth=2.2f;
        lift.position=18.f;lift.positionZ=4.5f;
        vertical.features={stairs,lift};
        const auto shaft=buildFunctionalStructureGraph(vertical);
        CHECK(shaft);
        CHECK(shaft.rooms.size()==8);
        CHECK(shaft.connections.size()==10); // 8 horizontal + 2 vertical
        CHECK(!intersects(shaft,6.f,7.f,4.5f,BuildingGraphPart::Floor));
        CHECK(!intersects(shaft,18.f,7.f,4.5f,BuildingGraphPart::Floor));
        CHECK(intersects(shaft,12.f,7.f,9.f,BuildingGraphPart::Floor));
        int steps=0,landings=0,platforms=0,verticalEdges=0;
        for(const auto& solid:shaft.solids){
            if(solid.part==BuildingGraphPart::StairTread){
                ++steps;
                CHECK(solid.featureIndex==0);
                CHECK(solid.y1-solid.y0<=0.181f);
                CHECK(solid.z1-solid.z0>=0.24f);
            }
            if(solid.part==BuildingGraphPart::StairLanding)++landings;
            if(solid.part==BuildingGraphPart::ElevatorPlatform)++platforms;
        }
        for(const auto& edge:shaft.connections){
            if(edge.kind==BuildingConnectionKind::Passage)continue;
            ++verticalEdges;
            CHECK(edge.from=="room/0/"+std::string(edge.kind==BuildingConnectionKind::Stair?"0":"1")+"/0");
            CHECK(edge.to=="room/1/"+std::string(edge.kind==BuildingConnectionKind::Stair?"0":"1")+"/0");
            CHECK(edge.height>6.0f);
        }
        CHECK(steps>=36&&landings==1&&platforms==1&&verticalEdges==2);
        CHECK(shaft.sockets.size()==2);
        CHECK(shaft.sockets[0].id=="stairs/0/0");
        CHECK(shaft.sockets[1].id=="lift/1/0");
        auto collision=vertical;collision.features[1].position=6.f;
        CHECK(!buildFunctionalStructureGraph(collision)); // overlapping cores
        collision=vertical;collision.features[0].depth=5.0f;
        CHECK(!buildFunctionalStructureGraph(collision)); // unsafe stair pitch
        collision=vertical;collision.floors=1;
        CHECK(!buildFunctionalStructureGraph(collision)); // no vertical links
        // Three storeys: two vertical links per core and only ONE initial
        // lift platform; no phantom upper-floor lift slabs.
        auto three=vertical;three.height=22.f;three.floors=3;
        auto threeGraph=buildFunctionalStructureGraph(three);
        CHECK(threeGraph);
        CHECK(threeGraph.rooms.size()==12);
        CHECK(threeGraph.connections.size()==16); // 12 horizontal + 4 vertical
        {
            // A closed upper stair and a closed ground lift landing force a transfer on floor one.
            auto routeGraph=threeGraph;
            using Kind=BuildingConnectionKind;
            using Phase=BuildingRoutePhase;
            std::erase_if(routeGraph.connections,[](const auto& edge){
                return (edge.kind==Kind::Stair&&edge.floor==1)||
                       (edge.kind==Kind::Elevator&&edge.floor==0);
            });
            std::map<uint32_t,BuildingLiftController> lifts;
            auto& cabin=lifts[1];
            CHECK(cabin.initialize(threeGraph,1));
            std::string first,last;
            for(const auto& edge:routeGraph.connections){
                if(edge.kind==Kind::Stair)first=edge.from;
                if(edge.kind==Kind::Elevator)last=edge.to;
            }
            CHECK(!first.empty()&&!last.empty());
            CHECK(!planBuildingRoomRoute(routeGraph,first,last,{},nullptr).reachable);
            BuildingRoutePolicy noStairs;
            noStairs.allowStairs=false;
            CHECK(!planBuildingRoomRoute(routeGraph,first,last,noStairs,&lifts).reachable);
            BuildingRoutePolicy noLift;
            noLift.allowElevators=false;
            CHECK(!planBuildingRoomRoute(routeGraph,first,last,noLift,&lifts).reachable);
            auto closed=routeGraph;
            for(auto& edge:closed.connections)if(edge.kind==Kind::Stair)edge.kind=Kind::Ladder;
            CHECK(!planBuildingRoomRoute(closed,first,last,{},&lifts).reachable);
            for(int reverse=0;reverse<2;++reverse){
                const auto route=planBuildingRoomRoute(routeGraph,first,last,{},&lifts);
                CHECK(route.reachable&&route.steps.size()>=3);
                BuildingRouteExecutor actor;
                CHECK(actor.begin(route,routeGraph,first));
                bool walked=false,climbed=false,rode=false;
                std::string actual=first;
                for(int tick=0;tick<500&&!actor.finished();++tick){
                    const auto cmd=actor.command(routeGraph);
                    CHECK(!cmd.terminal&&cmd.fromRoom==actual);
                    if(cmd.requiresMovementAck){
                        CHECK(!actor.acknowledgeMovement(actual));
                        CHECK(actor.acknowledgeMovement(cmd.toRoom));
                        actual=cmd.toRoom;
                        walked|=cmd.phase==Phase::Walk;
                        climbed|=cmd.phase==Phase::TraverseStairs;
                    }else if(cmd.phase==Phase::BoardLift){
                        CHECK(cabin.readyAt(cmd.fromFloor));
                        CHECK(actor.acknowledgeBoarded(cabin));
                        CHECK(!actor.begin(route,routeGraph,first));
                        CHECK(actor.phase()==Phase::SelectDestination);
                    }else if(cmd.phase==Phase::DisembarkLift){
                        CHECK(!actor.acknowledgeDisembarked(cabin,actual));
                        CHECK(actor.acknowledgeDisembarked(cabin,cmd.toRoom));
                        actual=cmd.toRoom;
                        rode=true;
                    }else{
                        actor.pump(routeGraph,lifts);
                        cabin.advance(100);
                    }
                }
                CHECK(actor.finished()&&walked&&climbed&&rode&&actual==last);
                auto mismatched=route;
                mismatched.steps.resize(1);
                mismatched.steps.front().toRoom=last;
                CHECK(!actor.begin(mismatched,routeGraph,first));
                CHECK(actor.blocked());
                auto wrongAction=route;
                wrongAction.steps.front().action=BuildingRouteAction::WalkThrough;
                CHECK(!actor.begin(wrongAction,routeGraph,first));
                auto broken=route;
                broken.steps[1].fromRoom=first;
                CHECK(!actor.begin(broken,routeGraph,first));
                std::swap(first,last);
            }
        }
        int liftPlatforms=0,guides=0,upperHoles=0;
        for(const auto& part:threeGraph.solids){
            if(part.part==BuildingGraphPart::ElevatorPlatform)++liftPlatforms;
            if(part.part==BuildingGraphPart::ElevatorGuide)++guides;
        }
        CHECK(liftPlatforms==1&&guides==4);
        for(uint32_t floor=1;floor<3;++floor){
            const float level=0.24f+(three.height-0.52f)/3.f*float(floor)+0.12f;
            CHECK(!intersects(threeGraph,6.f,level,4.5f,BuildingGraphPart::Floor));
            CHECK(!intersects(threeGraph,18.f,level,4.5f,BuildingGraphPart::Floor));
            ++upperHoles;
        }
        CHECK(upperHoles==2);
        // Recover an occupied lift mid-trip, preserving integer rounding and
        // door timing. Unconsumed motion cannot be checkpointed.
        BuildingLiftController original,recovered;
        CHECK(original.initialize(threeGraph,1));
        CHECK(recovered.initialize(threeGraph,1));
        CHECK(original.board(0));
        CHECK(original.requestDestination(2));
        original.advance(BuildingLiftController::kDoorTimeMs+17);
        BuildingLiftCheckpoint saved;
        CHECK(!original.captureCheckpoint(saved));
        CHECK(original.takePlatformMotion().has_value());
        CHECK(original.captureCheckpoint(saved));
        CHECK(saved.state.phase==BuildingLiftPhase::Traveling);
        auto invalid=saved;invalid.travelRemainder=1000;
        CHECK(!recovered.restoreCheckpoint(invalid));
        CHECK(recovered.restoreCheckpoint(saved));
        CHECK(!recovered.takePlatformMotion().has_value());
        for(int i=0;i<20;++i){
            original.advance(17);recovered.advance(17);
            auto x=original.takePlatformMotion(),y=recovered.takePlatformMotion();
            CHECK(bool(x)==bool(y));
            if(x)CHECK(x->oldYmm==y->oldYmm&&x->newYmm==y->newYmm&&x->revision==y->revision);
        }
        CHECK(original.snapshot().platformYmm==recovered.snapshot().platformYmm);
        CHECK(recovered.snapshot().passengerCount==1);
        // Stage 2 ARCHON Blondel vertical circulation: Public-U grand stairs, Spiral watchtower stairs,
        // Straight stairs, enclosed elevator shaft, NYC exterior fire escape & vertical caged ladder.
        {
            FunctionalBuildingRecipe hq;
            hq.width=22.f;hq.height=11.4f;hq.depth=16.f;hq.floors=3;hq.roomsX=2;hq.roomsZ=2;
            BuildingFeature pubU;pubU.kind=BuildingFeatureKind::Stairs;pubU.stairKind=BuildingStairKind::PublicU;
            pubU.stairMaterial=BuildingStairMaterial::Concrete;pubU.width=4.8f;pubU.depth=6.4f;
            pubU.position=5.5f;pubU.positionZ=12.f;pubU.landingDepth=1.8f;
            BuildingFeature glassLift;glassLift.kind=BuildingFeatureKind::Elevator;glassLift.shaftKind=BuildingElevatorShaftKind::Glass;
            glassLift.width=2.2f;glassLift.depth=2.2f;glassLift.position=16.5f;glassLift.positionZ=12.f;
            BuildingFeature fireEsc;fireEsc.kind=BuildingFeatureKind::FireEscape;fireEsc.side=BuildingFeatureSide::Left;
            fireEsc.position=8.f;fireEsc.width=4.8f;fireEsc.depth=1.4f;fireEsc.roofAccess=true;
            BuildingFeature ladder;ladder.kind=BuildingFeatureKind::Ladder;ladder.side=BuildingFeatureSide::Right;
            ladder.position=12.f;ladder.width=0.52f;ladder.safetyCage=true;ladder.roofAccess=true;
            hq.features={pubU,glassLift,fireEsc,ladder};
            const auto g=buildFunctionalStructureGraph(hq);
            CHECK(g);
            CHECK(g.stairs.size()==5); // 2 interior PublicU flights + 3 exterior fire-escape flights
            for(const auto& sm:g.stairs){
                CHECK(sm.riser>=0.130f&&sm.riser<=0.201f);
                CHECK(sm.tread>=0.240f&&sm.tread<=0.340f);
                CHECK(sm.blondelSum>=0.575f&&sm.blondelSum<=0.670f);
            }
            // Verify interior PublicU Blondel comfort (2a+b in 600..640mm) and spacious 1.8m rest gallery!
            CHECK(g.stairs[0].kind==BuildingStairKind::PublicU&&std::abs(g.stairs[0].landingDepth-1.8f)<0.01f);
            CHECK(g.stairs[0].blondelSum>=0.595f&&g.stairs[0].blondelSum<=0.645f);
            // Verify enclosed shaft walls, fire escape balconies, and 300mm vertical ladder rungs.
            int shaftWalls=0,ladderRungs=0,ladderRails=0,railings=0;
            for(const auto& s:g.solids){
                if(s.part==BuildingGraphPart::ShaftWall)++shaftWalls;
                if(s.part==BuildingGraphPart::LadderRung)++ladderRungs;
                if(s.part==BuildingGraphPart::LadderRail)++ladderRails;
                if(s.part==BuildingGraphPart::StairRailing)++railings;
            }
            CHECK(shaftWalls>=6&&ladderRails==2&&ladderRungs>=35&&railings>=10);
            CHECK(g.exteriorAccess.size()==4); // 3 fire escape flights + 1 vertical ladder

            // Watchtower compact Blondel spiral staircase (fits in 3.4x3.4m inside 10x10m tower!).
            FunctionalBuildingRecipe tower;
            tower.width=10.f;tower.height=16.f;tower.depth=10.f;tower.floors=4;tower.roomsX=1;tower.roomsZ=1;
            BuildingFeature spiral;spiral.kind=BuildingFeatureKind::Stairs;spiral.stairKind=BuildingStairKind::Spiral;
            spiral.stairMaterial=BuildingStairMaterial::Stone;spiral.width=3.4f;spiral.depth=3.4f;
            spiral.position=5.f;spiral.positionZ=5.f;
            tower.features={spiral};
            const auto tg=buildFunctionalStructureGraph(tower);
            CHECK(tg&&tg.stairs.size()==3);
            for(const auto& sm:tg.stairs){
                CHECK(sm.kind==BuildingStairKind::Spiral&&sm.radius>1.2f);
                CHECK(sm.blondelSum>=0.595f&&sm.blondelSum<=0.645f);
            }
            // QA regression: internal Partition solids must NEVER protrude into exterior wall thickness
            // [0, 0.36) / (W-0.36, W] / [0, 0.36) / (D-0.36, D] along exterior boundaries!
            const auto checkPartitionsClearExterior=[](const BuildingStructureGraph& gr,float W,float D){
                constexpr float kExtWall=0.36f-0.001f;
                size_t partCount=0;
                for(const auto& s:gr.solids){
                    if(s.part!=BuildingGraphPart::Partition)continue;
                    ++partCount;
                    CHECK(s.x0>=kExtWall&&s.x1<=W-kExtWall);
                    CHECK(s.z0>=kExtWall&&s.z1<=D-kExtWall);
                }
                CHECK(partCount>0);
            };
            checkPartitionsClearExterior(g,hq.width,hq.depth);
            FunctionalBuildingRecipe shapedParts;
            shapedParts.width=24.f;shapedParts.depth=24.f;shapedParts.height=10.f;
            shapedParts.floors=2;shapedParts.roomsX=3;shapedParts.roomsZ=3;
            shapedParts.footprint={"111","101","111"};
            const auto sg=buildFunctionalStructureGraph(shapedParts);
            CHECK(sg);
            checkPartitionsClearExterior(sg,shapedParts.width,shapedParts.depth);
        }
        std::puts("building structure graph standalone PASS");
        return 0;
    }catch(const std::exception& e){
        std::fprintf(stderr,"building structure graph test FAIL: %s\n",e.what());return 1;
    }
}
