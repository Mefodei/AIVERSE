#pragma once
#include "Fixed.h"
#include <optional>
#include <cstddef>
namespace aiverse {
inline bool fxNumericalBounded(Real x){constexpr int64_t l=int64_t(1)<<30;return q16(x)>=-l&&q16(x)<=l;}
// Callbacks return optional<Fixed>; invalid samples abort the calculation.
template<class Fn> inline std::optional<Real> fxIntegrateTrapezoid(Fn f,Real a,Real b,size_t steps=128){
    if(!fxNumericalBounded(a)||!fxNumericalBounded(b)||!steps||steps>4096)return {};
    auto prev=f(a);if(!prev||!fxNumericalBounded(*prev))return {};
    Real sum{},x=a;
    for(size_t i=1;i<=steps;++i){
        auto next=a+(b-a)*Real::fromRatio(i,steps);
        auto y=f(next);if(!y||!fxNumericalBounded(*y))return {};
        sum+=((*prev+*y)/2)*(next-x);x=next;prev=y;
    }return sum;
}
struct FixedRoot {Real value;bool converged;};
template<class Fn> inline std::optional<FixedRoot> fxBisect(Fn f,Real a,Real b,Real tolerance=fromQ16(1),size_t budget=64){
    if(!fxNumericalBounded(a)||!fxNumericalBounded(b)||a>b||tolerance <= Real{}||!budget||budget>1024)return {};
    auto x=f(a),y=f(b);if(!x||!y)return {};
    if(!q16(*x))return FixedRoot{a,true};if(!q16(*y))return FixedRoot{b,true};
    if((x < Real{})==(y < Real{}))return {};
    for(size_t i=0;i<budget;++i){
        auto m=a+(b-a)/2;
        if(q16(b)-q16(a)<=q16(tolerance)||m==a||m==b)return FixedRoot{m,true};
        auto z=f(m);if(!z)return {};
        if(!q16(*z))return FixedRoot{m,true};
        if((z < Real{})==(x < Real{})){a=m;x=z;}else b=m;
    }return FixedRoot{a+(b-a)/2,false};
}
enum class FixedIntegrator {Euler,Midpoint,RungeKutta4};
// Scalar ODE y'=f(t,y), one step. Bounds apply to intermediate states.
template<class Fn> inline std::optional<Real> fxOdeStep(Fn f,Real t,Real y,Real dt,FixedIntegrator mode){
    if(!fxNumericalBounded(t)||!fxNumericalBounded(y)||!fxNumericalBounded(dt)||dt < Real{}||dt>1_fx)return {};
    auto sample=[&](Real x,Real v)->std::optional<Real>{
        if(!fxNumericalBounded(x)||!fxNumericalBounded(v))return {};
        auto k=f(x,v);if(!k||!fxNumericalBounded(*k))return {};return k;
    };
    auto a=sample(t,y);if(!a)return {};
    Real out;
    if(mode==FixedIntegrator::Euler)out=y+dt*(*a);
    else{
        auto b=sample(t+dt/2,y+dt*(*a)/2);if(!b)return {};
        if(mode==FixedIntegrator::Midpoint)out=y+dt*(*b);
        else{
            auto c=sample(t+dt/2,y+dt*(*b)/2);if(!c)return {};
            auto d=sample(t+dt,y+dt*(*c));if(!d)return {};
            out=y+dt*((*a+*b*2+*c*2+*d)/6);
        }
    }
    if(!fxNumericalBounded(out))return {};return out;
}
struct FixedVerletState {Real position,previous;};
inline std::optional<FixedVerletState> fxVerletStep(FixedVerletState s,Real acceleration,Real dt){
    if(!fxNumericalBounded(s.position)||!fxNumericalBounded(s.previous)||!fxNumericalBounded(acceleration)||dt < Real{}||dt>1_fx)return {};
    auto p=s.position*2-s.previous+acceleration*(dt*dt);
    if(!fxNumericalBounded(p))return {};return FixedVerletState{p,s.position};
}
}
