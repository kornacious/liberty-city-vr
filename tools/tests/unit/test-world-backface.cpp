#include "../../../librw/src/vulkan/WorldBackface.h"
#include <cassert>
#include <cstdio>
#include <limits>
using namespace WorldBackface;
int main(){
    std::vector<Point> p={{0,0,0},{1,0,0},{1,1,0},{0,1,0},{0,0,1},{1,0,1},{1,1,1},{0,1,1}};
    std::vector<uint16_t> ix={0,2,1,0,3,2,4,5,6,4,6,7,0,1,5,0,5,4,1,2,6,1,6,5,2,3,7,2,7,6,3,0,4,3,4,7};
    auto check=[&](){return ClosedOutward(unsigned(p.size()),unsigned(ix.size()),ix.data(),[&](unsigned i){return p[i];});};
    assert(check());
    auto original=ix;
    ix.resize(ix.size()-3);assert(!check()); // open building
    ix=original;std::swap(ix[1],ix[2]);assert(!check()); // inconsistent winding
    ix=original;for(unsigned i=0;i<ix.size();i+=3)std::swap(ix[i+1],ix[i+2]);
    assert(!check()); // inward shell/interior geometry
    ix=original;ix.insert(ix.end(),original.begin(),original.begin()+3);assert(!check()); // non-manifold
    ix=original;ix[2]=ix[1];assert(!check());
    ix=original;ix[0]=99;assert(!check()); // malformed index
    ix=original;p[0][0]=std::numeric_limits<double>::quiet_NaN();assert(!check());p[0][0]=0;
    // Separate UV/material seams must not make a closed opaque object fail.
    std::vector<Point> seam;for(auto i:ix)seam.push_back(p[i]);
    const auto cube=p;p=seam;for(unsigned i=0;i<ix.size();++i)ix[i]=uint16_t(i);
    assert(check());
    // Two shells must each be outward; a large outward shell cannot hide
    // an inverted component just because the combined volume is positive.
    p=cube;ix=original;
    for(auto point:cube){point[0]+=3;p.push_back(point);}
    for(auto i:original)ix.push_back(uint16_t(i+8));assert(check());
    for(unsigned i=36;i<ix.size();i+=3)std::swap(ix[i+1],ix[i+2]);assert(!check());
    p=cube;ix=original;
    for(auto &point:p)for(double &v:point)v+=1000000;assert(check()); // stable translated volume
    assert(!ClosedOutward(4,MaxIndices+3,ix.data(),[&](unsigned i){return p[i];}));
    float m[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    assert(PositiveTransform(m));m[0]=-1;assert(!PositiveTransform(m));
    m[0]=0;assert(!PositiveTransform(m));m[0]=1;m[4]=1000000;assert(!PositiveTransform(m));
    m[4]=0;m[7]=std::numeric_limits<float>::quiet_NaN();assert(!PositiveTransform(m));
    const float centre[3]={0,0,0},inside[3]={0,0,0},edge[3]={1.25f,0,0},outside[3]={2,0,0};
    assert(!ViewerOutside(inside,centre,1));assert(!ViewerOutside(edge,centre,1));
    assert(ViewerOutside(outside,centre,1));assert(!ViewerOutside(outside,centre,-1));
    {
        // Open-bottom cube (drop bottom face indices 0..5).
        std::vector<uint16_t> openBottom(original.begin()+6,original.end());
        double openMaxZ=99.0;
        assert(OpenBottomOutward(unsigned(cube.size()),unsigned(openBottom.size()),openBottom.data(),
                                 [&](unsigned i){return cube[i];},openMaxZ));
        assert(std::abs(openMaxZ-0.0)<1e-9);

        // Open-top cube (drop roof indices 6..11) must be rejected.
        std::vector<uint16_t> openTop;
        openTop.insert(openTop.end(),original.begin(),original.begin()+6);
        openTop.insert(openTop.end(),original.begin()+12,original.end());
        assert(!OpenBottomOutward(unsigned(cube.size()),unsigned(openTop.size()),openTop.data(),
                                  [&](unsigned i){return cube[i];},openMaxZ));

        // Open side wall must be rejected.
        std::vector<uint16_t> openSide(openBottom.begin(),openBottom.end()-6);
        assert(!OpenBottomOutward(unsigned(cube.size()),unsigned(openSide.size()),openSide.data(),
                                  [&](unsigned i){return cube[i];},openMaxZ));

        // Inverted open-bottom shell must be rejected.
        auto invOpen=openBottom;
        for(unsigned i=0;i<invOpen.size();i+=3) std::swap(invOpen[i+1],invOpen[i+2]);
        assert(!OpenBottomOutward(unsigned(cube.size()),unsigned(invOpen.size()),invOpen.data(),
                                  [&](unsigned i){return cube[i];},openMaxZ));

        // Flat vertical 2-triangle quad must be rejected.
        std::vector<Point> quadP={{0,0,0},{1,0,0},{1,0,1},{0,0,1}};
        std::vector<uint16_t> quadIx={0,1,2,0,2,3};
        assert(!OpenBottomOutward(4,6,quadIx.data(),[&](unsigned i){return quadP[i];},openMaxZ));

        // Sloped foundation (z=0..0.4 on a 3m tall building) tracks max boundary Z.
        auto sloped=cube;
        for(unsigned i=0;i<4;++i) sloped[i+4][2]=3.0;
        sloped[1][2]=0.4; sloped[2][2]=0.4;
        assert(OpenBottomOutward(unsigned(sloped.size()),unsigned(openBottom.size()),openBottom.data(),
                                 [&](unsigned i){return sloped[i];},openMaxZ));
        assert(std::abs(openMaxZ-0.4)<1e-9);

        // Two open-bottom shells where the second is inverted must be rejected.
        auto twoP=cube;
        for(auto pt:cube){pt[0]+=3;twoP.push_back(pt);}
        auto twoIx=openBottom;
        for(auto idx:invOpen) twoIx.push_back(uint16_t(idx+8));
        assert(!OpenBottomOutward(unsigned(twoP.size()),unsigned(twoIx.size()),twoIx.data(),
                                  [&](unsigned i){return twoP[i];},openMaxZ));

        // ViewerOutsideBox on elongated block where bounding sphere would miss.
        const float boxExtent[3]={50.0f,5.0f,5.0f};
        const float sideOutside[3]={0.0f,6.0f,0.0f};
        const float sideMargin[3]={0.0f,5.2f,0.0f};
        const float nanEye[3]={0.0f,std::numeric_limits<float>::quiet_NaN(),0.0f};
        assert(!ViewerOutside(sideOutside,centre,50.5f));
        assert(ViewerOutsideBox(sideOutside,centre,boxExtent));
        assert(!ViewerOutsideBox(sideMargin,centre,boxExtent));
        assert(!ViewerOutsideBox(inside,centre,boxExtent));
        assert(!ViewerOutsideBox(nanEye,centre,boxExtent));
    }
    std::puts("PASS: closed outward shells, exact seam welding, open/two-sided and malformed rejection, component winding, transforms and stereo viewer margin.");
}
