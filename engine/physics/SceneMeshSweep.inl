// Included by Scene.cpp inside aiverse::physics.
// GPU-TWIN: exempt — Box3D tree queries, filter and pose orchestration.
// MeshSweep.inl shares the triangle advancement kernel with the GPU.
namespace {
// Peak angular speed for shortest-arc normalized quaternion interpolation.
float sweepTurn(b3Quat a,b3Quat b){
    float cosine=std::min(1.f,std::abs(b3DotQuat(a,b)));
    return 4.f*std::sqrt((1-cosine)/(1+cosine));
}

struct SweepBody {
    b3BodyId id;
    b3Transform start,end;
    const std::vector<b3Vec3>& from;
    const std::vector<b3Vec3>& to;
    const std::vector<int32_t>& indices;
    b3ShapeId shape;
    float inverseMass,invDt;
    int limit;
    MeshImpactPolicy policy;
    float travel=0, curvature=0, rotationalTravel=0;
    b3AABB bounds{};
    b3AABB localBounds{};
    float elapsed=0;
    int hits=0;
    bool blocked=false;
    bool guarding() const { return exhausted() && policy==MeshImpactPolicy::Continue; }
    bool fixed() const { return blocked || (exhausted() && !guarding()); }
    bool canAdvance() const { return !fixed() && (inverseMass>0 || &from!=&to); }
    void block(){
        if(!inverseMass && &from==&to)return;
        blocked=true;
        end=start;
    }
    // GPU-TWIN: exempt — per-body loop bound only.
    bool exhausted() const { return inverseMass>0 && hits>=limit; }

    void advance(float f,float time){
        if(blocked)return;
        start=at(f);
        elapsed=time;
    }
    void project(float remaining){
        ++hits;
        end=start;
        // The last impulse has already been applied to both participants.
        if(exhausted()){
            if(policy==MeshImpactPolicy::Stop){
                b3Body_SetLinearVelocity(id,b3Vec3_zero);
                b3Body_SetAngularVelocity(id,b3Vec3_zero);
            }
            if(policy!=MeshImpactPolicy::Continue)return;
            // Continue projects a candidate path. Further sweeps can only shorten it.
        }
        end.p=b3MulAdd(start.p,remaining,b3Body_GetLinearVelocity(id));
        b3Vec3 w=b3Body_GetAngularVelocity(id);
        float speed=b3Length(w);
        if(speed>1e-6f)
            end.q=b3NormalizeQuat(b3MulQuat(b3MakeQuatFromAxisAngle(b3Normalize(w),speed*remaining),start.q));
    }

    b3Transform at(float t) const {
        return {b3Lerp(start.p,end.p,t),b3NLerp(start.q,end.q,t)};
    }
    void prepare(){
        if(guarding()){
            localBounds=b3MakeAABB(to.data(),int(to.size()),0);
            if(&from!=&to)localBounds=b3AABB_Union(localBounds,b3MakeAABB(from.data(),int(from.size()),0));
        }
        float radius=0,edit=0;
        for(size_t i=0;i<to.size();++i){
            radius=std::max({radius,b3Length(from[i]),b3Length(to[i])});
            edit=std::max(edit,b3Length(b3Sub(to[i],from[i])));
        }
        // Upper bounds on angular speed and acceleration for shortest NLerp.
        float omega=sweepTurn(start.q,end.q);
        rotationalTravel=omega*radius;
        travel=rotationalTravel+edit+b3Length(b3Sub(end.p,start.p));
        curvature=2*omega*(omega*radius+edit);
        bounds=b3AABB_Inflate(b3AABB_Union({start.p,start.p},{end.p,end.p}),radius+.001f);
    }
    void triangle(size_t base,float t,b3Vec3* out) const {
        auto pose=at(t);
        for(int i=0;i<3;++i){
            int k=indices[base+i];
            out[i]=b3TransformPoint(pose,b3Lerp(from[k],to[k],blocked?elapsed:elapsed+(1-elapsed)*t));
        }
    }
};

// The world step already integrated the convex body. Keep its original
// centre-of-mass sweep until a guard actually truncates that trajectory.
struct ConvexPath {
    b3BodyId id;
    b3ShapeId shape;
    b3Sweep sweep;
    b3AABB bounds;
    float radius;
    const b3WorldTransform* samples;
    const b3CurveSample* curves;
    int count;
    float cutoff=1;
    bool stopped=false;

