#pragma once
#include "engine/net/replica/EcsEntities.h"
#include "engine/render/Animation.h"
#include "engine/render/Renderer3D.h"
#include <deque>
#include <filesystem>
#include <fstream>

namespace aiverse::place {

// GPU-TWIN: exempt — trusted asset lookup and dispatch into Model and Animator.
// No peer can install assets. The renderer owns one upload per local asset and
// holds per-instance poses through the complete render pass.
class PlacePrefabs {
    using Model = render::Model;
    using Matrix = render::mat4;
    struct Part { const Model* model; Matrix transform; };
    struct Instance { render::Pose pose; std::vector<Matrix> nodes; };
    std::map<std::string,std::unique_ptr<Model>> assets_;
    std::map<std::string,std::vector<Part>> parts_;
    std::deque<Instance> instances_;
    std::filesystem::path content_;
    net::replica::ReplicaPrefabs definitions_;

    bool read(const std::string& path, std::string& out) const {
        namespace fs=std::filesystem;
        if (!net::replica::prefabPath(path)) return false;
        auto file=content_;
        std::error_code ec;
        for (const auto& segment:fs::u8path(path)) {
            file/=segment;
            if (fs::is_symlink(file,ec) || ec) return false;
        }
        if (!fs::is_regular_file(file,ec) || ec) return false;
        std::ifstream in(file,std::ios::binary);
        if (!in) return false;
        out.assign(std::istreambuf_iterator<char>(in),{});
        return !in.bad();
    }

    std::unique_ptr<Model> sprite(const std::string& path) const {
        std::string bytes;
        render::Image image;
        if (!read(path,bytes) || !render::decodeImage(bytes,image)) return {};
        render::MeshBuilder mesh;
        mesh.quad({-.5f,-.5f,0},{.5f,-.5f,0},{.5f,.5f,0},{-.5f,.5f,0});
        render::Material mat;
        mat.shading=render::ShadingModel::Unlit;
        mat.doubleSided=true;
        mat.alpha=render::AlphaMode::Blend;
        mat.castShadow=false;
        auto m=render::modelFromParts(path,{{"sprite",&mesh,mat,{}}});
        for (auto& v:m->vertices) v.uv={v.pos.x+.5f,.5f-v.pos.y};
        m->images.push_back(std::move(image));
        m->materials.front().baseTex=0;
        return m;
    }

    static void animate(const Model& model, const net::replica::ReplicaPlayback& p,
                        double tick, double dt, Instance& instance) {
        render::Animator animator;
        animator.setModel(&model);
        auto play=[&](const net::replica::ReplicaClip& clip,float fade) {
            int index=clip.name.empty() ? -1 : model.findClip(clip.name);
            float time=index<0 ? 0 : clip.time(clip.elapsed(tick,dt),model.clips[size_t(index)].duration);
            // Tracks are sampled at the server's render clock, even on late join.
            animator.play(0,index,{clip.loop,0,fade,true,time});
        };
        double elapsed=p.clip.elapsed(tick,dt);
        if (tick<p.clip.tick) play(p.previous,0);
        else {
            if (elapsed<p.fade) play(p.previous,0);
            play(p.clip,p.fade);
            animator.update(float(std::min<double>(elapsed,p.fade)));
        }
        animator.evaluate(instance.pose);
        render::worldMatrices(model,instance.pose,instance.nodes);
    }
public:
    void configure(const std::string& file) {
        if (file.empty()) return;
        namespace fs=std::filesystem;
        auto scene=fs::absolute(fs::u8path(file));
        std::ifstream input(scene,std::ios::binary);
        if (!input) throw std::runtime_error("local Place scene unavailable");
        definitions_=net::replica::readPrefabs(Json::parse(std::string(std::istreambuf_iterator<char>(input),{})));
        content_=scene.parent_path().parent_path()/"content";
        if (!definitions_.empty() && fs::is_symlink(content_)) throw std::runtime_error("invalid Place content root");
    }
    void init(gfx::Device& dev) {
        for (const auto& [id,parts]:definitions_) {
            auto& out=parts_[id];
            for (const auto& part:parts) {
                auto key=(part.sprite?"s:":"m:")+part.asset;
                auto [it,inserted]=assets_.try_emplace(key);
                if (inserted) {
                    auto& m=it->second;
                    m=part.sprite ? sprite(part.asset) : render::loadModel(part.asset,
                        [this](const std::string& path,std::string& data){return read(path,data);});
                    if (m && !render::uploadModel(dev,*m)) { render::releaseModel(dev,*m); m.reset(); }
                    if (!m) std::fprintf(stderr,"[place] could not load part of prefab %s\n",id.c_str());
                }
                const auto& t=part.offset;
                const auto& s=part.scale;
                const auto& q=part.rotation;
                auto local=Matrix::trs({t[0],t[1],t[2]},{q[0],q[1],q[2],q[3]},{s[0],s[1],s[2]});
                out.push_back({it->second.get(),part.parent<0 ? local : out[size_t(part.parent)].transform*local});
            }
        }
    }
    void begin() { instances_.clear(); }
    void draw(render::Renderer3D& renderer,const Matrix& world,const std::string& state,double tick,double dt) {
        auto playback=net::replica::ReplicaPlayback::decode(state);
        if (!playback) return;
        auto it=parts_.find(playback->prefab);
        if (it==parts_.end()) return;
        for (const auto& part:it->second) {
            if (!part.model) continue;
            render::ModelDraw draw;
            draw.model=part.model;
            draw.world=world*part.transform;
            if (!part.model->clips.empty()) {
                auto& pose=instances_.emplace_back();
                animate(*part.model,*playback,tick,dt,pose);
                draw.nodeWorld=&pose.nodes;
                draw.pose=&pose.pose;
            }
            renderer.drawModel(draw);
        }
    }
    void shutdown(gfx::Device& dev) {
        instances_.clear();
        parts_.clear();
        for (auto& [key,model]:assets_) if (model) render::releaseModel(dev,*model);
        assets_.clear();
    }
};
} // namespace aiverse::place
