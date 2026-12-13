#pragma once
#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>
namespace fml::viz {
// Finite, timeline-addressed envelope. No state from a previous UI frame:
// seeking, pausing and exporting the same time produce the same bands.
inline std::vector<float> spectrumResponse(double atMs,size_t count,float smoothing,float floor,float low,float high,
        const std::function<std::vector<float>(double,size_t)>& sample) {
    if(!sample) return {};
    count=std::clamp<size_t>(count,8,128);
    std::vector<float> result(count,0);
    smoothing=std::clamp(smoothing,0.f,.99f);
    const int taps=smoothing>.01f ? 8 : 1;
    low=std::clamp(low,0.f,.99f);high=std::clamp(high,low+.01f,1.f);
    for(int tap=0;tap<taps;++tap) {
        const double time=atMs-tap*30.;if(time<0) continue;
        const auto values=sample(time,count);if(values.empty()) continue;
        const float decay=tap==0 ? 1.f : std::pow(smoothing,tap*1.8f);
        for(size_t band=0;band<count;++band) {
            const float pos=(low+(high-low)*float(band)/float(count-1))*float(values.size()-1);
            const size_t i=std::min(values.size()-1,size_t(pos)),j=std::min(values.size()-1,i+1);
            float value=values[i]+(values[j]-values[i])*(pos-float(i));
            if(!std::isfinite(value)) value=0;
            value=std::clamp((value-floor)/std::max(.001f,1-floor),0.f,1.f);
            result[band]=std::max(result[band],value*decay);
        }
    }
    return result;
}
}
