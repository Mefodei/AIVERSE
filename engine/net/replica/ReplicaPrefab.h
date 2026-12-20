#pragma once
#include "engine/data/Json.h"
#include "engine/sim/Command.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace aiverse::net::replica {

// GPU-TWIN: exempt — bounded asset declarations and reliable playback control I/O.
inline bool validPrefabId(const std::string& id) {
    return !id.empty() && id.size()<=64 &&
        id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")==std::string::npos;
}
inline bool prefabPath(const std::string& s) {
    if (s.empty() || s.size()>240 || s.find_first_of("\\:")!=std::string::npos) return false;
    for (unsigned char c:s) if (c<32 || c==127) return false;
    size_t i=0;
    for (;;) {
        const auto end=s.find('/',i);
        const auto segment=s.substr(i,end-i);
        if (segment.empty() || segment=="." || segment=="..") return false;
        if (end==std::string::npos) return true;
        i=end+1;
    }
}

struct PrefabPart {
    std::string asset;
    bool sprite=false;
    int parent=-1;
    std::array<float,3> offset{}, scale{1,1,1};
    std::array<float,4> rotation{0,0,0,1};
};
using ReplicaPrefabs = std::map<std::string,std::vector<PrefabPart>>;

// Local project catalog. Network packets never supply filenames or hierarchies.
inline ReplicaPrefabs readPrefabs(const Json& scene) {
    ReplicaPrefabs out;
    auto require=[](bool ok){ if (!ok) throw std::runtime_error("invalid network prefab definition"); };
    if (scene.has("prefabs")) require(scene["prefabs"].isArray() && scene["prefabs"].size()<=64);
    for (const auto& entry:scene["prefabs"].items()) {
        auto id=entry.getStr("id");
        auto& parts=entry["parts"];
        require(entry.size()==2 && validPrefabId(id) && !out.contains(id) && parts.isArray() && parts.size() && parts.size()<=32);
        auto& result=out[id];
        for (const auto& row:parts.items()) {
            PrefabPart p;
            p.sprite=row.has("sprite");
            p.asset=row.getStr(p.sprite?"sprite":"model");
            require(row.has("model")!=p.sprite && prefabPath(p.asset));
            for (const auto& [key,v]:row.members())
                require(key=="model" || key=="sprite" || key=="parent" || key=="offset" || key=="scale" || key=="rotation");
            if (row.has("parent")) {
                double n=row["parent"].toDouble(-1);
                require(row["parent"].isNumber() && n>=0 && n<result.size() && n==std::floor(n));
                p.parent=int(n);
            }
            auto values=[&](const char* key,auto& a,double lo,double hi) {
                if (!row.has(key)) return;
                const auto& v=row[key];
                require(v.isArray() && v.size()==a.size());
                for (size_t i=0;i<a.size();++i) {
                    const double n=v[i].toDouble(NAN);
                    require(v[i].isNumber() && n>=lo && n<=hi);
                    a[i]=float(n);
                }
            };
            values("offset",p.offset,-1024,1024);
            values("scale",p.scale,0.01,100);
            values("rotation",p.rotation,-1024,1024);
            double norm=0;
            for (auto v:p.rotation) norm+=double(v)*v;
            require(norm>1e-20);
            for (auto& v:p.rotation) v=float(v/std::sqrt(norm));
            result.push_back(std::move(p));
        }
    }
    for (const auto& row:scene["replication"].items())
        if (row.getStr("visual")=="prefab") require(out.contains(row.getStr("prefab")));
    return out;
}

struct ReplicaClip {
    std::string name;
    uint32_t tick=0;
    float speed=1;
    bool loop=true;
    bool valid() const { return name.size()<=64 && speed>=0 && speed<=8; }
    double elapsed(double renderTick,double secondsPerTick) const {
        return std::max(0.0,renderTick-double(tick))*secondsPerTick;
    }
    float time(double seconds,float duration) const {
        if (!(duration>0)) return 0;
        double t=seconds*speed;
        return float(loop ? std::fmod(t,duration) : std::min<double>(t,duration));
    }
};

struct ReplicaPlayback {
    std::string prefab;
    ReplicaClip clip, previous;
    float fade=0.15f;
    bool valid() const {
        return validPrefabId(prefab) && clip.valid() && previous.valid() && fade>=0 && fade<=5;
    }
    std::string encode() const {
        ByteWriter w;
        w.str(prefab);
        for (auto* c:{&clip,&previous}) {
            w.str(c->name); w.u32(c->tick); w.u32(std::bit_cast<uint32_t>(c->speed)); w.u8(c->loop);
        }
        w.u32(std::bit_cast<uint32_t>(fade));
        return {w.buf.begin(),w.buf.end()};
    }
    static std::optional<ReplicaPlayback> decode(const std::string& bytes) {
        if (bytes.size()>226) return {};
        ByteReader r(reinterpret_cast<const uint8_t*>(bytes.data()),bytes.size());
        ReplicaPlayback p;
        p.prefab=r.str();
        for (auto* c:{&p.clip,&p.previous}) {
            c->name=r.str(); c->tick=r.u32(); c->speed=std::bit_cast<float>(r.u32());
            auto loop=r.u8(); if (loop>1) return {};
            c->loop=loop!=0;
        }
        p.fade=std::bit_cast<float>(r.u32());
        if (!r.ok() || !r.atEnd() || !p.valid()) return {};
        return p;
    }
};

} // namespace aiverse::net::replica
