#pragma once
#include "LiquaFlip.h"
#include "engine/compute/GpuReal.h"
#include "engine/spatial/GpuComputeKernel.h"

namespace aiverse::fluid {

template<class S> inline std::vector<uint32_t> flipPack(const BasicLiquaSolver<S>& solver) {
    std::vector<uint32_t> words;
    words.reserve(solver.size()*(solver.apic() ? 15 : 6)*compute::kGpuRealWords<S>);
    for (size_t j=0; j<solver.size(); ++j) {
        for (auto v : {solver.positions()[j],solver.velocities()[j]})
            for (S value : flipAxes(v)) compute::gpuRealAppend(words,value);
        if (solver.apic()) for (S value : solver.affine()[j]) compute::gpuRealAppend(words,value);
    }
    return words;
}

namespace flip_detail {
struct alignas(16) Params {
    std::array<uint32_t,4> dims{}, stride{};
    std::array<std::array<uint32_t,4>,6> c{};
};

inline std::string source(bool metal, bool exact, uint32_t pass) {
    const std::string params = "uvec4 dims; uvec4 stride; uvec4 c[6];";
    const auto decl = compute::gpuRealFunctions(exact);
    // Gather in stable particle order. Bounds on grid.count * solver.size()
    // cap the cost without relying on unordered floating-point atomics.
    if (pass == 0) return spatial::gpuKernelSource(metal,
        {{"uint","src"},{"uint","grid",false},{"uint","pressure",false}},params,decl,R"S(
if (i>=p.dims.w) return;
uint width = p.c[5].w;
// Fixed division runs two 64-step loops. Compute this invariant once outside
// the particle and axis loops to avoid exhausting software GPU loop budgets.
RT halfCell = rDiv(rOne(),rInt(2));
RT fluid = rZero();
RT sum[3], weight[3];
for (uint a=0u; a<3u; ++a) { sum[a]=rZero(); weight[a]=rZero(); }
for (uint j=0u; j<p.stride.w; ++j) {
    uint cell = 0u;
    RT f[3];
    for (uint a=0u; a<3u; ++a) {
        RT x = LDR(src,j*width+a);
        int k = rFloorInt(x);
        cell += uint(k)*p.stride[a];
        f[a] = rSub(x,rInt(k));
    }
    if (cell==i) fluid = rOne();
    for (uint a=0u; a<3u; ++a) {
        if ((i/p.stride[a])%p.dims[a]+1u >= p.dims[a]) continue;
        if (width==15u) {
            RT u = LDR(src,j*width+3u+a);
            RT w = rOne();
            for (uint t=0u; t<3u; ++t) {
                RT x = LDR(src,j*width+t);
                RT shift = a==t ? rOne() : halfCell;
                RT pos = rSub(x,shift);
                RT last = rInt(int(p.dims[t]-1u));
                if (a!=t) {
                    if (rLt(pos,rZero())) pos = rZero();
                    if (rLt(last,pos)) pos = last;
                }
                RT k = rInt(int((i/p.stride[t])%p.dims[t]));
                RT dist = rAbs(rSub(pos,k));
                if (!rLt(dist,rOne())) { w = rZero(); break; }
                w = rMul(w,rSub(rOne(),dist));
                RT offset = rSub(rAdd(k,shift),x);
                u = rAdd(u,rMul(LDR(src,j*width+6u+a*3u+t),offset));
            }
            weight[a] = rAdd(weight[a],w);
            sum[a] = rAdd(sum[a],rMul(u,w));
            continue;
        }
        if (cell!=i && cell!=i+p.stride[a]) continue;
        RT w = cell==i ? f[a] : rSub(rOne(),f[a]);
        weight[a] = rAdd(weight[a],w);
        sum[a] = rAdd(sum[a],rMul(LDR(src,j*width+3u+a),w));
    }
}
for (uint a=0u; a<3u; ++a) {
    RT v = rZero();
    if (rLt(rZero(),weight[a])) v = rDiv(sum[a],weight[a]);
    STR(grid,i*4u+a,v);
}
STR(grid,i*4u+3u,fluid);
STR(pressure,i,rZero());
)S");
    if (pass == 1) return spatial::gpuKernelSource(metal,
        {{"uint","grid"},{"uint","pressure"},{"uint","nextP",false}},params,decl,R"S(
if (i>=p.dims.w) return;
uint count = 0u;
RT residual = rZero();
if (rLt(rZero(),LDR(grid,i*4u+3u))) {
    for (uint a=0u; a<3u; ++a) {
        uint k = p.stride[a], c = (i/k)%p.dims[a];
        if (c+1u < p.dims[a]) {
            RT face = rAdd(LDR(grid,i*4u+a),CR(a));
            residual = rAdd(residual,rSub(LDR(pressure,i+k),face));
            ++count;
        }
        if (c>0u) {
            RT face = rAdd(LDR(grid,(i-k)*4u+a),CR(a));
            residual = rAdd(residual,rAdd(LDR(pressure,i-k),face));
            ++count;
        }
    }
}
RT value = rZero();
if (count>0u) {
    RT jacobi = rDiv(residual,rInt(int(count)));
    value = rDiv(rAdd(LDR(pressure,i),rMul(jacobi,rInt(2))),rInt(3));
}
STR(nextP,i,value);
)S");
    return spatial::gpuKernelSource(metal,
        {{"uint","src"},{"uint","grid"},{"uint","pressure"},{"uint","dst",false}},params,decl,R"S(
if (i>=p.stride.w) return;
uint width = p.c[5].w;
// Fixed division runs two 64-step loops. Compute this invariant once outside
// the particle and axis loops to avoid exhausting software GPU loop budgets.
RT halfCell = rDiv(rOne(),rInt(2));
uint cell = 0u;
RT f[3];
for (uint a=0u; a<3u; ++a) {
    RT x = LDR(src,i*width+a);
    int k = rFloorInt(x);
    cell += uint(k)*p.stride[a];
    f[a] = rSub(x,rInt(k));
}
if (cell>=p.dims.w) return;
for (uint a=0u; a<3u; ++a) {
    RT v = LDR(src,i*width+3u+a);
    if (width==15u) {
        int base[3];
        RT frac[3], slope[3], gradient[3];
        for (uint t=0u; t<3u; ++t) {
            RT shift = a==t ? rOne() : halfCell;
            RT pos = rSub(LDR(src,i*width+t),shift);
            RT last = rInt(int(p.dims[t]-1u));
            slope[t] = a==t || (rLt(rZero(),pos) && rLt(pos,last)) ? rOne() : rZero();
            if (a!=t) {
                if (rLt(pos,rZero())) pos = rZero();
                if (rLt(last,pos)) pos = last;
            }
            base[t] = rLt(pos,rZero()) ? -1 : rFloorInt(pos);
            frac[t] = rSub(pos,rInt(base[t]));
            gradient[t] = rZero();
        }
        v = rZero();
        for (uint bitset=0u; bitset<8u; ++bitset) {
            uint j = 0u;
            RT w[3], dw[3];
            bool valid = true;
            for (uint t=0u; t<3u; ++t) {
                bool high = ((bitset>>t)&1u)!=0u;
                int index = base[t]+(high ? 1 : 0);
                if (index<0 || index+(a==t ? 1 : 0)>=int(p.dims[t])) { valid = false; break; }
                j += uint(index)*p.stride[t];
                w[t] = high ? frac[t] : rSub(rOne(),frac[t]);
                dw[t] = high ? slope[t] : rNeg(slope[t]);
            }
            if (!valid) continue;
            RT change = rAdd(CR(a),rSub(LDR(pressure,j),LDR(pressure,j+p.stride[a])));
            RT face = rAdd(LDR(grid,j*4u+a),change);
            v = rAdd(v,rMul(face,rMul(rMul(w[0],w[1]),w[2])));
            for (uint t=0u; t<3u; ++t) {
                RT deriv = rMul(rMul(t==0u ? dw[0] : w[0], t==1u ? dw[1] : w[1]),t==2u ? dw[2] : w[2]);
                gradient[t] = rAdd(gradient[t],rMul(face,deriv));
            }
        }
        for (uint t=0u; t<3u; ++t) { STR(dst,i*width+6u+a*3u+t,gradient[t]); }
    } else {
    RT original = rZero(), delta = rZero();
    uint k = p.stride[a], c = (cell/k)%p.dims[a];
    for (uint side=0u; side<2u; ++side) {
        if (side==0u ? c+1u>=p.dims[a] : c==0u) continue;
        uint j = side==0u ? cell : cell-k;
        RT w = side==0u ? f[a] : rSub(rOne(),f[a]);
        RT change = rAdd(CR(a),rSub(LDR(pressure,j),LDR(pressure,j+k)));
        original = rAdd(original,rMul(LDR(grid,j*4u+a),w));
        delta = rAdd(delta,rMul(change,w));
    }
    v = rAdd(v,rAdd(delta,rMul(rSub(original,v),CR(10u))));
    }
    RT x = rAdd(LDR(src,i*width+a),rMul(v,CR(9u)));
    if (rLt(x,CR(3u+a))) { x = CR(3u+a); v = rZero(); }
    if (rLt(CR(6u+a),x)) { x = CR(6u+a); v = rZero(); }
    STR(dst,i*width+a,x);
    STR(dst,i*width+3u+a,v);
}
)S");
}
} // namespace flip_detail

struct FlipBuffers { gfx::BufferHandle src,dst,grid,p0,p1; };

template<class S> class GpuLiquaFlip {
    spatial::GpuKernelSet kernel_;
    std::vector<uint32_t> words_;
public:
    bool initialize(gfx::Device& d) {
        constexpr bool exact = compute::kGpuRealDeterministic<S>;
        if (!spatial::gpuKernelSupported(d,4)) return false;
        std::vector<spatial::GpuKernelSet::Source> kernels;
        for (uint32_t t=0; t<3; ++t)
            kernels.push_back({flip_detail::source(true,exact,t),flip_detail::source(false,exact,t),t==2 ? 4u : 3u});
        return kernel_.initialize(d,kernels,"LIQUA FLIP");
    }
    void shutdown(gfx::Device& d) { kernel_.shutdown(d); }
    bool step(gfx::Device& d, const BasicLiquaSolver<S>& solver, FlipBuffers b, uint32_t iterations=24) {
        FlipGrid g;
        if (!kernel_.ready(d) || !d.frameSerial() || !iterations || iterations>64 || !solver.size() ||
            !flipGrid(solver,g) || !spatial::gpuBuffersDistinct({b.src,b.dst,b.grid,b.p0,b.p1})) return false;
        const size_t size = sizeof(uint32_t)*compute::kGpuRealWords<S>;
        const uint32_t width = solver.apic() ? 15u : 6u;
        using spatial::gpu_query_detail::bufferFits;
        if (!bufferFits(d,b.src,solver.size()*width*size) || !bufferFits(d,b.dst,solver.size()*width*size) ||
            !bufferFits(d,b.grid,g.count*4*size) || !bufferFits(d,b.p0,g.count*size) ||
            !bufferFits(d,b.p1,g.count*size)) return false;
        flip_detail::Params p;
        p.dims = {g.size[0],g.size[1],g.size[2],g.count};
        p.stride = {1,g.stride[1],g.stride[2],uint32_t(solver.size())};
        const auto& c = solver.constants();
        words_.clear();
        for (auto xyz : {c.gravityDt,c.lo,c.hi})
            for (S v : flipAxes(xyz)) compute::gpuRealAppend(words_,v);
        compute::gpuRealAppend(words_,solver.params().dt);
        compute::gpuRealAppend(words_,S::fromRatio(1,20));
        for (size_t k=0; k<words_.size(); ++k) p.c[k/4][k%4] = words_[k];
        p.c[5][3] = width;
        if (!kernel_.encode(d,0,{b.src,b.grid,b.p0},&p,sizeof p,g.count)) return false;
        for (uint32_t t=0; t<iterations; ++t) {
            if (!kernel_.encode(d,1,{b.grid,b.p0,b.p1},&p,sizeof p,g.count)) return false;
            std::swap(b.p0,b.p1);
        }
        return kernel_.encode(d,2,{b.src,b.grid,b.p0,b.dst},&p,sizeof p,uint32_t(solver.size()));
    }
};
} // namespace aiverse::fluid
