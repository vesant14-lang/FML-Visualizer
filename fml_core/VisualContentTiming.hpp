#pragma once
#include <cmath>
namespace fml::viz {
// Content time survives changes to the visible window. Each fade domain owns
// its endpoints so editing a video fade cannot reset the audio envelope.
struct ContentClock {
    bool fixed=false;
    float start=0,end=0;
    int seed=0;
    float phaseBase=0;
    void freeze(float a,float b) {if(!fixed){fixed=true;start=a;end=b;phaseBase=a;}}
    void shift(float delta) {if(fixed){start+=delta;end+=delta;}}
    bool valid()const{return !fixed || (std::isfinite(start)&&std::isfinite(end)&&end>start);}
};
}
