#pragma once
#include "OpaqueOrder.h"
#include <cmath>
#include <cstdint>

namespace StaticInstances {
constexpr unsigned Window=128,MaxInstances=32;
constexpr float Radius=64.0f,CutoutRadius=1024.0f,ScreenMargin=0.004f;
struct Bounds {
    OpaqueOrder::Interval depth{};
    float left[2]{},right[2]{},bottom[2]{},top[2]{};
    bool valid=false;
};
struct Stats {
    uint32_t queued=0,groups=0,instances=0,savedDraws=0;
    uint32_t rejectState=0,rejectBounds=0,rejectOrder=0,rejectSpatial=0;
    uint32_t pipelineMiss=0,allocationFailure=0;
    uint64_t sourceIndices=0,emittedIndices=0;
    double flushMs=0;
};
inline bool FiniteBounds(const Bounds &a){
    if(!a.valid)return false;
    for(unsigned e=0;e<2;++e)
        if(!std::isfinite(a.left[e])||!std::isfinite(a.right[e])||
           !std::isfinite(a.bottom[e])||!std::isfinite(a.top[e])||
           !std::isfinite(a.depth.nearDepth[e])||!std::isfinite(a.depth.farDepth[e])||
           a.left[e]>a.right[e]||a.bottom[e]>a.top[e]||
           a.depth.nearDepth[e]<0||a.depth.farDepth[e]>1||
           a.depth.nearDepth[e]>a.depth.farDepth[e])return false;
    return true;
}
// Opaque depth-writing draws commute if their conservative depth intervals
// are separated. Across a blending/alpha barrier, require pixel separation.
inline bool CanCrossValid(const Bounds &moving,const Bounds &barrier,bool opaqueBarrier){
    for(unsigned e=0;e<2;++e){
        const bool screen=moving.right[e]+ScreenMargin<barrier.left[e] ||
            barrier.right[e]+ScreenMargin<moving.left[e] ||
            moving.top[e]+ScreenMargin<barrier.bottom[e] ||
            barrier.top[e]+ScreenMargin<moving.bottom[e];
        const bool depth=opaqueBarrier &&
            (moving.depth.farDepth[e]+0.0001f<barrier.depth.nearDepth[e] ||
             barrier.depth.farDepth[e]+0.0001f<moving.depth.nearDepth[e]);
        if(!screen&&!depth)return false;
    }
    return true;
}
inline bool CanCross(const Bounds &moving,const Bounds &barrier,bool opaqueBarrier){
    if(!FiniteBounds(moving)||!FiniteBounds(barrier))return false;
    return CanCrossValid(moving,barrier,opaqueBarrier);
}
inline bool NearbyRadius(const float a[3],const float b[3],float radius){
    double squared=0;
    for(unsigned j=0;j<3;++j){
        if(!std::isfinite(a[j])||!std::isfinite(b[j]))return false;
        const double d=double(a[j])-b[j];squared+=d*d;
    }
    return squared<=double(radius)*radius;
}
inline bool Nearby(const float a[3],const float b[3]){
    return NearbyRadius(a,b,Radius);
}
namespace detail {
template<class T> inline bool IsCutout(const T &,int){return false;}
template<class T> inline auto IsCutout(const T &x,long)->decltype(bool(x.cutout)){return bool(x.cutout);}
}
// A planned group is emitted at its first draw. Every unconsumed draw crossed
// by each later member must be proven independent; selected members retain
// their original instance order. A failed proof never changes the source list.
template<class Item,class Match>
unsigned Plan(const Item *items,unsigned count,unsigned first,const bool *used,
              unsigned *selected,Match match,Stats &stats,const unsigned *nextCandidate=nullptr){
    unsigned n=1;selected[0]=first;
    const bool firstOpaque=items[first].opaque;
    const bool firstCutout=!firstOpaque && detail::IsCutout(items[first],0L);
    if(!firstOpaque && !firstCutout)return n;
    const float radius=firstCutout?CutoutRadius:Radius;
    const unsigned startCandidate=nextCandidate?nextCandidate[first]:first+1;
    if(startCandidate>=count)return n;
    bool member[Window]={};member[first]=true;
    uint8_t validBounds[Window]={};
    auto isValidBounds=[&](unsigned idx){
        uint8_t &state=validBounds[idx];
        if(!state)state=FiniteBounds(items[idx].bounds)?1:2;
        return state==1;
    };
    for(unsigned j=startCandidate;
        j<count && n<MaxInstances;j=nextCandidate?nextCandidate[j]:j+1){
        const bool candOpaque=items[j].opaque;
        const bool candCutout=!candOpaque && detail::IsCutout(items[j],0L);
        if(used[j]||candOpaque!=firstOpaque||candCutout!=firstCutout||!match(items[first],items[j]))continue;
        if(!NearbyRadius(items[first].position,items[j].position,radius)){++stats.rejectSpatial;continue;}
        bool safe=isValidBounds(j);
        for(unsigned k=first+1;safe && k<j;++k){
            const bool allowDepthCross=firstOpaque && items[k].opaque;
            if(!used[k]&&!member[k]&&(!isValidBounds(k)||!CanCrossValid(items[j].bounds,items[k].bounds,allowDepthCross))){
                safe=false;break;
            }
        }
        if(!safe){++stats.rejectOrder;continue;}
        member[j]=true;selected[n++]=j;
    }
    return n;
}
}

namespace StaticMeshVisibility {

struct Bounds {
    float minimum[3], maximum[3];
    bool valid;
};

// Pull the play-space frusta back into model space once per atomic.
struct Frusta {
    double planes[2][5][4];
    bool valid=true;

    Frusta(const float source[2][5][4],const float model[16]) {
        for(unsigned eye=0;eye<2;++eye)
            for(unsigned plane=0;plane<5;++plane)
                for(unsigned column=0;column<4;++column){
                    double value=column==3?source[eye][plane][3]:0.0;
                    for(unsigned axis=0;axis<3;++axis)
                        value+=double(source[eye][plane][axis])*model[column*4+axis];
                    planes[eye][plane][column]=value;
                    valid=valid&&std::isfinite(value);
                }
    }

    bool Visible(const Bounds &bounds) const {
        if(!valid||!bounds.valid) return true;
        for(const auto &eye:planes){
            bool rejected=false;
            for(const auto &plane:eye){
                double farthest=plane[3];
                double magnitude=std::abs(plane[3]);
                for(unsigned axis=0;axis<3;++axis){
                    const double term=plane[axis]*(plane[axis]<0?bounds.minimum[axis]:bounds.maximum[axis]);
                    farthest+=term;
                    magnitude+=std::abs(term);
                }
                // The side planes are normalized in play space. Allow
                // subpixel/rasterization error and cancellation at large coordinates.
                if(farthest < -0.25-0.00001*magnitude){
                    rejected=true;
                    break;
                }
            }
            if(!rejected) return true;
        }
        return false;
    }
};

}
