#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>

namespace fml::viz {
// Absolute document time, rational frame rate, half-open [fromUs,toUs) range.
// Profile 1 is top-down RGBA8 with straight alpha; it contains no audio.
struct BakeSpec {
    std::uint32_t width=0,height=0,fpsNum=60,fpsDen=1;
    std::uint64_t fromUs=0,toUs=0;
};
struct BakePlan {
    BakeSpec spec;
    std::uint64_t frames=0,frameBytes=0,headerBytes=0,totalBytes=0;
    double timeMs(std::uint64_t frame) const {
        return double(spec.fromUs)*.001+double(frame)*1000.*spec.fpsDen/spec.fpsNum;
    }
    std::optional<std::uint64_t> frameAt(std::uint64_t timeUs) const {
        if(timeUs<spec.fromUs || timeUs>=spec.toUs)return {};
        return (timeUs-spec.fromUs)*spec.fpsNum/(1000000ull*spec.fpsDen);
    }
};
inline std::optional<BakePlan> planBake(const BakeSpec& s,std::size_t fingerprintBytes,
                                      std::uint64_t budgetBytes=8ull*1024*1024*1024) {
    // Caps also make every multiplication below provably fit in uint64_t.
    if(!s.width || !s.height || s.width>8192 || s.height>8192 || !s.fpsNum ||
       s.fpsNum>240000 || !s.fpsDen || s.fpsDen>10000 ||
       s.fpsNum<s.fpsDen || s.fpsNum>240ull*s.fpsDen ||
       s.toUs<=s.fromUs || s.toUs>86400000000ull ||
       !fingerprintBytes || fingerprintBytes>65536)return {};
    BakePlan p;p.spec=s;p.frameBytes=4ull*s.width*s.height;
    if(p.frameBytes>64ull*1024*1024)return {};
    const auto denominator=1000000ull*s.fpsDen;
    p.frames=((s.toUs-s.fromUs)*s.fpsNum+denominator-1)/denominator;
    p.headerBytes=56+fingerprintBytes;
    p.totalBytes=p.headerBytes+p.frames*(p.frameBytes+4); // Per-frame CRC32.
    if(p.totalBytes>budgetBytes)return {};
    return p;
}
} // namespace fml::viz
