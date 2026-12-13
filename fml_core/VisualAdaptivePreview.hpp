#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>
#include <cstdint>
namespace fml::viz {
struct PreviewTelemetry {
    std::string renderer, vendor, version;
    double gpuMs=0;
    uint64_t sample=0;
    int width=0,height=0;
    bool timerSupported=false;
    size_t textureBytes=0,textureBudget=0;
};
// Session-only controller. No document, audio, export or transport changes.
// Discrete sizes and hysteresis avoid reallocating render targets every frame.
class AdaptivePreview {
public:
    int targetFps=30;
    int longestSide() const {return sizes[level];}
    double averageMs() const {return average;}
    void reset() {level=2;clearSamples();}
    void resized() {clearSamples();}
    void observe(double cpuMs,double gpuMs) {
        const double cost=std::max(cpuMs,gpuMs);
        if(!std::isfinite(cost)||cost<=0||cost>500)return;
        if(warmup){--warmup;return;}
        average=average?average*.9+cost*.1:cost;
        const double budget=1000./std::clamp(targetFps,30,60);
        slow=average>budget*.95?slow+1:0;
        fast=average<budget*.55?fast+1:0;
        if(slow>=12 && level>0){--level;clearSamples();}
        else if(fast>=120 && level+1<int(sizes.size())){++level;clearSamples();}
    }
private:
    static constexpr std::array<int,6> sizes{{320,480,640,800,960,1280}};
    int level=2,warmup=8,slow=0,fast=0;
    double average=0;
    void clearSamples(){warmup=8;slow=fast=0;average=0;}
};
}