    b3Sweep segment(int k) const {
        auto part=sweep;
        if(k>0){
            part.c1=b3TransformPoint(samples[k-1],sweep.localCenter);
            part.q1=samples[k-1].q;
        }
        if(k+1<count||cutoff<1){
            part.c2=b3TransformPoint(samples[k],sweep.localCenter);
            part.q2=samples[k].q;
        }
        return part;
    }

    static b3Vec3 center(const b3Sweep& part,b3Vec3 bend,float u){
        return b3MulAdd(b3Lerp(part.c1,part.c2,u),u*(1-u),bend);
    }

    b3Vec3 bend(int k) const { return curves?curves[k].bend:b3Vec3{}; }

    void stop(float time){
        int k=std::min(count-1,int(time*count));
        auto part=segment(k);
        float u=std::clamp(time*count-k,0.f,1.f);
        if(cutoff<1&&time>=cutoff){
            sweep.c1=sweep.c2;
            sweep.q1=sweep.q2;
        }else{
            sweep.c1=sweep.c2=center(part,bend(k),u);
            sweep.q1=sweep.q2=b3NLerp(part.q1,part.q2,u);
        }
        cutoff=1;
        curves=nullptr;
        count=1;
        stopped=true;
    }
};

struct SweepHit {
    SweepBody *a,*b;
    float time=1;
    b3Vec3 normal{};
    size_t ia=0,ib=0;
    b3Vec3 point{};
    float score=1e30f;
    ConvexPath* convex=nullptr;
};

// Prefer a centred witness for broad face contacts. A single arbitrary
// extreme vertex from GJK can turn a head-on impact into a spin.
b3Vec3 witness(const b3Vec3* a,const b3Vec3* b,b3Vec3 target){
    auto closest=[](const b3Vec3* x,const b3Vec3* y,int n){
        b3DistanceInput input{};
        input.proxyA={x,3,0};
        input.proxyB={y,n,0};
        input.transform=b3Transform_identity;
        b3SimplexCache cache{};
        return b3ShapeDistance(&input,&cache,nullptr,0);
    };
    auto pair=closest(a,b,3);
    auto pa=closest(a,&target,1).pointA,pb=closest(b,&target,1).pointA;
    if(b3Length(b3Sub(pa,pb))<=pair.distance+1e-5f)return b3Lerp(pa,pb,.5f);
    return b3Lerp(pair.pointA,pair.pointB,.5f);
}

// Interpolate the velocity of the authored displacement at the contact.
b3Vec3 editVelocity(const SweepBody& body,size_t base,b3Vec3 point,float t){
    if(&body.from==&body.to)return {};
    b3Vec3 tri[3],v[3];
    body.triangle(base,t,tri);
    for(int i=0;i<3;++i){
        auto k=body.indices[base+i];
        v[i]=b3Sub(body.to[k],body.from[k]);
    }
    auto x=b3Sub(tri[1],tri[0]),y=b3Sub(tri[2],tri[0]),r=b3Sub(point,tri[0]);
    auto n=b3Cross(x,y);
    float d=b3LengthSquared(n);
    if(d<1e-18f)return {};
    float u=std::clamp(b3Dot(b3Cross(r,y),n)/d,0.f,1.f);
    float w=std::clamp(b3Dot(b3Cross(x,r),n)/d,0.f,1.f-u);
    auto local=b3MulAdd(b3MulAdd(v[0],u,b3Sub(v[1],v[0])),w,b3Sub(v[2],v[0]));
    return b3MulSV(body.invDt,b3RotateVector(body.at(t).q,local));
}

b3Vec3 surfaceVelocity(const SweepBody& body,size_t base,b3Vec3 point,float t){
    if(body.blocked)return {};
    if(body.fixed())return editVelocity(body,base,point,t);
    auto r=b3Sub(point,body.at(t).p);
    auto spin=b3Cross(b3Body_GetAngularVelocity(body.id),r);
    return b3Add(b3Body_GetLinearVelocity(body.id),b3Add(spin,editVelocity(body,base,point,t)));
}

struct SweepSegment {
    SweepHit& hit;
    float t0,t1,skin;
    size_t index=0;
    b3Vec3 p[6],q[6];

