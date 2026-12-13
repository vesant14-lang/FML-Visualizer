#pragma once
#include <algorithm>
#include <cmath>

namespace fml::viz {
// UI time only: never advances the document transport or requests media seeks.
struct HoverClock {
    int identity=-1, lastFrame=-2;
    double started=0;
    float sample(int item,int frame,double now) {
        if(item!=identity || frame>lastFrame+1 || frame<lastFrame || now<started) {
            identity=item;started=now;
        }
        lastFrame=frame;
        // Bounded precision and a fresh cycle even during a very long hover.
        return static_cast<float>(std::fmod(std::max(0.,now-started),60.)*1000.);
    }
};
inline float curveHoverPhase(double now) {
    return static_cast<float>(std::fmod(std::max(0.,now)*.45,1.));
}
}
