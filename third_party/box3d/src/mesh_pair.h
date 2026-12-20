// SPDX-License-Identifier: MIT
// AIVERSE extension to the Box3D mesh contact path. The existing BVHs,
// distance solver, manifold reduction, warm start and impulse solver own their work.
#pragma once
#include "math_internal.h"

#include "mesh_pair_axes.h"

// Stream candidates into bounded patches. Reduce a full patch before continuing
// traversal, never truncate the triangle search to the first leaf.
enum { b3_pairPatchCount=8, b3_pairPatchPoints=16 };
typedef struct b3MeshPairContext
{
    const b3Mesh* meshB;
    b3Transform toB;
    b3Vec3 a[3];
    int triangleA;
    float margin;
    b3Cluster* patches;
    int count;
    b3Arena scratch;
} b3MeshPairContext;

static void b3PairPoint(b3MeshPairContext* ctx,b3Vec3 normal,b3Vec3 point,float depth,int triangleB,int feature)
{
    int k=0;
    for(;k<ctx->count;++k)
        if(b3Dot(ctx->patches[k].manifoldNormal,normal)>.995f)break;
    if(k==ctx->count){
        if(k==b3_pairPatchCount)return;
        ctx->patches[k].manifoldNormal=normal;
        ctx->patches[k].triangleNormal=normal;
        ctx->count++;
    }
    b3Cluster* cluster=ctx->patches+k;
    uint32_t id=((uint32_t)triangleB<<3)|(uint32_t)feature;
    b3LocalManifoldPoint p={0};
    p.point=point;
    p.separation=depth;
    p.triangleIndex=ctx->triangleA;
    p.triangleFeature=b3_featureTriangleFace;
    p.pair=(b3FeaturePair){(uint8_t)(id>>24),(uint8_t)(id>>16),(uint8_t)(id>>8),(uint8_t)id};
    for(int i=0;i<cluster->pointCount;++i){
        b3LocalManifoldPoint* old=cluster->points+i;
        if(b3LengthSquared(b3Sub(point,old->point))<1e-10f){
            if(depth<old->separation)*old=p;
            return;
        }
    }
    if(cluster->pointCount==b3_pairPatchPoints)
        cluster->pointCount=b3ReduceCluster(cluster->points,cluster->pointCount,cluster->manifoldNormal,ctx->scratch);
    cluster->points[cluster->pointCount++]=p;
}

static bool b3MeshPairLeafB(b3Vec3 v0,b3Vec3 v1,b3Vec3 v2,int triangleB,void* context)
{
    b3MeshPairContext* ctx=context;
    const b3Vec3* a=ctx->a;
    const b3Vec3 b[3]={v0,v1,v2};
    b3Vec3 normal;
    float gap=b3MeshPairAxes(a,b,b3Neg(ctx->toB.p),&normal);
    if(gap>ctx->margin)return true;

    b3DistanceInput input={0};
    input.proxyA=(b3ShapeProxy){a,3,0};
    input.proxyB=(b3ShapeProxy){b,3,0};
    input.transform=b3Transform_identity;
    b3SimplexCache cache={0};
    b3DistanceOutput hit=b3ShapeDistance(&input,&cache,NULL,0);
    if(hit.distance>ctx->margin)return true;
    if(hit.distance>1e-6f){
        normal=hit.normal;
        gap=hit.distance;
    }
    if(!b3IsValidVec3(normal)||b3LengthSquared(normal)<.99f)return true;
    b3PairPoint(ctx,normal,b3Lerp(hit.pointA,hit.pointB,.5f),gap,triangleB,0);

    // Flat surfaces need support at the edge of the overlap, not just one GJK witness.
    for(int i=0;i<6;++i){
        const b3Vec3* target=i<3?b:a;
        b3Vec3 p=i<3?a[i]:b[i-3];
        b3Vec3 q=b3ClosestPointOnTriangle(target[0],target[1],target[2],p).point;
        b3Vec3 d=i<3?b3Sub(q,p):b3Sub(p,q);
        if(b3LengthSquared(d)<=ctx->margin*ctx->margin &&
           b3LengthSquared(b3Cross(normal,d))<1e-10f && b3Dot(normal,d)>=-1e-6f)
            b3PairPoint(ctx,normal,b3Lerp(p,q,.5f),b3Dot(normal,d),triangleB,i+1);
    }
    return true;
}

static b3AABB b3PairExpand(b3AABB box,float margin)
{
    b3Vec3 e={margin,margin,margin};
    return (b3AABB){b3Sub(box.lowerBound,e),b3Add(box.upperBound,e)};
}

static bool b3MeshPairLeafA(b3Vec3 a,b3Vec3 b,b3Vec3 c,int index,void* context)
{
    b3MeshPairContext* ctx=context;
    ctx->triangleA=index;
    ctx->a[0]=b3TransformPoint(ctx->toB,a);
    ctx->a[1]=b3TransformPoint(ctx->toB,b);
    ctx->a[2]=b3TransformPoint(ctx->toB,c);
    b3AABB box={b3Min(ctx->a[0],b3Min(ctx->a[1],ctx->a[2])),b3Max(ctx->a[0],b3Max(ctx->a[1],ctx->a[2]))};
    b3QueryMesh(ctx->meshB,b3PairExpand(box,ctx->margin),b3MeshPairLeafB,ctx);
    return true;
}

static int b3CollideMeshPair(b3Cluster** result,const b3Mesh* a,const b3Mesh* b,b3Transform toB,
                             bool speculative,b3Arena* arena)
{
    b3MeshPairContext ctx={0};
    ctx.meshB=b;
    ctx.toB=toB;
    ctx.margin=speculative?B3_SPECULATIVE_DISTANCE:B3_MESH_REST_OFFSET;
    ctx.patches=b3Bump(arena,b3_pairPatchCount*sizeof(b3Cluster));
    for(int i=0;i<b3_pairPatchCount;++i){
        ctx.patches[i]=(b3Cluster){0};
        ctx.patches[i].points=b3Bump(arena,b3_pairPatchPoints*sizeof(b3LocalManifoldPoint));
    }
    ctx.scratch=*arena;
    b3AABB bounds=b3ComputeMeshAABB(b->data,b3InvertTransform(toB),b->scale);
    b3QueryMesh(a,b3PairExpand(bounds,ctx.margin),b3MeshPairLeafA,&ctx);
    for(int i=0;i<ctx.count;++i){
        b3Cluster* cluster=ctx.patches+i;
        cluster->pointCount=b3ReduceCluster(cluster->points,cluster->pointCount,cluster->manifoldNormal,*arena);
    }
    *result=ctx.patches;
    return ctx.count;
}