    b3AABB load(const SweepBody& body,size_t base,int offset){
        body.triangle(base,t0,p+offset);
        body.triangle(base,t1,q+offset);
        return b3AABB_Union(b3MakeAABB(p+offset,3,skin),b3MakeAABB(q+offset,3,skin));
    }
    static bool visit(int,uint64_t other,void* context){
        auto& s=*static_cast<SweepSegment*>(context);
        s.load(*s.hit.b,other,3);
        b3Vec3 axis;
        float f=meshSweep(s.p,s.q,s.skin,axis);
        float time=s.t0+f*(s.t1-s.t0);
        if(f<1 && time<=s.hit.time && b3LengthSquared(axis)>.99f){
            auto& h=s.hit;
            b3Vec3 a[3],b[3];
            h.a->triangle(s.index,time,a);
            h.b->triangle(other,time,b);
            auto centre=b3Lerp(h.a->at(time).p,h.b->at(time).p,.5f);
            auto point=witness(a,b,centre);
            // A rotating triangle can have an approaching far corner even
            // while the actual witness separates. Don't spend another hit
            // on a resting contact at the start of the remaining interval.
            auto va=surfaceVelocity(*h.a,s.index,point,time);
            auto vb=surfaceVelocity(*h.b,other,point,time);
            if(b3Dot(b3Sub(vb,va),axis)>=-1e-5f)return true;
            float score=b3LengthSquared(b3Sub(point,centre));
            if(time<h.time||score<h.score)
                h={h.a,h.b,time,axis,s.index,size_t(other),point,score};
        }
        return true;
    }
};

SweepHit firstImpact(SweepBody& a,SweepBody& b){
    SweepHit hit{&a,&b};
    // Linear interpolation error <= max |x''| h² / 8. Retain the residual
    // as a margin even if an unusually large rotating asset reaches the cap.
    float curve=a.curvature+b.curvature;
    int count=int(std::clamp(std::ceil(std::sqrt(curve/.004f)),1.f,128.f));
    float skin=.0001f+curve/(8*count*count);
    for(int k=0;k<count && hit.time==1;++k){
        SweepSegment s{hit,float(k)/count,float(k+1)/count,skin,0,{},{}};
        auto tree=b3DynamicTree_Create(int(b.indices.size()/3));
        for(size_t j=0;j<b.indices.size();j+=3)
            b3DynamicTree_CreateProxy(&tree,s.load(b,j,3),1,j);
        for(;s.index<a.indices.size();s.index+=3)
            b3DynamicTree_Query(&tree,s.load(a,s.index,0),1,false,SweepSegment::visit,&s);
        b3DynamicTree_Destroy(&tree);
    }
    return hit;
}

// GPU-TWIN: exempt — dispatch native Box3D broad-phase and TOI queries.
// A static convex obstacle cannot respond to a mesh moving after the world
// step. Enclose each editing triangle by the largest remaining vertex edit.
struct ConvexGuard {
    SweepBody& body;
    SweepHit& next;
    // GPU-TWIN: exempt — bounded dispatch of existing native Box3D TOI.
    // Bound curved COM motion by padded chords. Bound the rotation
    // around its midpoint so a thin blade crossing and leaving between the
    // endpoints cannot be rejected as separated by a translational TOI.
    void moving(ConvexPath& path,float elapsed){
        if((body.blocked&&path.stopped)||!b3AABB_Overlaps(body.bounds,path.bounds))return;
        b3TOIInput input{};
        if(!b3Shape_GetMeshGuardProxy(body.shape,path.shape,&input.proxyA))return;
        // Fast-body CCD uses the original full sweep until TOI, then holds
        // the corrected pose. Stretching that sweep to tick end changes hits.
        if(path.cutoff<1){
            float split=std::max(0.f,(path.cutoff-elapsed)/(1-elapsed));
            if(split>0)interval(path,path.segment(0),{},input,elapsed,0,split,elapsed,path.cutoff);
            if(split<next.time){
                auto held=path.sweep;
                held.c1=held.c2;
                held.q1=held.q2;
                interval(path,held,{},input,elapsed,split,1,0,1);
            }
            return;
        }
        // Intersect each solver interval with the unconsumed part of the tick.
        // next.time and body.at use remainder time, deformation uses absolute time.
        for(int k=0;k<path.count;++k){
            float begin=std::max(elapsed,float(k)/path.count),end=float(k+1)/path.count;
            if(begin>=end)continue;
            float first=(begin-elapsed)/(1-elapsed),last=(end-elapsed)/(1-elapsed);
            if(first>=next.time)break;
            interval(path,path.segment(k),path.bend(k),input,elapsed,first,last,std::clamp(begin*path.count-k,0.f,1.f));
        }
    }

