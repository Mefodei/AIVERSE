#include "GeometryScene.h"
#include <cmath>
#include <set>
namespace aiverse::render {
namespace {
void number(const Json& j,const char* key,double low,double high){if(j.has(key)&&(!j[key].isNumber()||!std::isfinite(j[key].toDouble())||j[key].toDouble()<low||j[key].toDouble()>high))throw std::runtime_error(std::string("geometry scene: invalid ")+key);}
void path(const std::string& s){if(s.empty()||s.front()=='/'||s.find(':')!=std::string::npos||s.find('\\')!=std::string::npos||s.find("..")!=std::string::npos)throw std::runtime_error("geometry scene: model must be a relative content path");}
}
void GeometryScene::validate(const Json& j){
    if(!j.isObject()||j.getInt("version")!=1||!j["instances"].isArray()||j["instances"].size()>4096)throw std::runtime_error("geometry scene: version 1 and up to 4096 instances required");
    for(auto& [k,v]:j.members())if(k!="version"&&k!="instances"&&k!="hlod"&&k!="strata"&&k!="retainLumaCasterGeometry")throw std::runtime_error("geometry scene: unknown key '"+k+"'");
    if(j.has("retainLumaCasterGeometry")&&j["retainLumaCasterGeometry"].type()!=Json::Type::Bool)
        throw std::runtime_error("geometry scene: retainLumaCasterGeometry must be boolean");
    // Opt-in STRATA virtual geometry for this scene (presentation only).
    const auto& st=j["strata"];
    if(!st.isNull()){
        if(!st.isObject())throw std::runtime_error("geometry scene: strata must be object");
        for(auto& [k,v]:st.members())if(k!="enabled"&&k!="hysteresis"&&k!="reflections"&&k!="mergeClusters"&&k!="shadowErrorScale"&&k!="select"&&k!="minTriangles"&&k!="cooked"&&k!="triangleBudget"&&k!="streaming")throw std::runtime_error("geometry scene: unknown strata key '"+k+"'");
        if(st.has("mergeClusters")&&st["mergeClusters"].type()!=Json::Type::Bool)throw std::runtime_error("geometry scene: strata.mergeClusters must be boolean");
        if(st.has("reflections")&&st.getStr("reflections")!="finest"&&st.getStr("reflections")!="main")throw std::runtime_error("geometry scene: strata.reflections must be finest or main");
        if(st.has("enabled")&&st["enabled"].type()!=Json::Type::Bool)throw std::runtime_error("geometry scene: strata.enabled must be boolean");
        if(st.has("select")&&st.getStr("select")!="auto"&&st.getStr("select")!="all")throw std::runtime_error("geometry scene: strata.select must be auto or all");
        number(st,"minTriangles",0,100000000);
        number(st,"triangleBudget",0,1000000000);
        if(st.has("cooked")){if(!st["cooked"].isString())throw std::runtime_error("geometry scene: strata.cooked must be a content folder");path(st.getStr("cooked"));}
        number(st,"hysteresis",0,.45);
        number(st,"shadowErrorScale",1,64);
        // Cluster index paging (Metal/Vulkan): roots pinned, finer clusters by screen error within a
        // GPU index budget, read from the cook's .strataidx archives on workers ("diskPages").
        const auto& sp=st["streaming"];
        if(!sp.isNull()){
            if(!sp.isObject())throw std::runtime_error("geometry scene: strata.streaming must be object");
            for(auto& [k,v]:sp.members())if(k!="enabled"&&k!="indexBudgetMB"&&k!="sourceBudgetMB"&&k!="vertexBudgetMB"&&k!="frameUploadKB"&&k!="diskPages")throw std::runtime_error("geometry scene: unknown strata.streaming key '"+k+"'");
            for(auto key:{"enabled","diskPages"})if(sp.has(key)&&sp[key].type()!=Json::Type::Bool)throw std::runtime_error(std::string("geometry scene: strata.streaming.")+key+" must be boolean");
            number(sp,"indexBudgetMB",1,4096);number(sp,"sourceBudgetMB",1,64);number(sp,"vertexBudgetMB",1,1024);number(sp,"frameUploadKB",16,65536);
        }
    }
    const auto& h=j["hlod"];
    if(!h.isNull()){
        if(!h.isObject())throw std::runtime_error("geometry scene: hlod must be object");
        for(auto& [k,v]:h.members())if(k!="enabled"&&k!="errorPixels"&&k!="maxPixels")throw std::runtime_error("geometry scene: unknown hlod key '"+k+"'");
        if(h.has("enabled")&&h["enabled"].type()!=Json::Type::Bool)throw std::runtime_error("geometry scene: hlod.enabled must be boolean");
        number(h,"errorPixels",.1,16);number(h,"maxPixels",16,2048);
    }
    std::set<std::string> ids;
    for(auto& i:j["instances"].items()){
        if(!i.isObject())throw std::runtime_error("geometry scene: instance must be object");
        for(auto& [k,v]:i.members())if(k!="id"&&k!="model"&&k!="position"&&k!="rotation"&&k!="scale"&&k!="geometry"&&k!="proxy"&&k!="layers"&&k!="strata")throw std::runtime_error("geometry scene: unknown instance key '"+k+"'");
        if(i.getStr("id").empty()||!ids.insert(i.getStr("id")).second)throw std::runtime_error("geometry scene: unique nonempty instance id required");
        path(i.getStr("model"));parseGeometryPolicy(i["geometry"]);
        if(i.has("strata")&&i["strata"].type()!=Json::Type::Bool&&!(i["strata"].isString()&&i.getStr("strata")=="auto"))throw std::runtime_error("geometry scene: instance strata must be true (force STRATA), false (force the LOD path) or \"auto\"");
        if(i.has("layers")){
            const auto& l=i["layers"];const double v=l.isNumber()?l.toDouble():0;
            if(!(v>=1&&v<=4294967295.0)||v!=std::floor(v))throw std::runtime_error("geometry scene: 'layers' must be a nonzero 32-bit layer mask");
            if(j["hlod"].getBool("enabled")&&v!=1)throw std::runtime_error("geometry scene: instance 'layers' needs hlod off (HLOD proxies merge instances)");
        }
        if(i.has("proxy")){
            const auto& p=i["proxy"];if(!p.isObject())throw std::runtime_error("geometry scene: proxy must be object");
            for(auto& [k,v]:p.members())if(k!="model"&&k!="maxPixels")throw std::runtime_error("geometry scene: unknown proxy key '"+k+"'");
            path(p.getStr("model"));number(p,"maxPixels",1,512);
            if(p.getStr("model")==i.getStr("model"))throw std::runtime_error("geometry scene: proxy must differ from source");
        }
        for(auto key:{"position","rotation","scale"})if(i.has(key)){
            const auto& v=i[key];if(!v.isArray()||v.size()!=3)throw std::runtime_error(std::string("geometry scene: expected xyz ")+key);
            for(auto& x:v.items())if(!x.isNumber()||!std::isfinite(x.toDouble())||std::fabs(x.toDouble())>1000000||(std::string(key)=="scale"&&(x.toDouble()<.0001||x.toDouble()>10000)))throw std::runtime_error("geometry scene: invalid transform");
        }
    }
}
}
