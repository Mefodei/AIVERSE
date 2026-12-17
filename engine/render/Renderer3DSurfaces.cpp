#include "Renderer3D.h"
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <utility>

namespace aiverse::render {

// ---- Shared surface G-buffer (rt/materials stage 3, SurfaceGBuffer.h).
bool Renderer3D::prepareAoMotionRows(const hybrid::HybridAoMotionRasterRequest& request) {
    aoMotionRows_.clear();aoMotionPreviousPoses_.clear();
    for(auto& it:modelItems_)it.opaqueAoMotionRow=0;
    if(!request.valid()||modelItems_.size()>request.maxRows||!aoMotionNextSurfaceId_)return false;
    const auto viewKey=std::make_pair(request.world,request.camera);
    auto view=aoMotionViews_.find(viewKey);
    if(view==aoMotionViews_.end()){
        if(aoMotionViews_.size()>=4)aoMotionViews_.erase(aoMotionViews_.begin());
        view=aoMotionViews_.try_emplace(viewKey).first;
    }
    auto& history=view->second;
    const bool consecutive=history.epoch==request.epoch&&history.revision==request.sceneRevision&&
        history.sequence!=UINT64_MAX&&request.sequence==history.sequence+1;
    decltype(history.previous) current;
    auto affine=[](const mat4& a){
        for(float x:a.m)if(!std::isfinite(x))return false;
        if(std::abs(a.at(3,0))>1e-5f||std::abs(a.at(3,1))>1e-5f||std::abs(a.at(3,2))>1e-5f||std::abs(a.at(3,3)-1)>1e-5f)return false;
        const float3 x{a.m[0],a.m[1],a.m[2]},y{a.m[4],a.m[5],a.m[6]},z{a.m[8],a.m[9],a.m[10]};
        return std::abs(dot(x,cross(y,z)))>1e-8f;
    };
    auto properRigid=[&](const mat4& a){
        if(!affine(a))return false;
        const float3 x{a.m[0],a.m[1],a.m[2]},y{a.m[4],a.m[5],a.m[6]},z{a.m[8],a.m[9],a.m[10]};
        return std::abs(dot(x,x)-1)<1e-3f&&std::abs(dot(y,y)-1)<1e-3f&&std::abs(dot(z,z)-1)<1e-3f&&
            std::abs(dot(x,y))<1e-3f&&std::abs(dot(x,z))<1e-3f&&std::abs(dot(y,z))<1e-3f&&dot(x,cross(y,z))>0.999f;
    };
    uint32_t deformedCount=0;
    for(auto& it:modelItems_){
        const bool deformed=it.joints>=0||it.baked||it.morph>=0;
        if(!it.motionPersistentId||it.motionNodeIndex<0||(!it.rigid&&!deformed)||!it.inView||!it.model||!it.prim||!it.mat||
           it.vertexOverride.valid()||it.displacedVertexSource||
           it.model->geometry||it.gpuIndexed.valid()||it.gpuLodAvailable||it.paletteMaterials||it.materialRole||it.shadowRole==2||
           it.gi||it.mat->shaderGraph||it.mat->transparent||it.mat->alpha!=AlphaMode::Opaque||
           (it.flags&kDrawTransparent)||it.tint.w<0.99f||it.dissolve>0||it.lodThreshold<1||it.lodInvert||!it.indexCount||!affine(it.world))continue;
        if(!deformed&&it.prim->morphTargets)continue;
        std::shared_ptr<AoMotionDeformedPose> deformation;
        if(deformed){
            // Reuse the exact current palette/sparse channel ABI. Normal-map
            // filtering, graph displacement and material variants with
            // conflicting U6/U7 remain raw AO rather than approximating.
            if(!request.includeDeformed||deformedCount>=request.maxDeformedRows||it.mat->normalTex>=0||it.mat->doubleSided||
               dynamicGiAtlas_.valid()||modelEnvironment_.valid()||it.prim->jointPalette.size()>80||
               (it.baked&&(!it.model->baked.tex.valid()||it.joints>=0)))continue;
            deformation=std::make_shared<AoMotionDeformedPose>();
            auto& d=*deformation;d.skinned=it.joints>=0;d.baked=it.baked;d.morphed=it.morph>=0;
            std::memcpy(d.pose.world,it.world.m,sizeof d.pose.world);
            d.pose.flags[0]=1.f;
            if(d.skinned){
                if(size_t(it.joints)+960>jointData_.size())continue;
                std::memcpy(d.pose.joints,jointData_.data()+it.joints,sizeof d.pose.joints);
                bool valid=true;for(float x:d.pose.joints)if(!std::isfinite(x))valid=false;
                if(!valid)continue;
            }
            if(d.baked){
                d.bakedAtlas=it.model->baked.tex;
                if(!(it.anim.x>=0&&it.anim.y>=0&&it.anim.x<float(it.model->baked.rows)&&it.anim.y<float(it.model->baked.rows)&&it.anim.z>=0&&it.anim.z<=1))continue;
                d.pose.anim[0]=it.anim.x;d.pose.anim[1]=it.anim.y;d.pose.anim[2]=it.anim.z;d.pose.anim[3]=it.anim.w;
            }
            if(d.morphed){
                if(it.prim->morphTargets<=0||it.prim->morphTargets>64||!it.model->morphTex.valid()||it.model->morphTexWidth<=0||size_t(it.morph)+129>morphData_.size())continue;
                d.morphAtlas=it.model->morphTex;
                auto* m=d.morph.values;std::memcpy(m,morphData_.data()+it.morph,128*sizeof(float));
                m[128]=float(it.prim->morphTexel);m[129]=float(it.prim->firstVertex);m[130]=float(it.prim->vertexCount);
                m[131]=float(it.prim->morphTargets);m[132]=float(it.model->morphTexWidth);m[133]=morphData_[size_t(it.morph)+128];
                bool valid=m[133]>=0&&m[133]<=64&&m[133]==std::floor(m[133]);
                for(unsigned j=0;valid&&j<unsigned(m[133]);++j)valid=std::isfinite(m[j])&&m[64+j]>=0&&m[64+j]<m[131]&&m[64+j]==std::floor(m[64+j]);
                if(!valid)continue;
            }
            ++deformedCount;
        }
        const AoMotionKey key{it.motionPersistentId,it.motionNodeIndex,it.meshIndex,it.primitiveIndex};
        if(current.find(key)){aoMotionRows_.clear();aoMotionPreviousPoses_.clear();history={};return false;} // ambiguous stable identity: reject view
        AoMotionRigidPose pose{it.model,it.mat,it.world,it.model->geometryRevision,it.model->materialRevision,it.firstIndex,it.indexCount,0,deformation};
        std::shared_ptr<const AoMotionDeformedPose> previousDeformation;
        hybrid::HybridAoRigidMotionRow row{};row.flags[1]=deformed?1u:0u;
        const auto old=history.previous.find(key);
        if(consecutive&&old){
            const auto& b=*old;
            if(b.model==pose.model&&b.material==pose.material&&b.geometryRevision==pose.geometryRevision&&b.materialRevision==pose.materialRevision&&
               b.firstIndex==pose.firstIndex&&b.indexCount==pose.indexCount&&bool(b.deformation)==bool(pose.deformation)){
                if(deformed){
                    const auto& a=*pose.deformation;const auto& prev=*b.deformation;
                    if(a.skinned==prev.skinned&&a.baked==prev.baked&&a.morphed==prev.morphed&&
                       a.bakedAtlas==prev.bakedAtlas&&a.morphAtlas==prev.morphAtlas&&
                       (!a.morphed||std::memcmp(a.morph.values+128,prev.morph.values+128,5*sizeof(float))==0)){
                        pose.surfaceId=b.surfaceId;previousDeformation=b.deformation;row.flags[0]=1;
                    }
                }else{
                    pose.surfaceId=b.surfaceId;
                    const auto transform=b.world*pose.world.inverse();
                    if(properRigid(transform)){
                        std::memcpy(row.previousFromCurrent,transform.m,sizeof row.previousFromCurrent);row.flags[0]=1;
                    }
                }
            }
        }
        if(!pose.surfaceId){
            if(!aoMotionNextSurfaceId_){aoMotionRows_.clear();history={};return false;}
            pose.surfaceId=aoMotionNextSurfaceId_++;
        }
        row.identity[0]=uint32_t(it.motionPersistentId);row.identity[1]=uint32_t(it.motionPersistentId>>32);
        row.identity[2]=pose.surfaceId;row.identity[3]=1; // unique serial never reused before renderer reset
        current.insert(key,std::move(pose));aoMotionRows_.push_back(row);aoMotionPreviousPoses_.push_back(std::move(previousDeformation));
        it.opaqueAoMotionRow=uint32_t(aoMotionRows_.size());
    }
    history.epoch=request.epoch;history.revision=request.sceneRevision;history.sequence=request.sequence;history.previous=std::move(current);
    return !aoMotionRows_.empty();
}

void Renderer3D::resetAoReplay(){
    aoReplayCapture_=aoReplayComplete_=aoReplayExecuting_=aoReplayMotion_=aoReplayDeformed_=false;
    aoReplayBatches_.clear();aoReplayIndices_.clear();aoReplayTriangles_=0;aoReplayLimits_={};
}
bool Renderer3D::prepareAoReplay(const hybrid::HybridAoReflectionReplayRequest& limits){
    if(!limits.valid())return false;
    try{aoReplayBatches_.reserve(limits.maxDraws);aoReplayIndices_.reserve(limits.maxInstances);}
    catch(...){return false;}
    aoReplayLimits_=limits;aoReplayComplete_=true;return true;
}
void Renderer3D::recordAoReplay(const uint32_t* items,uint32_t count){
    if(!aoReplayCapture_||!aoReplayComplete_)return;
    if(!count||!items||items[0]>=modelItems_.size()){aoReplayComplete_=false;return;}
    const auto& it=modelItems_[items[0]];
    const uint64_t triangles=uint64_t(it.indexCount/3)*count;
    if(aoReplayBatches_.size()>=aoReplayLimits_.maxDraws||
       count>aoReplayLimits_.maxInstances-aoReplayIndices_.size()||
       triangles>aoReplayLimits_.triangleBudget-aoReplayTriangles_){aoReplayComplete_=false;return;}
    for(uint32_t i=0;i<count;++i)if(items[i]>=modelItems_.size()){aoReplayComplete_=false;return;}
    aoReplayBatches_.push_back({uint32_t(aoReplayIndices_.size()),count,it.firstIndex,it.indexCount});
    aoReplayIndices_.insert(aoReplayIndices_.end(),items,items+count);
    aoReplayTriangles_+=triangles;
}
bool Renderer3D::executeAoReplay(gfx::TextureHandle depth,int w,int h){
    auto& st=surfaceGBufferStatus_;
    if(!aoReplayComplete_||aoReplayBatches_.empty()||!aoReplaySurface_.valid()||!dev_->gpuHealthy()){
        st.aoReplayReason="opaque replay incomplete or over budget";return false;
    }
    gfx::RenderTargetPassDesc mrt{};
    mrt.colorCount=aoReplayMotion_?4:3;
    mrt.colors[0].texture=indirectDiffuseOutput_;
    mrt.colors[1].texture=aoReplaySurface_;
    mrt.colors[2].texture=indirectDiffuseGBuffer_;mrt.colors[2].clearColor[3]=-1.f;
    if(aoReplayMotion_)mrt.colors[3].texture=aoMotionIdentity_;
    mrt.depth.texture=depth;mrt.depth.clear=false;
    bool opened=dev_->beginRenderTargets(mrt);
    if(!opened&&aoReplayMotion_){
        aoMotionRasterBroken_=true;aoReplayMotion_=aoReplayDeformed_=false;
        mrt.colors[3]={};mrt.colorCount=3;opened=dev_->beginRenderTargets(mrt);
    }
    if(!opened){st.aoReplayReason="AO replay MRT unavailable";return false;}
    aoReplayExecuting_=surfaceGBufferPass_=indirectDiffuseGBufferPass_=true;
    aoMotionRasterPass_=aoReplayMotion_;aoMotionDeformedRasterPass_=aoReplayDeformed_;
    dev_->setViewport({0,0,w,h});uploadFrameUniforms(false);bindShadowMap(0);
    currentPipe_={};lastItem_=nullptr;
    bool ok=true;
    for(const auto& batch:aoReplayBatches_){
        const auto* indices=aoReplayIndices_.data()+batch.offset;
        auto& item=modelItems_[indices[0]];
        const uint32_t oldFirst=item.firstIndex,oldCount=item.indexCount;
        item.firstIndex=batch.firstIndex;item.indexCount=batch.indexCount;
        const bool drew=drawModelBatch(indices,batch.count,1);
        item.firstIndex=oldFirst;item.indexCount=oldCount;
        if(!drew){ok=false;break;}
        ++st.aoReplayDraws;st.aoReplayTriangles+=uint64_t(batch.indexCount/3)*batch.count;
    }
    dev_->endPass();
    aoReplayExecuting_=surfaceGBufferPass_=indirectDiffuseGBufferPass_=aoMotionRasterPass_=aoMotionDeformedRasterPass_=false;
    currentPipe_={};lastItem_=nullptr;
    st.aoReplayEncoded=ok&&dev_->gpuHealthy()&&!indirectDiffuseGBufferBroken_&&!(aoReplayMotion_&&aoMotionRasterBroken_);
    if(!st.aoReplayEncoded)st.aoReplayReason="AO replay shader/draw failed";
    return st.aoReplayEncoded;
}

bool Renderer3D::beginSurfaceGBufferPass(gfx::TextureHandle color, gfx::TextureHandle depth, int w, int h) {
    SurfaceGBufferStatus& st = surfaceGBufferStatus_;
    st = {};resetAoReplay();customAoReplayFailed_=false;
    st.requested = surfaceGBufferRequested_ || (post_ && post_->wantsSurfaceGBuffer());
    // RT reflections also need the specular G-buffer (W, E) of the same pass (SurfaceGBuffer.h).
    const bool specular = post_ && post_->wantsSpecularGBuffer();
    const uint64_t indirectBudget=post_?post_->opaqueIndirectDiffuseTargetBudget():0;
    // Preserve primary W/E and surface; only replay AO on a separate MRT
    // when the bounded depth-equal path is admitted.
    const auto replay=specular&&post_?post_->opaqueAoReflectionReplayRequest():hybrid::HybridAoReflectionReplayRequest{};
    st.aoReplayRequested=specular&&indirectBudget!=0;
    bool indirect=(!specular||(dev_->supportsExactDepthReplay()&&replay.admits(w,h))) && indirectBudget && !indirectDiffuseGBufferBroken_ && !drawCallDebug_ && studioDebugMode_<2 &&
        dev_->supportsStorageTexture(gfx::PixelFormat::RGBA16F,gfx::TextureDimension::Texture2D) &&
        w>0 && h>0 && w<=16384 && h<=16384 && uint64_t(w)*uint64_t(h)<=indirectBudget/16;
    // Initial custom receivers use the native exact-depth three-colour
    // pass only, not the independent specular or motion replay.
    if(!customAoReplays_.empty()&&(specular||!dev_->supportsExactDepthReplay()))
        indirect=false;
    st.requested = st.requested || specular || indirect;
    auto retireIndirect=[&](){
        retireRenderTargets(indirectDiffuseGBuffer_,indirectDiffuseOutput_);retireRenderTargets(aoReplaySurface_);
        indirectDiffuseGBuffer_=indirectDiffuseOutput_=aoReplaySurface_={};
    };
    if(!indirect){retireIndirect();retireRenderTargets(aoMotionIdentity_);aoMotionIdentity_={};}
    if(!specular&&aoReplaySurface_.valid()){retireRenderTargets(aoReplaySurface_);aoReplaySurface_={};}
    if(st.aoReplayRequested&&!indirect)st.aoReplayReason="combined replay not admitted by capability or budget";
    if (!specular) for (auto& t : specularGBuffer_) if (t.valid()) { retireRenderTargets(t); t = {}; }
    if (!st.requested) {
        // Nobody asks: no texture is kept (zero memory), no pass split, unchanged shaders.
        if (surfaceGBuffer_.valid()) { retireRenderTargets(surfaceGBuffer_); surfaceGBuffer_ = {}; surfaceGBufferW_ = surfaceGBufferH_ = 0; }
        return false;
    }
    auto refuse = [&](const char* why) {
        st.reason = why;
        if (post_) { post_->acceptSurfaceGBuffer({}, 0, 0); if (specular) post_->acceptSpecularGBuffer({}, {}, 0, 0); }
        return false;
    };
    if (!hdrFrame_) return refuse("surface G-buffer needs an HDR (RGBA16F) post-process scene target");
    if (surfaceGBufferBroken_) return refuse("surface G-buffer model pipeline unavailable (see modelError)");
    if (!dev_->supportsRenderTargetPasses()) return refuse("device has no multi-target render passes");
    if (!color.valid() || !depth.valid() || w <= 0 || h <= 0) return refuse("scene renders directly to the screen");
    if (!surfaceGBuffer_.valid() || surfaceGBufferW_ != w || surfaceGBufferH_ != h) {
        gfx::TextureDesc td;
        td.width = w; td.height = h;
        td.format = gfx::PixelFormat::RGBA16F;
        td.renderTarget = true;
        td.filter = gfx::Filter::Nearest;
        td.label = "surface G-buffer (oct normal, roughness, metallic)";
        const gfx::TextureHandle next = dev_->createTexture(td);
        if (!next.valid()) return refuse("surface G-buffer allocation failed");
        if (surfaceGBuffer_.valid()) retireRenderTargets(surfaceGBuffer_);
        surfaceGBuffer_ = next; surfaceGBufferW_ = w; surfaceGBufferH_ = h;
        for (auto& t : specularGBuffer_) if (t.valid()) { retireRenderTargets(t); t = {}; }   // size follows
        retireIndirect();retireRenderTargets(aoMotionIdentity_);aoMotionIdentity_={};
    }
    if (specular) {
        static const char* labels[2] = {"specular G-buffer (split-sum weight W)", "specular G-buffer (environment specular E)"};
        for (int i = 0; i < 2; ++i) {
            if (specularGBuffer_[i].valid()) continue;
            gfx::TextureDesc td;
            td.width = w; td.height = h;
            td.format = gfx::PixelFormat::RGBA16F;
            td.renderTarget = true;
            td.filter = gfx::Filter::Nearest;
            td.label = labels[i];
            specularGBuffer_[i] = dev_->createTexture(td);
            if (!specularGBuffer_[i].valid()) return refuse("specular G-buffer allocation failed");
        }
    }
    if(indirect && (!indirectDiffuseGBuffer_.valid() || !indirectDiffuseOutput_.valid())) {
        retireIndirect();
        gfx::TextureDesc td{};td.width=w;td.height=h;td.format=gfx::PixelFormat::RGBA16F;
        td.renderTarget=true;td.filter=gfx::Filter::Nearest;td.label="opaque indirect diffuse lobe";
        indirectDiffuseGBuffer_=dev_->createTexture(td);
        td.storage=true;td.label="opaque native AO HDR output";
        if(indirectDiffuseGBuffer_.valid())indirectDiffuseOutput_=dev_->createTexture(td);
        if(!indirectDiffuseGBuffer_.valid()||!indirectDiffuseOutput_.valid()){retireIndirect();indirect=false;}
    }
    if(specular&&indirect){
        if(!aoReplaySurface_.valid()){
            gfx::TextureDesc td{};td.width=w;td.height=h;td.format=gfx::PixelFormat::RGBA16F;td.renderTarget=true;td.filter=gfx::Filter::Nearest;td.label="AO replay surface";
            aoReplaySurface_=dev_->createTexture(td);
        }
        if(!aoReplaySurface_.valid()||!prepareAoReplay(replay)){retireIndirect();indirect=false;st.aoReplayReason="AO replay resources unavailable";}
    }
    const auto motionRequest=indirect&&post_?post_->opaqueAoMotionRasterRequest(w,h):hybrid::HybridAoMotionRasterRequest{};
    bool motion=indirect&&customAoReplays_.empty()&&!aoMotionRasterBroken_&&motionRequest.valid()&&uint64_t(w)*uint64_t(h)<=motionRequest.targetBudget/motionRequest.targetStride()&&
        (!motionRequest.includeDeformed||dev_->supports(gfx::PixelFormat::RGBA32F))&&prepareAoMotionRows(motionRequest);
    if(motion&&aoMotionIdentity_.valid()&&aoMotionIdentityFloat32_!=motionRequest.includeDeformed){retireRenderTargets(aoMotionIdentity_);aoMotionIdentity_={};}
    if(motion&&!aoMotionIdentity_.valid()){
        gfx::TextureDesc td{};td.width=w;td.height=h;td.format=motionRequest.includeDeformed?gfx::PixelFormat::RGBA32F:gfx::PixelFormat::RGBA16F;td.renderTarget=true;
        td.filter=gfx::Filter::Nearest;td.label="opaque AO exact motion row";
        aoMotionIdentity_=dev_->createTexture(td);motion=aoMotionIdentity_.valid();aoMotionIdentityFloat32_=motion&&motionRequest.includeDeformed;
    }
    if(!motion){retireRenderTargets(aoMotionIdentity_);aoMotionIdentity_={};}
    gfx::RenderTargetPassDesc mrt;
    mrt.colorCount = (specular||motion) ? 4 : indirect ? 3 : 2;
    mrt.colors[0].texture = color; mrt.colors[0].clear = false;
    mrt.colors[1].texture = surfaceGBuffer_; mrt.colors[1].clear = true;
    if (specular) {
        mrt.colors[2].texture = specularGBuffer_[0]; mrt.colors[2].clear = true;
        mrt.colors[3].texture = specularGBuffer_[1]; mrt.colors[3].clear = true;
    }
    if(indirect&&!specular){
        mrt.colors[2].texture=indirectDiffuseGBuffer_;mrt.colors[2].clear=true;
        mrt.colors[2].clearColor[3]=-1.0f;
    }
    if(motion&&!specular){mrt.colors[3].texture=aoMotionIdentity_;mrt.colors[3].clear=true;}
    mrt.depth.texture = depth; mrt.depth.clear = false;
    dev_->endPass();
    bool opened=dev_->beginRenderTargets(mrt);
    if(!opened&&motion&&!specular){
        aoMotionRasterBroken_=true;motion=false;mrt.colors[3]={};mrt.colorCount=3;
        opened=dev_->beginRenderTargets(mrt);
    }
    if(!opened&&indirect&&!specular){
        // Isolate failures of the new third attachment from established MRT.
        indirectDiffuseGBufferBroken_=true;indirect=false;
        mrt.colors[2]={};mrt.colorCount=2;
        opened=dev_->beginRenderTargets(mrt);
    }
    if (!opened) {
        // Failure leaves no pass open: resume the scene pass exactly as before (no clears).
        gfx::PassDesc resume; resume.colorTarget = color; resume.depthTarget = depth;
        resume.clearColorEnabled = false; resume.clearDepthEnabled = false;
        dev_->beginPass(resume);
        dev_->setViewport({0, 0, w, h});
        uploadFrameUniforms(false);
        bindShadowMap(0);
        return refuse("multi-target pass rejected by the device");
    }
    dev_->setViewport({0, 0, w, h});
    // A new render encoder starts without bindings (Metal): restore the frame state models read.
    uploadFrameUniforms(false);
    bindShadowMap(0);
    surfaceGBufferPass_ = true;
    specularGBufferPass_ = specular;
    aoReplayCapture_=specular&&indirect;aoReplayMotion_=aoReplayCapture_&&motion;aoReplayDeformed_=aoReplayMotion_&&motionRequest.includeDeformed;
    indirectDiffuseGBufferPass_=indirect&&!specular;aoMotionRasterPass_=motion&&!specular;aoMotionDeformedRasterPass_=aoMotionRasterPass_&&motionRequest.includeDeformed;
    if(indirectDiffuseGBufferPass_&&!customAoReplays_.empty()){
        for(auto& draw:customAoReplays_){
            try{
                if(!draw(*dev_)||!dev_->gpuHealthy()){customAoReplayFailed_=true;break;}
            }catch(...){customAoReplayFailed_=true;break;}
        }
        uploadFrameUniforms(false);bindShadowMap(0);
    }
    return true;
}

void Renderer3D::endSurfaceGBufferPass(gfx::TextureHandle color, gfx::TextureHandle depth, int w, int h) {
    surfaceGBufferPass_ = false;
    const bool specular = specularGBufferPass_;
    const bool indirect=indirectDiffuseGBufferPass_,motion=aoMotionRasterPass_,joint=aoReplayCapture_;
    aoReplayCapture_=false;
    specularGBufferPass_ = false;indirectDiffuseGBufferPass_=aoMotionRasterPass_=aoMotionDeformedRasterPass_=false;
    dev_->endPass();
    if(joint&&!surfaceGBufferBroken_&&post_&&executeAoReplay(depth,w,h)){
        post_->acceptOpaqueAoReplayReference(surfaceGBuffer_);
        if(aoReplayMotion_)post_->acceptOpaqueAoMotionRaster(aoMotionIdentity_,aoMotionRows_);
        post_->resolveOpaqueIndirectDiffuse(*dev_,color,depth,aoReplaySurface_,indirectDiffuseGBuffer_,indirectDiffuseOutput_,viewProj_,w,h);
        post_->acceptOpaqueAoMotionRaster({},{});post_->acceptOpaqueAoReplayReference({});
    }
    resetAoReplay();
    // The visible opaque fragment wrote the sideband in the same pass.
    // Apply BEFORE the reopened pass draws outlines, mirrors, water,
    // blended geometry and overlays. Never modify them using opaque data.
    if(customAoReplayFailed_)surfaceGBufferStatus_.reason="custom AO receiver replay unavailable";
    if(indirect && !customAoReplayFailed_ && !indirectDiffuseGBufferBroken_ && !(motion&&aoMotionRasterBroken_) && !surfaceGBufferBroken_ && post_){
        if(motion)post_->acceptOpaqueAoMotionRaster(aoMotionIdentity_,aoMotionRows_);
        post_->resolveOpaqueIndirectDiffuse(*dev_,color,depth,surfaceGBuffer_,
            indirectDiffuseGBuffer_,indirectDiffuseOutput_,viewProj_,w,h);
        post_->acceptOpaqueAoMotionRaster({},{});
    }
    aoMotionRows_.clear();aoMotionPreviousPoses_.clear();
    gfx::PassDesc resume; resume.colorTarget = color; resume.depthTarget = depth;
    resume.clearColorEnabled = false; resume.clearDepthEnabled = false;
    dev_->beginPass(resume);
    dev_->setViewport({0, 0, w, h});
    uploadFrameUniforms(false);
    bindShadowMap(0);
    if(indirect&&(indirectDiffuseGBufferBroken_||(motion&&aoMotionRasterBroken_))){
        // Recover opaque models whose new MRT pipeline failed. Replay the
        // opaque phase with the original color pipelines, not blended draws.
        renderModels(1);
        surfaceGBufferStatus_.reason="indirect diffuse MRT pipeline unavailable";
        if(post_)post_->acceptSurfaceGBuffer({},0,0);
        return;
    }
    if(customAoReplayFailed_){
        // Never publish a partial custom receiver attachment as complete.
        if(post_)post_->acceptSurfaceGBuffer({},0,0);
        return;
    }
    surfaceGBufferStatus_.written = true;
    surfaceGBufferStatus_.width = w; surfaceGBufferStatus_.height = h;
    if (post_) post_->acceptSurfaceGBuffer(surfaceGBuffer_, w, h);
    if (post_ && specular) post_->acceptSpecularGBuffer(specularGBuffer_[0], specularGBuffer_[1], w, h);
}

} // namespace aiverse::render