    void interval(ConvexPath& path,const b3Sweep& sweep,b3Vec3 bend,b3TOIInput& input,float elapsed,float first,float last,float offset,float limit=1){
        float width=limit-offset;
        float turn=path.radius*sweepTurn(sweep.q1,sweep.q2)*width+body.rotationalTravel*(last-first);
        // The maximum distance from a quadratic to its chord over width w
        // is |bend|*w^2/4. Keep that margin even at the subdivision cap.
        float deviation=.25f*b3Length(bend)*width*width;
        float splits=std::max(turn/(2*B3_LINEAR_SLOP),std::sqrt(deviation/(.25f*B3_LINEAR_SLOP)));
        int count=int(std::clamp(std::ceil(splits),1.f,128.f));
        float padding=2*B3_LINEAR_SLOP+turn/(2*count)+deviation/(count*count);
        for(int step=0;step<count;++step){
            float a=float(step)/count,b=float(step+1)/count;
            float lo=first+(last-first)*a,hi=first+(last-first)*b;
            if(lo>=next.time)break;
            if(hi<=lo)continue;
            float t0=elapsed+(1-elapsed)*lo,t1=elapsed+(1-elapsed)*hi;
            float u=offset+width*a,v=offset+width*b;
            auto qa=b3NLerp(sweep.q1,sweep.q2,(u+v)*.5f);
            auto qb=body.at((lo+hi)*.5f).q;
            input.sweepA={sweep.localCenter,ConvexPath::center(sweep,bend,u),ConvexPath::center(sweep,bend,v),qa,qa};
            input.sweepB={{},body.at(lo).p,body.at(hi).p,qb,qb};
            if(body.blocked)t0=t1=body.elapsed;
            // Relative COM chord in the frozen midpoint mesh frame. The native
            // AABB query includes the same rotation and curvature margins as TOI.
            b3Vec3 chord[]={
                b3InvRotateVector(qb,b3Sub(input.sweepA.c1,input.sweepB.c1)),
                b3InvRotateVector(qb,b3Sub(input.sweepA.c2,input.sweepB.c2))
            };
            auto query=b3MakeAABB(chord,2,path.radius+padding);
            if(!b3AABB_Overlaps(query,body.localBounds))continue;
            for(size_t base=0;base<body.indices.size();base+=3){
                b3Vec3 vertices[3];
                float edit=0;
                for(int i=0;i<3;++i){
                    auto k=body.indices[base+i];
                    vertices[i]=b3Lerp(body.from[k],body.to[k],(t0+t1)*.5f);
                    edit=std::max(edit,b3Length(b3Sub(body.to[k],body.from[k]))*(t1-t0)*.5f);
                }
                if(!b3AABB_Overlaps(query,b3MakeAABB(vertices,3,edit)))continue;
                input.proxyB={vertices,3,padding+edit};
                input.maxFraction=std::min(1.f,(next.time-lo)/(hi-lo));
                auto hit=b3TimeOfImpact(&input);
                if(hit.state==b3_toiStateSeparated)continue;
                float f=hit.state==b3_toiStateHit?std::clamp(hit.fraction,0.f,1.f):0.f;
                float t=lo+(hi-lo)*f;
                if(t<next.time){
                    next={&body,nullptr,t};
                    next.convex=&path;
                }
                if(next.time<=lo)return;
            }
        }
    }

