#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <new>
#include <vector>

namespace WorldBackface {
struct Stats {
    uint32_t candidates=0,draws=0,rejectState=0,rejectGeometry=0,rejectView=0,rejectTransform=0,certifications=0;
    uint64_t indices=0;
    double certifyMs=0;
};
constexpr unsigned MaxVertices=8192,MaxIndices=24576;
using Point=std::array<double,3>;
inline Point Sub(Point a,Point b){return {a[0]-b[0],a[1]-b[1],a[2]-b[2]};}
inline Point Cross(Point a,Point b){return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};}
inline double Dot(Point a,Point b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
inline bool PositiveTransform(const float *m){
    for(unsigned i=0;i<16;++i)if(!std::isfinite(m[i]))return false;
    Point a={m[0],m[1],m[2]},b={m[4],m[5],m[6]},c={m[8],m[9],m[10]};
    const double scale=std::sqrt(Dot(a,a)*Dot(b,b)*Dot(c,c));
    return scale>1e-12 && Dot(a,Cross(b,c))>scale*1e-5;
}
inline bool ViewerOutside(const float *eye,const float *centre,float radius){
    if(!std::isfinite(radius)||radius<=0)return false;
    double squared=0;
    for(unsigned i=0;i<3;++i){
        if(!std::isfinite(eye[i])||!std::isfinite(centre[i]))return false;
        const double d=double(eye[i])-centre[i];squared+=d*d;
    }
    // A conservative head-centred allowance covers both eye positions.
    return squared>double(radius+0.25f)*(radius+0.25f);
}
inline bool ViewerOutsideBox(const float *eye,const float *centre,const float *extent){
    for(unsigned i=0;i<3;++i){
        if(!std::isfinite(eye[i])||!std::isfinite(centre[i])||!std::isfinite(extent[i])||extent[i]<0.0f)
            return false;
    }
    constexpr double margin=0.25;
    return std::fabs(double(eye[0])-centre[0])>double(extent[0])+margin ||
           std::fabs(double(eye[1])-centre[1])>double(extent[1])+margin ||
           std::fabs(double(eye[2])-centre[2])>double(extent[2])+margin;
}
// Exact-position welding joins UV/material seams without closing actual gaps.
// Every component must be a closed, consistently oriented, outward shell.
// Open, inverted, degenerate, non-manifold and excessively large meshes fail
// closed. This is a certificate of topology/winding, not a simplification.
template<class Position>
bool ClosedOutward(unsigned vertices,unsigned count,const uint16_t *indices,Position position){
    if(!indices||vertices<4||vertices>MaxVertices||count<12||count>MaxIndices||count%3)return false;
    std::map<Point,unsigned> welded;
    std::vector<unsigned> remap(vertices);
    std::vector<Point> points;
    Point lo{},hi{};
    for(unsigned i=0;i<vertices;++i){
        const Point p=position(i);
        for(double v:p)if(!std::isfinite(v))return false;
        if(!i)lo=hi=p;
        for(unsigned a=0;a<3;++a){lo[a]=std::min(lo[a],p[a]);hi[a]=std::max(hi[a],p[a]);}
        auto inserted=welded.emplace(p,unsigned(points.size()));
        if(inserted.second)points.push_back(p);
        remap[i]=inserted.first->second;
    }
    const double extent=std::max({hi[0]-lo[0],hi[1]-lo[1],hi[2]-lo[2]});
    if(extent<=1e-6)return false;
    const unsigned faces=count/3;
    std::vector<unsigned> parent(faces);
    for(unsigned i=0;i<faces;++i)parent[i]=i;
    auto root=[&](unsigned a){while(parent[a]!=a){parent[a]=parent[parent[a]];a=parent[a];}return a;};
    struct Edge {unsigned face=0,count=0;int direction=0;};
    std::map<std::pair<unsigned,unsigned>,Edge> edges;
    std::vector<double> volume(faces);
    for(unsigned f=0;f<faces;++f){
        unsigned v[3];
        for(unsigned k=0;k<3;++k){if(indices[f*3+k]>=vertices)return false;v[k]=remap[indices[f*3+k]];}
        if(v[0]==v[1]||v[1]==v[2]||v[0]==v[2])return false;
        const Point a=points[v[0]],b=points[v[1]],c=points[v[2]];
        const Point normal=Cross(Sub(b,a),Sub(c,a));
        if(Dot(normal,normal)<=extent*extent*extent*extent*1e-20)return false;
        volume[f]=Dot(Sub(a,lo),Cross(Sub(b,lo),Sub(c,lo)));
        for(unsigned k=0;k<3;++k){
            const unsigned x=v[k],y=v[(k+1)%3];
            Edge &e=edges[{std::min(x,y),std::max(x,y)}];
            if(!e.count)e.face=f;
            else parent[root(f)]=root(e.face);
            if(++e.count>2)return false;
            e.direction+=x<y?1:-1;
        }
    }
    for(const auto &entry:edges)if(entry.second.count!=2||entry.second.direction)return false;
    std::vector<double> sums(faces);
    for(unsigned f=0;f<faces;++f)sums[root(f)]+=volume[f];
    const double tolerance=extent*extent*extent*1e-9;
    for(unsigned f=0;f<faces;++f)if(root(f)==f&&sums[f]<=tolerance)return false;
    return true;
}

// Certifies open upward-facing surfaces (roads, sidewalks, flat ground tiles)
// whose triangles all face +Z in GTA world space; safe to backface-cull when
// the viewer's head is above the surface's top Z bound.
template<class Position>
bool UpwardOpenSurface(unsigned vertices,unsigned count,const uint16_t *indices,Position position){
    if(!indices||vertices<3||vertices>MaxVertices||count<3||count>MaxIndices||count%3)return false;
    const unsigned faces=count/3;
    unsigned validFaces=0;
    for(unsigned f=0;f<faces;++f){
        unsigned v[3];
        for(unsigned k=0;k<3;++k){if(indices[f*3+k]>=vertices)return false;v[k]=indices[f*3+k];}
        if(v[0]==v[1]||v[1]==v[2]||v[0]==v[2])continue;
        const Point a=position(v[0]),b=position(v[1]),c=position(v[2]);
        for(const Point &p:{a,b,c})for(double val:p)if(!std::isfinite(val))return false;
        const Point n=Cross(Sub(b,a),Sub(c,a));
        const double lenSq=Dot(n,n);
        if(lenSq<=1e-18)continue;
        if(n[2]<=0.0 || n[2]*n[2] < 0.1225*lenSq)return false;
        ++validFaces;
    }
    return validFaces>0;
}

// Certifies consistently oriented outward manifold shells whose open boundary
// edges form closed loops confined to the bottom foundation (typical GTA III
// buildings without an underground floor polygon). Safe to backface-cull when
// the viewer is outside the bounding box AND strictly above openMaxZ.
template<class Position>
bool OpenBottomOutward(unsigned vertices,unsigned count,const uint16_t *indices,Position position,
                       double &openMaxZ){
    openMaxZ=0.0;
    if(!indices||vertices<4||vertices>MaxVertices||count<9||count>MaxIndices||count%3)return false;
    std::map<Point,unsigned> welded;
    std::vector<unsigned> remap(vertices);
    std::vector<Point> points;
    Point lo{},hi{};
    for(unsigned i=0;i<vertices;++i){
        const Point p=position(i);
        for(double v:p)if(!std::isfinite(v))return false;
        if(!i)lo=hi=p;
        for(unsigned a=0;a<3;++a){lo[a]=std::min(lo[a],p[a]);hi[a]=std::max(hi[a],p[a]);}
        auto inserted=welded.emplace(p,unsigned(points.size()));
        if(inserted.second)points.push_back(p);
        remap[i]=inserted.first->second;
    }
    const double extentX=hi[0]-lo[0],extentY=hi[1]-lo[1],extentZ=hi[2]-lo[2];
    const double extent=std::max({extentX,extentY,extentZ});
    if(extent<=1e-6||extentZ<=0.5)return false;
    const unsigned faces=count/3;
    std::vector<unsigned> parent(faces);
    for(unsigned i=0;i<faces;++i)parent[i]=i;
    auto root=[&](unsigned a){while(parent[a]!=a){parent[a]=parent[parent[a]];a=parent[a];}return a;};
    struct Edge {unsigned face=0,count=0,from=0,to=0;int direction=0;};
    std::map<std::pair<unsigned,unsigned>,Edge> edges;
    std::vector<double> volume(faces);
    for(unsigned f=0;f<faces;++f){
        unsigned v[3];
        for(unsigned k=0;k<3;++k){if(indices[f*3+k]>=vertices)return false;v[k]=remap[indices[f*3+k]];}
        if(v[0]==v[1]||v[1]==v[2]||v[0]==v[2])return false;
        const Point a=points[v[0]],b=points[v[1]],c=points[v[2]];
        const Point normal=Cross(Sub(b,a),Sub(c,a));
        if(Dot(normal,normal)<=extent*extent*extent*extent*1e-20)return false;
        volume[f]=Dot(Sub(a,lo),Cross(Sub(b,lo),Sub(c,lo)));
        for(unsigned k=0;k<3;++k){
            const unsigned x=v[k],y=v[(k+1)%3];
            Edge &e=edges[{std::min(x,y),std::max(x,y)}];
            if(!e.count){e.face=f;e.from=x;e.to=y;}
            else parent[root(f)]=root(e.face);
            if(++e.count>2)return false;
            e.direction+=x<y?1:-1;
        }
    }
    std::vector<int> boundaryBalance(points.size(),0);
    std::vector<double> compMinZ(faces,hi[2]),compMaxZ(faces,lo[2]);
    for(unsigned f=0;f<faces;++f){
        const unsigned r=root(f);
        for(unsigned k=0;k<3;++k){
            const double z=points[remap[indices[f*3+k]]][2];
            compMinZ[r]=std::min(compMinZ[r],z);
            compMaxZ[r]=std::max(compMaxZ[r],z);
        }
    }
    std::vector<double> sums(faces,0.0);
    for(unsigned f=0;f<faces;++f)sums[root(f)]+=volume[f];
    const Point capCenter={(lo[0]+hi[0])*0.5,(lo[1]+hi[1])*0.5,lo[2]};
    unsigned boundaryCount=0;
    double maxBoundaryZ=lo[2];
    for(const auto &entry:edges){
        const Edge &e=entry.second;
        if(e.count==2){
            if(e.direction!=0)return false;
            continue;
        }
        // Open boundary edge (count == 1): must lie near the bottom of its component.
        ++boundaryCount;
        const unsigned r=root(e.face);
        const double compHeight=compMaxZ[r]-compMinZ[r];
        if(compHeight<=0.5)return false;
        const double compTol=std::min(2.0,compHeight*0.25);
        const Point &pa=points[e.from],&pb=points[e.to];
        if(pa[2]>compMinZ[r]+compTol||pb[2]>compMinZ[r]+compTol)return false;
        maxBoundaryZ=std::max(maxBoundaryZ,std::max(pa[2],pb[2]));
        ++boundaryBalance[e.from];
        --boundaryBalance[e.to];
        // Virtually cap the open bottom loop with downward triangle (pb, pa, capCenter).
        sums[r]+=Dot(Sub(pb,lo),Cross(Sub(pa,lo),Sub(capCenter,lo)));
    }
    if(boundaryCount<3)return false;
    for(int bal:boundaryBalance)if(bal!=0)return false;
    const double tolerance=extent*extent*extent*1e-9;
    for(unsigned f=0;f<faces;++f)if(root(f)==f&&sums[f]<=tolerance)return false;
    openMaxZ=maxBoundaryZ;
    return true;
}
}
