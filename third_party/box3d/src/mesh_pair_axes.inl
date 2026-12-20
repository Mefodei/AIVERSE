// SPDX-License-Identifier: MIT
// AIVERSE extension. One SAT body for C, Metal and GLSL. Inputs are in frame B.
// Face normals and the nine edge cross products separate nonparallel triangles.
// In a common plane test the six edge normals so sprites can slide edge-on.
AIV_PAIR_AXES(
    V na = unit(cp(sub(a[1],a[0]),sub(a[2],a[0])));
    V nb = unit(cp(sub(b[1],b[0]),sub(b[2],b[0])));
    bool parallel = dp(cp(na,nb),cp(na,nb)) < 1e-10f;
    bool planar = parallel && absolute(dp(na,sub(b[0],a[0]))) < 1e-6f
        && dp(cp(na,centres),cp(na,centres)) > 1e-10f;
    gap = -1e30f;
    normal = na;
    int count = planar ? 6 : (parallel ? 7 : 11);
    for(int k=0;k<count;++k){
        V axis;
        if(parallel && (planar || k>0)){
            int edge=k-(planar?0:1);
            int i=edge%3;
            axis=cp(na,edge<3?sub(a[(i+1)%3],a[i]):sub(b[(i+1)%3],b[i]));
        }else if(k<2){
            axis=k==0?na:nb;
        }else{
            int i=(k-2)/3;
            int j=(k-2)%3;
            axis=cp(sub(a[(i+1)%3],a[i]),sub(b[(j+1)%3],b[j]));
        }
        if(dp(axis,axis)<1e-20f)continue;
        axis=unit(axis);
        float a0=dp(axis,a[0]),a1=dp(axis,a[1]),a2=dp(axis,a[2]);
        float b0=dp(axis,b[0]),b1=dp(axis,b[1]),b2=dp(axis,b[2]);
        float forward=lo(b0,lo(b1,b2))-hi(a0,hi(a1,a2));
        float reverse=lo(a0,lo(a1,a2))-hi(b0,hi(b1,b2));
        float separation=hi(forward,reverse);
        if(separation>gap){
            gap=separation;
            bool flip=absolute(forward-reverse)<1e-6f?dp(axis,centres)<0.f:reverse>forward;
            normal=flip?negate(axis):axis;
        }
    }
)