    static bool visit(b3ShapeId obstacle,void* context){
        auto& guard=*static_cast<ConvexGuard*>(context);
        auto& body=guard.body;
        b3TOIInput input{};
        if(!b3Shape_GetMeshGuardProxy(body.shape,obstacle,&input.proxyA))return true;
        auto pose=b3Body_GetTransform(b3Shape_GetBody(obstacle));
        input.sweepA={{},pose.p,pose.p,pose.q,pose.q};
        input.sweepB={{},body.start.p,body.end.p,body.start.q,body.end.q};
        for(size_t base=0;base<body.indices.size();base+=3){
            b3Vec3 vertices[3];
            float radius=0;
            for(int i=0;i<3;++i){
                auto k=body.indices[base+i];
                vertices[i]=b3Lerp(body.from[k],body.to[k],body.elapsed);
                radius=std::max(radius,b3Length(b3Sub(vertices[i],body.to[k])));
            }
            // Native TOI subtracts linear slop from the combined radius.
            input.proxyB={vertices,3,radius+2*B3_LINEAR_SLOP};
            input.maxFraction=guard.next.time;
            auto hit=b3TimeOfImpact(&input);
            if(hit.state==b3_toiStateSeparated)continue;
            float t=hit.state==b3_toiStateHit?std::clamp(hit.fraction,0.f,1.f):0.f;
            if(t<guard.next.time)guard.next={&body,nullptr,t};
            if(t==0)return false;
        }
        return true;
    }
};

b3Vec3 resolveImpact(const SweepHit& h,float threshold){
    auto& a=*h.a;auto& b=*h.b;
    for(auto* body:{&a,&b})if(body->inverseMass)
        b3Body_SetTransform(body->id,body->start.p,body->start.q);
    auto va=surfaceVelocity(a,h.ia,h.point,0);
    auto vb=surfaceVelocity(b,h.ib,h.point,0);
    auto relative=b3Sub(vb,va);
    float bounce=b3Dot(relative,h.normal)<-threshold?
        std::max(b3Shape_GetRestitution(a.shape),b3Shape_GetRestitution(b.shape)):0.f;
    float friction=std::sqrt(b3Shape_GetFriction(a.shape)*b3Shape_GetFriction(b.shape));
    auto impulse=meshImpactImpulse(relative,h.normal,b3Sub(h.point,a.start.p),b3Sub(h.point,b.start.p),
        a.inverseMass+b.inverseMass,b3Body_GetWorldInverseRotationalInertia(a.id).cx.x,
        b3Body_GetWorldInverseRotationalInertia(b.id).cx.x,bounce,friction);
    if(a.inverseMass)b3Body_ApplyLinearImpulse(a.id,b3Neg(impulse),h.point,true);
    if(b.inverseMass)b3Body_ApplyLinearImpulse(b.id,impulse,h.point,true);
    return impulse;
}
}

