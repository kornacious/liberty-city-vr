#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace rw { namespace vulkan {
namespace UniformAlphaPolicy {
enum Pass { Solid=1,Faint=2,Both=Solid|Faint };
struct BoundStats {
    uint32_t candidates=0,solidPassesSkipped=0;
    uint64_t indicesSkipped=0;
    uint32_t uploadedSolidSkipped=0,uploadedFaintSkipped=0;
    uint32_t foliageFaintSkipped=0;
};
// Keep a conservative envelope across writes. An overwritten level can widen
// it, and a level with unknown contents prevents a proof until it is uploaded.
struct UploadedRange {
    uint32_t levels;
    uint8_t minimum,maximum;

    void Observe(const uint8_t *pixels,std::size_t texels,unsigned level,unsigned count){
        if(level>=31 || count==0 || count>31-level)return;
        const uint32_t mask=((uint32_t(1)<<count)-1)<<level;
        if(!pixels || texels==0){levels&=~mask;return;}
        if(levels==0){minimum=255;maximum=0;}
        for(std::size_t i=0;i<texels && (minimum!=0 || maximum!=255);++i){
            const uint8_t alpha=pixels[i*4+3];
            if(alpha<minimum)minimum=alpha;
            if(alpha>maximum)maximum=alpha;
        }
        levels|=mask;
    }

    bool Complete(unsigned count) const {
        return count>0 && count<=31 && levels==((uint32_t(1)<<count)-1);
    }
};
// Much wider than float roundoff, but smaller than one authored 8-bit step.
constexpr float Margin=1.0f/1024.0f;
inline unsigned Select(float alpha,float reference){
    // Zero has no negative-reference encoding; endpoint/invalid references
    // and near-threshold values retain the original two-pass behavior.
    if(!std::isfinite(alpha)||!std::isfinite(reference)||alpha<0||alpha>1||
       reference<=Margin||reference>=1-Margin)return Both;
    if(alpha-reference>Margin)return Solid;
    if(reference-alpha>Margin)return Faint;
    return Both;
}
// An upper bound can prove the solid half empty, never the faint half empty.
inline unsigned FromUpperBound(float maximum,float reference){
    return Select(maximum,reference)==Faint ? Faint : Both;
}
inline unsigned FromUploadedRange(const UploadedRange &range,unsigned levels,
                                  float modulation,float reference){
    if(!range.Complete(levels))return Both;
    if(Select(modulation*(range.minimum/255.f),reference)==Solid)return Solid;
    return FromUpperBound(modulation*(range.maximum/255.f),reference);
}

// Conservative alpha envelope scanners for DXT/BC compressed texture blocks.
// Returns false if input is null/empty/malformed; otherwise widens [minA, maxA].
inline bool ScanBcAlphaRange(const uint8_t *blocks, std::size_t byteSize, int dxt,
                             uint8_t &minA, uint8_t &maxA){
    if(!blocks || byteSize == 0) return false;
    if(dxt == 1){
        const std::size_t count = byteSize / 8u;
        if(count == 0) return false;
        for(std::size_t b = 0; b < count && (minA != 0 || maxA != 255); ++b){
            const uint8_t *src = blocks + b * 8u;
            const uint32_t c0 = uint32_t(src[0]) | (uint32_t(src[1]) << 8);
            const uint32_t c1 = uint32_t(src[2]) | (uint32_t(src[3]) << 8);
            if(c0 > c1){
                maxA = 255;
            }else{
                const uint32_t idx = uint32_t(src[4]) | (uint32_t(src[5]) << 8) |
                    (uint32_t(src[6]) << 16) | (uint32_t(src[7]) << 24);
                for(uint32_t p = 0; p < 16u; ++p){
                    const uint8_t a = (((idx >> (p * 2u)) & 3u) == 3u) ? 0u : 255u;
                    if(a < minA) minA = a;
                    if(a > maxA) maxA = a;
                }
            }
        }
        return true;
    }
    if(dxt == 2 || dxt == 3){
        const std::size_t count = byteSize / 16u;
        if(count == 0) return false;
        for(std::size_t b = 0; b < count && (minA != 0 || maxA != 255); ++b){
            const uint8_t *src = blocks + b * 16u;
            for(std::size_t byteIdx = 0; byteIdx < 8u; ++byteIdx){
                const uint8_t lo = src[byteIdx] & 0x0Fu;
                const uint8_t hi = (src[byteIdx] >> 4) & 0x0Fu;
                const uint8_t a0 = uint8_t((lo << 4) | lo);
                const uint8_t a1 = uint8_t((hi << 4) | hi);
                if(a0 < minA) minA = a0;
                if(a0 > maxA) maxA = a0;
                if(a1 < minA) minA = a1;
                if(a1 > maxA) maxA = a1;
            }
        }
        return true;
    }
    if(dxt == 4 || dxt == 5){
        const std::size_t count = byteSize / 16u;
        if(count == 0) return false;
        for(std::size_t b = 0; b < count && (minA != 0 || maxA != 255); ++b){
            const uint8_t *src = blocks + b * 16u;
            const uint32_t a0 = src[0], a1 = src[1];
            uint8_t pal[8];
            pal[0] = uint8_t(a0);
            pal[1] = uint8_t(a1);
            if(a0 > a1){
                pal[2] = uint8_t((6u * a0 + 1u * a1 + 3u) / 7u);
                pal[3] = uint8_t((5u * a0 + 2u * a1 + 3u) / 7u);
                pal[4] = uint8_t((4u * a0 + 3u * a1 + 3u) / 7u);
                pal[5] = uint8_t((3u * a0 + 4u * a1 + 3u) / 7u);
                pal[6] = uint8_t((2u * a0 + 5u * a1 + 3u) / 7u);
                pal[7] = uint8_t((1u * a0 + 6u * a1 + 3u) / 7u);
            }else{
                pal[2] = uint8_t((4u * a0 + 1u * a1 + 2u) / 5u);
                pal[3] = uint8_t((3u * a0 + 2u * a1 + 2u) / 5u);
                pal[4] = uint8_t((2u * a0 + 3u * a1 + 2u) / 5u);
                pal[5] = uint8_t((1u * a0 + 4u * a1 + 2u) / 5u);
                pal[6] = 0u;
                pal[7] = 255u;
            }
            uint64_t bits = 0;
            for(unsigned k = 0; k < 6u; ++k)
                bits |= uint64_t(src[2u + k]) << (k * 8u);
            for(unsigned p = 0; p < 16u; ++p){
                const uint8_t a = pal[(bits >> (p * 3u)) & 7u];
                if(a < minA) minA = a;
                if(a > maxA) maxA = a;
            }
        }
        return true;
    }
    return false;
}
}
} }
