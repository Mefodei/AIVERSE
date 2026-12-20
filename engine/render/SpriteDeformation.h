#pragma once
#include "engine/data/Json.h"
#include "engine/render/Math3D.h"
#include <algorithm>
#include <vector>
#include <cmath>
#include <stdexcept>

namespace aiverse::render {
// A small immutable unit-frame mesh, shared by every instance of a look.
// GPU-TWIN: exempt — recipe baking at look load (at most 2401 mesh nodes).
// Runtime submits the existing sprite vertex and caster streams.
struct SpriteDeformation {
    int columns=12,rows=8;
    struct Point {float2 uv;float2 offset;};
    std::vector<Point> points;
    bool byHealth=false;

    float amount(float hp) const {
        return byHealth?1.f-std::clamp(hp,0.f,1.f):1.f;
    }
    template<class Emit> void triangles(Emit emit) const {
        for(int y=0;y<rows;++y)for(int x=0;x<columns;++x){
            const int a=y*(columns+1)+x,b=a+1,d=a+columns+1,c=d+1;
            emit(a,b,c);emit(a,c,d);
        }
    }
};

inline SpriteDeformation makeSpriteDeformation(const Json& recipe){
    if(!recipe.isObject())throw std::invalid_argument("Expected sprite deformation object");
    if(recipe.has("byHealth")&&recipe["byHealth"].type()!=Json::Type::Bool)
        throw std::invalid_argument("Expected boolean byHealth");
    SpriteDeformation mesh;
    mesh.byHealth=recipe.getBool("byHealth");
    const auto dimension=[&](const char* key,int fallback){
        if(!recipe.has(key))return fallback;
        const auto& value=recipe[key];
        const double n=value.toDouble(NAN);
        if(!value.isNumber()||!std::isfinite(n)||n<2||n>48||std::floor(n)!=n)
            throw std::invalid_argument(std::string("Expected integer sprite deformation ")+key+" from 2 to 48");
        return int(n);
    };
    mesh.columns=dimension("columns",mesh.columns);
    mesh.rows=dimension("rows",mesh.rows);
    mesh.points.resize((mesh.columns+1)*(mesh.rows+1));
    int index=0;
    for(int j=0;j<=mesh.rows;++j)for(int i=0;i<=mesh.columns;++i)
        mesh.points[index++].uv={float(i)/mesh.columns,float(j)/mesh.rows};

    const auto add=[&](const Json& control){
        if(!control.isObject())throw std::invalid_argument("Expected sprite deformation point");
        const auto number=[&](const char* key,float fallback,float lo,float hi){
            if(!control.has(key))return fallback;
            const auto& field=control[key];
            const double n=field.toDouble(NAN);
            if(!field.isNumber()||!std::isfinite(n)||n<lo||n>hi)
                throw std::invalid_argument(std::string("Invalid sprite deformation ")+key);
            return float(n);
        };
        const float x=number("x",.5f,0,1),y=number("y",0,0,1);
        const float radius=number("radius",.45f,.15f,1);
        const float dx=number("dx",0,-1,1),dy=number("dy",1,-1,1);
        const float depth=number("strength",1,0,1)*.44f*radius/std::max(1.f,std::sqrt(dx*dx+dy*dy));
        for(auto& p:mesh.points){
            const float u=p.uv.x-x,v=p.uv.y-y;
            const float r=std::max(0.f,1-(u*u+v*v)/(radius*radius));
            p.offset.x+=dx*depth*r*r;
            p.offset.y+=dy*depth*r*r;
        }
    };
    if(recipe.has("points")){
        if(!recipe["points"].isArray()||!recipe["points"].size())
            throw std::invalid_argument("Expected nonempty sprite deformation points");
        for(const auto& control:recipe["points"].items())add(control);
    }else add(recipe);

    // Keep the displacement field contractive even with overlapping pushes.
    // The Frobenius norm bounds the largest singular value of each affine
    // gradient. Scaling all offsets together keeps I + amount*gradient
    // orientation preserving throughout the entire health interval.
    float maximum=0;
    mesh.triangles([&](int a,int b,int c){
        const auto edge=[&](int i,int j){
            const auto& p=mesh.points[i];
            const auto& q=mesh.points[j];
            const float x=p.offset.x-q.offset.x,y=p.offset.y-q.offset.y;
            const float u=p.uv.x-q.uv.x,v=p.uv.y-q.uv.y;
            return (x*x+y*y)/(u*u+v*v);
        };
        maximum=std::max(maximum,edge(a,b)+edge(b,c));
    });
    if(maximum>.95f*.95f){
        const float scale=.95f/std::sqrt(maximum);
        for(auto& p:mesh.points){p.offset.x*=scale;p.offset.y*=scale;}
    }
    return mesh;
}
} // namespace aiverse::render
