// Conservative advancement. A separating plane remains valid until the
// fastest approaching pair of projected vertices has closed its gap.
AIV_SWEEP(
    float timeHit=0.f;
    float fraction=1.f;
    V normal=zero;
    for(int iteration=0;iteration<64;++iteration){
        V a[3],b[3];
        for(int i=0;i<3;++i){
            a[i]=mixPoint(p[i],q[i],timeHit);
            b[i]=mixPoint(p[i+3],q[i+3],timeHit);
        }
        V centres=sub(b[0],a[0]);
        float gap;
        AIV_AXES_BODY
        float closing=-1e30f;
        for(int i=0;i<3;++i)for(int j=3;j<6;++j)
            closing=hi(closing,dp(normal,sub(sub(q[i],p[i]),sub(q[j],p[j]))));
        if(gap<=skin+1e-6f){
            // Leave resting and separating contacts to the discrete solver.
            if(timeHit>0.f || (gap>0.f && closing>0.f))fraction=timeHit;
            break;
        }
        if(closing<=0.f)break;
        float nextTime=timeHit+(gap-skin)/closing;
        if(nextTime>=1.f)break;
        if(nextTime<=timeHit || iteration==63){fraction=timeHit;break;}
        timeHit=nextTime;
    }
)
