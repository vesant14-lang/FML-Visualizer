#pragma once
#include <algorithm>
#include <cmath>
namespace fml::viz {
inline int idleFrame(double elapsedMs,int frames,double fps,double cycleMs,bool fitCycle) {
    frames=std::max(1,frames);fps=std::clamp(fps,.1,480.);
    if(!std::isfinite(elapsedMs) || !std::isfinite(cycleMs) || cycleMs<=0) return 0;
    const double phase=std::fmod(std::max(0.,elapsedMs),cycleMs);
    const double frame=fitCycle ? phase/cycleMs*frames : phase*fps*.001;
    return std::clamp(int(frame),0,frames-1);
}
}
