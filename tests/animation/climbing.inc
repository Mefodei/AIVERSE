    {
        Model spider;spider.nodes.resize(13);spider.order.push_back(0);spider.nodes[0].name="body";spider.nodes[0].t={0,.5f,0};
        Json legs=Json::array();
        for(int i=0;i<4;++i){int h=1+i*3,k=h+1,f=h+2;float x=i%2?1.f:-1.f,z=i<2?-1.f:1.f;spider.nodes[0].children.push_back(h);
            for(int b:{h,k,f}){spider.order.push_back(b);spider.nodes[b].name="bone"+std::to_string(b);spider.nodes[b].parent=b==h?0:b-1;if(b!=f)spider.nodes[b].children={b+1};}
            spider.nodes[h].t={x*.25f,0,z*.25f};spider.nodes[k].t={x*.35f,-.1f,z*.1f};spider.nodes[f].t={x*.2f,-.4f,0};
            auto l=parse(R"({"hip":"","knee":"","foot":""})");l.set("hip",Json::string(spider.nodes[h].name));l.set("knee",Json::string(spider.nodes[k].name));l.set("foot",Json::string(spider.nodes[f].name));legs.push(l);
        }
        auto settings=parse(R"({"op":"surfaceLocomotion","bone":"body","velocity":"velocity","adhesion":"adhesion","resetParameter":"reset","clearance":0.5,"probe":0.8,"stepDistance":0.18,"stepDuration":0.16,"stepHeight":0.12,"minSupport":3,"maxSwing":1,"world":false,"obstacles":[{"kind":"plane","normal":[0,1,0]}]})");settings.set("legs",legs);
        AnimationParameters params;params.set("velocity",float3{0,0,.3f});params.set("adhesion",1.f);params.set("reset",0.f);
        auto controller=SurfaceLocomotion::compile(spider,settings,params);SurfaceLocomotionState state;Pose pose;bindPose(spider,pose);controller->solve(spider,params,pose,0,state);
        check(state.report.attached&&state.report.supports==4,"spider acquires floor contacts");auto initial=state.position;bool stepped=false;
        for(int frame=0;frame<300;++frame){bindPose(spider,pose);auto anchors=state.legs;controller->solve(spider,params,pose,1.f/60,state);stepped|=state.report.stepping>0;check(state.report.supports>=3&&state.report.stepping<=1,"gait preserves minimum stance budget");for(size_t i=0;i<anchors.size();++i)if(!anchors[i].swing&&!state.legs[i].swing)check(length(state.legs[i].anchor-anchors[i].anchor)<1e-5f,"stance feet do not slide");}
        check(stepped&&state.position.z>initial.z+.5f,"IK gait advances body with alternating steps");check(state.report.footError<.01f,"spider feet solve to actual surface");
        auto previous=state.position;bindPose(spider,pose);controller->solve(spider,params,pose,0,state);check(length(state.position-previous)<1e-6f,"evaluation does not advance gait clock");
        params.set("adhesion",0.f);bindPose(spider,pose);controller->solve(spider,params,pose,.016f,state);check(!state.report.attached&&state.report.supports==0,"adhesion release detaches all feet");params.set("adhesion",1.f);params.set("reset",1.f);bindPose(spider,pose);controller->solve(spider,params,pose,0,state);check(state.report.attached&&near(state.position.z,0),"reset control clears accumulated travel");
        auto room=settings;room.member("obstacles").push(parse(R"({"kind":"plane","point":[0,0,2],"normal":[0,0,-1]})"));room.member("obstacles").push(parse(R"({"kind":"plane","point":[0,2.5,0],"normal":[0,-1,0]})"));controller=SurfaceLocomotion::compile(spider,room,params);state.reset();bool wall=false,ceiling=false;
        for(int frame=0;frame<2400;++frame){bindPose(spider,pose);controller->solve(spider,params,pose,1.f/60,state);wall|=state.normal.z<-.9f;ceiling|=state.normal.y<-.9f;}
        std::printf("Climb room: body %.3f %.3f %.3f normal %.3f %.3f %.3f error %.3f\n",state.position.x,state.position.y,state.position.z,state.normal.x,state.normal.y,state.normal.z,state.report.footError);
        check(wall&&ceiling,"automatic floor wall ceiling transitions");check(state.report.attached&&state.report.footError<.03f,"ceiling adhesion keeps reachable feet");
        auto missing=settings;missing.set("obstacles",Json::array());controller=SurfaceLocomotion::compile(spider,missing,params);state.reset();bindPose(spider,pose);controller->solve(spider,params,pose,.1f,state);check(!state.report.attached&&state.report.supports==0&&near(state.position.z,0),"no surface means no invented support or movement");
        bool rejected=false;try{auto bad=settings;bad.set("minSupport",Json::number(int64_t(4)));SurfaceLocomotion::compile(spider,bad,params);}catch(...){rejected=true;}check(rejected,"impossible gait support budget rejected");
        auto graph=parse(R"({"parameters":{"velocity":[0,0,0.3],"adhesion":1,"reset":0},"nodes":[{"id":"bind","kind":"bind"},{"id":"crawl","kind":"rig","input":"bind","units":[]}],"output":"crawl"})");graph.member("nodes").at(1).member("units").push(settings);auto program=AnimationGraph::compile(spider,graph);AnimationGraphInstance walking,stationary;walking.reset(program);stationary.reset(program);stationary.parameters().set("velocity",float3{});
        for(int i=0;i<120;++i){walking.update(1.f/60);walking.evaluate(pose);stationary.update(1.f/60);stationary.evaluate(pose);}check(walking.locomotionReport().position.z>.2f&&near(stationary.locomotionReport().position.z,0),"graph instances own independent gait clocks and anchors");
        auto pos=walking.locomotionReport().position;walking.evaluate(pose);walking.evaluate(pose);check(length(walking.locomotionReport().position-pos)<1e-6f,"graph reevaluation cannot step twice");
        auto collisionSettings=settings;collisionSettings.set("capsules",parse(R"([{"bone":"bone1","end":"bone2","radius":0.03,"samples":4}])"));auto collisionController=SurfaceLocomotion::compile(spider,collisionSettings,params);state.reset();bindPose(spider,pose);collisionController->solve(spider,params,pose,0,state);check(state.report.attached&&state.report.penetration<.005f,"gait integrates full-body limb collision constraints");
        auto ceilingSettings=settings;ceilingSettings.member("obstacles").at(0).set("point",parse("[0,2,0]"));ceilingSettings.member("obstacles").at(0).set("normal",parse("[0,-1,0]"));controller=SurfaceLocomotion::compile(spider,ceilingSettings,params);state.reset();bindPose(spider,pose);pose[0].t={0,1.5f,0};pose[0].r=quat::axisAngle({1,0,0},3.14159265f);controller->solve(spider,params,pose,0,state);check(state.report.attached&&state.normal.y<-.99f,"controller can spawn already attached to ceiling");
        auto nested=graph;nested.set("graphs",Json::object());nested.member("graphs").set("crawlGraph",graph);nested.set("nodes",parse(R"([{"id":"child","kind":"subgraph","graph":"crawlGraph","bindings":{"velocity":"velocity","adhesion":"adhesion","reset":"reset"}}])"));nested.set("output",Json::string("child"));AnimationGraphInstance child;child.reset(AnimationGraph::compile(spider,nested));child.update(.1f);child.evaluate(pose);check(child.locomotionReport().active,"nested graphs forward gait update and diagnostics");
        Model eight;eight.nodes.resize(25);eight.order={0};eight.nodes[0].name="body";eight.nodes[0].t={0,.5f,0};Json eightLegs=Json::array();
        for(int i=0;i<8;++i){int h=1+i*3;float x=i%2?1.f:-1.f,z=-.45f+float(i/2)*.3f;eight.nodes[0].children.push_back(h);for(int b=h;b<h+3;++b){eight.order.push_back(b);eight.nodes[b].name="bone"+std::to_string(b);eight.nodes[b].parent=b==h?0:b-1;if(b<h+2)eight.nodes[b].children={b+1};}eight.nodes[h].t={x*.25f,0,z};eight.nodes[h+1].t={x*.35f,-.1f,z*.2f};eight.nodes[h+2].t={x*.2f,-.4f,0};auto l=Json::object();l.set("hip",Json::string(eight.nodes[h].name));l.set("knee",Json::string(eight.nodes[h+1].name));l.set("foot",Json::string(eight.nodes[h+2].name));eightLegs.push(l);}
        auto eightSettings=room;eightSettings.set("legs",eightLegs);eightSettings.set("minSupport",Json::number(int64_t(5)));eightSettings.set("maxSwing",Json::number(int64_t(2)));auto eightController=SurfaceLocomotion::compile(eight,eightSettings,params);state.reset();params.set("velocity",float3{0,0,.4f});
        for(int frame=0;frame<1800;++frame){bindPose(eight,pose);eightController->solve(eight,params,pose,1.f/60,state);}
        std::printf("Eight leg ceiling: %.3f %.3f %.3f normal %.3f error %.3f supports %d\n",state.position.x,state.position.y,state.position.z,state.normal.y,state.report.footError,state.report.supports);check(state.normal.y<-.99f&&state.report.attached,"eight leg spider completes floor wall ceiling with reachable support");
        auto dynamicSettings=settings;dynamicSettings.set("world",Json::fromBool(true));dynamicSettings.set("obstacles",Json::array());auto dynamic=SurfaceLocomotion::compile(spider,dynamicSettings,params);
        auto environment=std::make_shared<AnimationEnvironment>();mat4 platform;bool present=true;
        environment->raycast=[&](float3 a,float3 b,IKHit& h){bool ok=present&&ikRayBox(a,b,{-2,-.5f,-2},{2,0,2},platform,h);if(ok)h.surface=42;return ok;};
        environment->sphereContact=[&](float3 c,float r,IKHit& h){bool ok=present&&ikSphereOBB(c,r,{-2,-.5f,-2},{2,0,2},platform,h);if(ok)h.surface=42;return ok;};
        environment->surfaceTransform=[&](uint64_t id,mat4& frame){if(!present||id!=42)return false;frame=platform;return true;};params.environment=environment;params.set("velocity",float3{});state.reset();bindPose(spider,pose);dynamic->solve(spider,params,pose,0,state);check(state.report.attached,"spider acquires a scene object's collider");auto initialFeet=state.legs;
        for(int frame=1;frame<=120;++frame){platform=mat4::translate({float(frame)*.01f,float(frame)*.002f,0})*mat4::rotateY(float(frame)*.005f)*mat4::rotateZ(float(frame)*.001f);bindPose(spider,pose);dynamic->solve(spider,params,pose,1.f/60,state);}
        check(state.report.attached&&state.report.footError<.01f,"translating rotating tilting support keeps spider attached");check(length(state.position-platform.transformPoint({0,.5f,0}))<.01f,"body rides the dynamic support frame");
        for(size_t i=0;i<state.legs.size();++i)check(length(platform.inverse().transformPoint(state.legs[i].anchor)-initialFeet[i].anchor)<.001f,"feet retain local object anchors without skating");
        params.set("velocity",float3{0,0,.3f});bool dynamicStep=false;for(int frame=1;frame<=150;++frame){platform=mat4::translate({1.2f+float(frame)*.001f,.24f,0})*mat4::rotateY(.6f+float(frame)*.001f)*mat4::rotateZ(.12f);bindPose(spider,pose);dynamic->solve(spider,params,pose,1.f/60,state);dynamicStep|=state.report.stepping>0;}check(dynamicStep&&state.report.attached,"spider walks while its support moves");
        present=false;bindPose(spider,pose);dynamic->solve(spider,params,pose,1.f/60,state);check(!state.report.attached&&state.report.supports==0,"removed scene object releases body and all anchors");
        present=true;platform={};params.set("velocity",float3{});dynamicSettings.set("followSurface",Json::fromBool(false));dynamic=SurfaceLocomotion::compile(spider,dynamicSettings,params);state.reset();bindPose(spider,pose);dynamic->solve(spider,params,pose,0,state);platform=mat4::translate({.1f,0,0});environment->modelToWorld=platform;bindPose(spider,pose);dynamic->solve(spider,params,pose,1.f/60,state);check(near(state.position.x,.1f),"authoritative host transport is not applied twice when followSurface is off");params.environment.reset();

        // Disabled-leg gait + pre-IK body sag/tilt (anatomy support loss integration).
        AnimationParameters limpParams;
        limpParams.set("velocity",float3{0,0,.28f});limpParams.set("adhesion",1.f);limpParams.set("reset",0.f);
        limpParams.set("clearanceScale",1.f);limpParams.set("bodyTilt",float3{0,0,0});
        Json limpLegs=Json::array();
        for(int i=0;i<8;++i){
            const int h=1+i*3;
            const std::string enKey="leg"+std::to_string(i);
            limpParams.set(enKey,1.f);
            auto l=Json::object();
            l.set("hip",Json::string(eight.nodes[size_t(h)].name));
            l.set("knee",Json::string(eight.nodes[size_t(h+1)].name));
            l.set("foot",Json::string(eight.nodes[size_t(h+2)].name));
            l.set("enabledParameter",Json::string(enKey));
            limpLegs.push(l);
        }
        auto limpSettings=parse(R"({"op":"surfaceLocomotion","bone":"body","velocity":"velocity","adhesion":"adhesion","resetParameter":"reset","clearanceScaleParameter":"clearanceScale","bodyTiltParameter":"bodyTilt","clearance":0.5,"probe":0.8,"stepDistance":0.18,"stepDuration":0.18,"stepHeight":0.12,"minSupport":4,"maxSwing":2,"world":false,"obstacles":[{"kind":"plane","normal":[0,1,0]}]})");
        limpSettings.set("legs",limpLegs);
        auto limpController=SurfaceLocomotion::compile(eight,limpSettings,limpParams);
        state.reset();bindPose(eight,pose);limpController->solve(eight,limpParams,pose,0,state);
        check(state.report.attached&&state.report.supports==8,"eight-leg spider initializes all 8 enabled supports");
        // Disable 2 legs on one side and apply pre-IK sag + roll/pitch tilt.
        limpParams.set("leg0",0.f);limpParams.set("leg2",0.f);
        limpParams.set("clearanceScale",0.78f);
        limpParams.set("bodyTilt",float3{0.05f,0.f,-0.16f});
        const float startZ=state.position.z;
        for(int frame=0;frame<180;++frame){
            bindPose(eight,pose);
            const auto prevLegs=state.legs;
            limpController->solve(eight,limpParams,pose,1.f/60,state);
            check(!state.legs[0].planted&&!state.legs[0].swing&&!state.legs[2].planted&&!state.legs[2].swing,"disabled legs stay excluded from stance and swing");
            check(state.report.supports>=4&&state.report.supports<=6,"amputated 6-leg gait preserves minSupport budget");
            for(size_t i=0;i<prevLegs.size();++i)if(i!=0&&i!=2&&prevLegs[i].planted&&!prevLegs[i].swing&&state.legs[i].planted&&!state.legs[i].swing)check(length(state.legs[i].anchor-prevLegs[i].anchor)<1e-5f,"surviving stance feet remain locked under body sag and tilt");
        }
        check(state.report.attached&&state.report.footError<.015f,"pre-IK sag and tilt keep surviving feet locked to surface");
        check(state.position.z>startZ+.4f,"spider continues advancing on 6 surviving legs");
        check(state.position.y<.44f,"clearanceScaleParameter sags body clearance smoothly");
        check(dot(pose[0].r.rotate({0,1,0}),float3{0,1,0})<.995f,"bodyTiltParameter tilts body orientation prior to IK");
        // Disable 3 more legs -> only 3 alive (< minSupport=4) -> loses attachment and halts.
        limpParams.set("leg4",0.f);limpParams.set("leg6",0.f);limpParams.set("leg1",0.f);
        const float freezeZ=state.position.z;
        for(int frame=0;frame<20;++frame){bindPose(eight,pose);limpController->solve(eight,limpParams,pose,1.f/60,state);}
        check(!state.report.attached&&state.report.supports<=3,"losing support below minSupport detaches spider cleanly");
        check(std::abs(state.position.z-freezeZ)<.02f,"detached spider halts forward motor advance");
        bool badParamRejected=false;
        try{auto bad=limpSettings;bad.set("clearanceScaleParameter",Json::string("missing_param"));SurfaceLocomotion::compile(eight,bad,limpParams);}catch(...){badParamRejected=true;}
        check(badParamRejected,"unknown clearanceScaleParameter rejected at compile");
    }