void Scene::finishMeshSweeps(const std::vector<b3WorldTransform*>& traces,
                          const std::vector<b3CurveSample*>& curves,
                          const std::vector<b3WorldTransform>& starts,int intervals){
    std::vector<SweepBody> bodies;
    for(auto& cell:slots_){
        auto* body=ecs_.tryGetConst<SceneBody>(cell.entity);
        auto* s=ecs_.tryGetConst<MeshSweepState>(cell.entity);
        if(!body||!s||s->indices.empty()||!b3Body_IsEnabled(body->id))continue;
        b3ShapeId shape=b3_nullShapeId;
        if(b3Body_GetShapes(body->id,&shape,1)!=1)continue;
        bodies.push_back({body->id,s->start,b3Body_GetTransform(body->id),s->previous.empty()?s->vertices:s->previous,
                          s->vertices,s->indices,shape,
                          body->motion==Motion::Dynamic?1.f/b3Body_GetMass(body->id):0.f,1.f/dt(),s->meshImpactLimit,s->meshImpactPolicy});
    }
    meshImpacts_.clear();
    std::vector<SweepBody*> order;
    for(auto& body:bodies)order.push_back(&body);
    std::vector<ConvexPath> obstacles;
    bool collected=false;
    float elapsed=0;
    while(elapsed<1 && order.size()>1){
        for(auto* body:order)body->prepare();
        std::stable_sort(order.begin(),order.end(),[](auto* a,auto* b){
            return a->bounds.lowerBound.x<b->bounds.lowerBound.x;
        });
        SweepHit next{};
        for(auto& body:bodies)if(body.guarding()){
            // Build only on actual exhaustion. The world tree's final AABBs
            // cannot find a collider that crossed the mesh and moved away.
            if(!collected){
                collected=true;
                for(auto& cell:slots_){
                    auto* ob=ecs_.tryGetConst<SceneBody>(cell.entity);
                    if(!ob||cell.mesh||ob->motion==Motion::Static||!b3Body_IsEnabled(ob->id))continue;
                    const auto bodyId=ob->id;
                    b3ShapeId shape=b3_nullShapeId;
                    if(b3Body_GetShapes(bodyId,&shape,1)!=1||b3Shape_IsSensor(shape))continue;
                    const auto start=size_t(bodyId.index1)<=starts.size()?starts[bodyId.index1-1]:b3Body_GetTransform(bodyId);
                    auto end=b3Body_GetTransform(bodyId);
                    auto local=b3Body_GetLocalCenter(bodyId);
                    b3Sweep sweep{local,b3TransformPoint(start,local),b3TransformPoint(end,local),start.q,end.q};
                    auto box=b3Shape_GetAABB(shape);
                    float radius=b3Length(b3AABB_Extents(box))+b3Length(b3Sub(b3AABB_Center(box),sweep.c2));
                    auto bounds=b3AABB_Inflate(b3AABB_Union({sweep.c1,sweep.c1},{sweep.c2,sweep.c2}),radius+2*B3_LINEAR_SLOP);
                    auto samples=traces.empty()?nullptr:traces[bodyId.index1-1];
                    int count=samples?intervals:1;
                    float cutoff=1;
                    auto trace=curves.empty()?nullptr:curves[bodyId.index1-1];
                    if(trace&&trace->stopFraction>0&&trace->stopFraction<1){
                        cutoff=trace->stopFraction;
                        // segment(0) uses the uncorrected endpoint for native time.
                        samples+=count-1;
                        count=1;
                    }else if(samples){
                        auto& last=samples[count-1];
                        if(b3LengthSquared(b3Sub(last.p,end.p))>1e-12f ||
                           std::abs(b3DotQuat(last.q,end.q))<.999999f)count=1;
                    }
                    for(int i=0;i<count-1;++i){
                        auto c=b3TransformPoint(samples[i],local);
                        bounds=b3AABB_Union(bounds,b3AABB_Inflate({c,c},radius+2*B3_LINEAR_SLOP));
                    }
                    auto curve=count>1?trace:nullptr;
                    if(curve){
                        float margin=0;
                        for(int i=0;i<count;++i)margin=std::max(margin,b3LengthSquared(curve[i].bend));
                        bounds=b3AABB_Inflate(bounds,.25f*std::sqrt(margin));
                    }
                    obstacles.push_back({bodyId,shape,sweep,bounds,radius,samples,curve,count,cutoff});
                }
            }
            ConvexGuard guard{body,next};
            for(auto& path:obstacles)guard.moving(path,elapsed);
            if(body.blocked||body.travel<=0||next.time<=0)continue;
            auto filter=b3Shape_GetFilter(body.shape);
            b3World_OverlapAABB_Static(world(),b3AABB_Inflate(body.bounds,2*B3_LINEAR_SLOP),
                {filter.categoryBits,filter.maskBits,0,nullptr},ConvexGuard::visit,&guard);
        }
        for(size_t i=0;i<order.size();++i)for(size_t j=i+1;j<order.size();++j){
            auto& a=*order[i];auto& b=*order[j];
            if(b.bounds.lowerBound.x>a.bounds.upperBound.x)break;
            if(!(a.inverseMass+b.inverseMass)||!(a.travel+b.travel)||
               (!a.canAdvance()&&!b.canAdvance())||
               ((a.exhausted()||b.exhausted())&&!a.guarding()&&!b.guarding()&&!a.blocked&&!b.blocked)||
               !b3AABB_Overlaps(a.bounds,b.bounds)||!b3Shape_CanSweepMeshPair(a.shape,b.shape))continue;
            auto hit=firstImpact(a,b);
            if(hit.time<next.time)next=hit;
        }
        if(!next.a)break;
        elapsed+=(1-elapsed)*next.time;
        for(auto& body:bodies)body.advance(next.time,elapsed);
        // Merge guard queries into the same TOI order as real impulses.
        // Each guard freezes at least one new trajectory, so it cannot loop
        // on a zero-time contact. Keep the final velocity for the next tick.
        if(!next.b||next.a->guarding()||next.b->guarding()||next.a->blocked||next.b->blocked){
            if(next.convex)next.convex->stop(elapsed);
            next.a->block();
            if(next.b)next.b->block();
            continue;
        }
        auto impulse=resolveImpact(next,b3World_GetRestitutionThreshold(world()));
        for(auto* body:{next.a,next.b})if(body->inverseMass)
            body->project(dt()*(1-elapsed));
        meshImpacts_.push_back({handleOf(next.a->id),handleOf(next.b->id),next.point,next.normal,impulse,elapsed,
            next.a->exhausted()?next.a->policy:MeshImpactPolicy::None,
            next.b->exhausted()?next.b->policy:MeshImpactPolicy::None});
    }
    auto publish=[&](b3BodyId native,b3Transform pose){
        b3Body_SetTransform(native,pose.p,pose.q);
        b3Body_SetAwake(native,true);
        auto id=handleOf(native);
        auto moved=std::find_if(moved_.begin(),moved_.end(),[id](auto& e){return e.body==id;});
        if(moved==moved_.end())moved_.push_back({id,false});
        else *moved={id,false};
    };
    for(auto& path:obstacles)if(path.stopped)publish(path.id,b3GetSweepTransform(&path.sweep,0));
    for(auto& body:bodies)if(body.hits||(body.blocked&&body.inverseMass>0))publish(body.id,body.end);
    // Clamping just the pose would leave the final recooked vertices on
    // the far side of the barrier. Retry the rest of the edit next tick.
    for(auto& body:bodies)if(body.blocked && &body.from!=&body.to){
        auto h=handleOf(body.id);
        auto* s=ecs_.tryGet<MeshSweepState>(entity(h));
        if(!s)continue;
        auto clipped=body.from;
        for(size_t i=0;i<clipped.size();++i)
            clipped[i]=b3Lerp(body.from[i],body.to[i],body.elapsed);
        auto target=body.to;
        if(replaceMesh(h,clipped,s->indices)||replaceMesh(h,body.from,s->indices))
            s->deferred=std::move(target);
    }
    ecs_.eachExisting<MeshSweepState>([](Entity,MeshSweepState& s){s.previous.clear();});
}
