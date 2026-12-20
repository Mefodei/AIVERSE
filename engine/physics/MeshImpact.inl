// Isotropic mesh inertia. Match Box3D's scalar normal constraint, then
// bound the sliding impulse by the Coulomb cone at this point.
AIV_IMPACT(
    float vn=dp(relative,normal);
    V armA=cp(ra,normal),armB=cp(rb,normal);
    float kn=invMass+invA*dp(armA,armA)+invB*dp(armB,armB);
    float j=kn>0.f && vn<0.f ? -(1.f+bounce)*vn/kn : 0.f;
    V impulse=times(j,normal);
    V after=plus(relative,plus(times(j*invA,cp(armA,ra)),times(j*invB,cp(armB,rb))));
    V slip=minusV(after,times(dp(after,normal),normal));
    float speed=magnitude(slip);
    if(speed>1e-6f && friction>0.f && j>0.f){
        V t=times(1.f/speed,slip);
        V ta=cp(ra,t),tb=cp(rb,t);
        float kt=invMass+invA*dp(ta,ta)+invB*dp(tb,tb);
        impulse=minusV(impulse,times(lo(friction*j,speed/kt),t));
    }
)
