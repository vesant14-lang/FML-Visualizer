#pragma once
#include <algorithm>
#include <cmath>
namespace fml::viz {
inline float visualImpulse(double elapsed,float attack,float decay,int shape=0,
                           float hold=0,float rebound=.35f,float oscillations=1.5f) {
    if (!std::isfinite(elapsed) || elapsed<0) return 0;
    attack=std::max(1.f,attack); decay=std::max(1.f,decay);
    // Mode zero reproduces published projects, including the unbounded tail.
    if (shape==0) return elapsed<attack ? static_cast<float>(elapsed/attack)
        : std::exp(-3.2f*static_cast<float>((elapsed-attack)/decay));
    auto smooth=[](float t) { t=std::clamp(t,0.f,1.f); return t*t*(3-2*t); };
    if (elapsed<attack) return smooth(static_cast<float>(elapsed/attack));
    elapsed-=attack+std::max(0.f,hold);
    if (elapsed<=0) return 1;
    const float t=static_cast<float>(elapsed/decay);
    if (t>=1) return 0;
    const float tail=1-smooth(t);
    if (shape==1) return tail;
    // Finite spring: bounded undershoot, zero derivative at onset and finish,
    // no frame-rate dependent simulation or accumulated history.
    return tail*((1-std::clamp(rebound,0.f,1.f))+
        std::clamp(rebound,0.f,1.f)*std::cos(t*6.2831853f*std::max(.1f,oscillations)));
}
}
