#pragma once
#include <algorithm>
#include <cmath>
#include <functional>
#include <array>
namespace fml::viz {
struct ParameterAudio {
    int property=0;
    int sourceMode=0;
    std::array<int,2> sourceIds{{-1,-1}};
    std::array<float,2> sourceGains{{1,1}};
    bool enabled=true,inverted=false;
    float lowHz=45,highHz=250,amount=.1f,threshold=.05f,gain=2;
    float attackMs=20,releaseMs=180,minimum=0,maximum=1;
};
// Finite replay from document time, not the previous UI frame. The same time
// has the same value after a seek, a paused preview or an offline export.
inline float parameterEnvelope(const ParameterAudio& p,double at,const std::function<float(double)>& sample) {
    if(!sample || !std::isfinite(at) || at<0)return 0;
    const auto signal=[&](double t){if(t<0)return 0.f;const float v=sample(t);
        return std::clamp((std::isfinite(v)?v:0.f)-p.threshold,0.f,1.f)*std::max(0.f,p.gain);};
    const double horizon=std::clamp(6.*std::max(p.attackMs,p.releaseMs),100.,12000.);
    const double step=std::max(10.,std::ceil(horizon/1280.)*10.);
    const double first=std::floor((at-horizon)/step)*step;
    const auto factor=[](double delta,float tau){return float(tau<=0?1.:1.-std::exp(-delta/tau));};
    const float attackFactor=factor(step,p.attackMs),releaseFactor=factor(step,p.releaseMs);
    float value=0;double prev=first;
    for(double t=first+step;t<at;t+=step) {
        const float target=std::clamp(signal(t),0.f,1.f);
        const float tau=target>value?p.attackMs:p.releaseMs;
        const float coefficient=(t-prev)==step ? (target>value?attackFactor:releaseFactor) : factor(t-prev,tau);
        value+=(target-value)*coefficient;prev=t;
    }
    const float target=std::clamp(signal(at),0.f,1.f),tau=target>value?p.attackMs:p.releaseMs;
    value+=(target-value)*float(tau<=0?1.:1.-std::exp(-(at-prev)/tau));
    return std::clamp(value,0.f,1.f);
}
}
