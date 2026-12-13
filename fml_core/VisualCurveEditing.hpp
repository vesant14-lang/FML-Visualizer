#pragma once
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace fml::viz {
template<class Key>
bool moveCurveSelection(std::vector<Key>& keys,const std::vector<int>& selected,
                        float deltaTime,float deltaValue,float minTime,float maxTime,
                        float minValue,float maxValue) {
    if(selected.empty() || !std::isfinite(deltaTime) || !std::isfinite(deltaValue) ||
       !std::isfinite(minTime) || !std::isfinite(maxTime) || !std::isfinite(minValue) || !std::isfinite(maxValue) ||
       minTime>maxTime || minValue>maxValue) return false;
    for(size_t i=0;i<keys.size();++i)
        if(!std::isfinite(keys[i].atMs) || !std::isfinite(keys[i].value) || (i && keys[i].atMs<keys[i-1].atMs)) return false;
    std::vector<bool> moving(keys.size(),false);
    for(int i:selected) {
        if(i<0 || i>=static_cast<int>(keys.size())) return false;
        moving[i]=true;
    }
    float timeLow=-std::numeric_limits<float>::max(),timeHigh=-timeLow;
    float valueLow=timeLow,valueHigh=timeHigh;
    for(size_t i=0;i<keys.size();++i) {
        if(!moving[i]) continue;
        timeLow=std::max(timeLow,minTime-keys[i].atMs);
        timeHigh=std::min(timeHigh,maxTime-keys[i].atMs);
        valueLow=std::max(valueLow,minValue-keys[i].value);
        valueHigh=std::min(valueHigh,maxValue-keys[i].value);
        if(i>0 && !moving[i-1]) timeLow=std::max(timeLow,keys[i-1].atMs+1.f-keys[i].atMs);
        if(i+1<keys.size() && !moving[i+1]) timeHigh=std::min(timeHigh,keys[i+1].atMs-1.f-keys[i].atMs);
    }
    if(timeLow>timeHigh || valueLow>valueHigh) return false;
    deltaTime=std::clamp(deltaTime,timeLow,timeHigh);
    deltaValue=std::clamp(deltaValue,valueLow,valueHigh);
    if(std::abs(deltaTime)<.0001f && std::abs(deltaValue)<.000001f) return false;
    for(size_t i=0;i<keys.size();++i) if(moving[i]) {
        keys[i].atMs+=deltaTime; keys[i].value+=deltaValue;
    }
    return true;
}
}
