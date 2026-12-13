#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <vector>

namespace fml::viz {
// Immutable analysis coefficients, not cached audio. Bounded per render thread;
// changing rate, band count or window length never reuses a different kernel.
struct SpectrumKernel {
    int rate;size_t bands,frames;
    std::vector<double> hann,coefficient;
    SpectrumKernel(int r,size_t b,size_t n):rate(r),bands(b),frames(n),hann(n),coefficient(b) {
        constexpr double pi=3.14159265358979323846;
        for(size_t i=0;i<n;++i)hann[i]=.5-.5*std::cos(2*pi*i/(n-1));
        for(size_t i=0;i<b;++i) {
            const double frequency=45.*std::pow(std::min(16000.,r*.45)/45.,double(i)/(b-1));
            coefficient[i]=2*std::cos(2*pi*frequency/r);
        }
    }
};
inline std::vector<float> analyzeSpectrum(const std::vector<float>& pcm,int rate,size_t bands) {
    bands=std::clamp<size_t>(bands,8,128);
    std::vector<float> result(bands,0);
    if(pcm.size()<2 || rate<8000 || rate>192000)return result;
    thread_local std::deque<SpectrumKernel> kernels;
    auto found=std::find_if(kernels.begin(),kernels.end(),[&](const auto& k){return k.rate==rate && k.bands==bands && k.frames==pcm.size();});
    if(found==kernels.end()) {
        if(kernels.size()>=8)kernels.pop_front();
        kernels.emplace_back(rate,bands,pcm.size());found=std::prev(kernels.end());
    }
    const auto& kernel=*found;
    std::vector<double> window(pcm.size());
    for(size_t n=0;n<pcm.size();++n)window[n]=pcm[n]*kernel.hann[n];
    // Independent recurrences permit SIMD across bands, without reordering the
    // samples or reducing precision inside any band. No FFT/resampling change.
    for(size_t first=0;first<bands;first+=4) {
        std::array<double,4> a{},b{},c{};
        const size_t used=std::min<size_t>(4,bands-first);
        for(size_t lane=0;lane<used;++lane)c[lane]=kernel.coefficient[first+lane];
        for(double x:window)for(size_t lane=0;lane<4;++lane) {
            const double v=x+c[lane]*a[lane]-b[lane];b[lane]=a[lane];a[lane]=v;
        }
        for(size_t lane=0;lane<used;++lane) {
            const double magnitude=std::sqrt(std::max(0.,a[lane]*a[lane]+b[lane]*b[lane]-c[lane]*a[lane]*b[lane]))/window.size();
            result[first+lane]=float(std::clamp(std::log1p(magnitude*40)/std::log(41.),0.,1.));
        }
    }
    return result;
}
}
