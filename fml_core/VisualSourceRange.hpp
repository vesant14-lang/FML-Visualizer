#pragma once
#include <algorithm>
#include <cmath>
namespace fml::viz {
struct SourceRange {
    double inMs=0,outMs=0,durationMs=0;
    bool valid()const{return std::isfinite(inMs)&&std::isfinite(outMs)&&std::isfinite(durationMs)&&inMs>=0&&outMs>inMs&&durationMs>0&&outMs<=durationMs+.001;}
    double length()const{return outMs-inMs;}
    bool markIn(double at){
        if(!std::isfinite(at)||!std::isfinite(durationMs)||at<0||at>=durationMs)return false;
        SourceRange next{at,outMs>at?outMs:durationMs,durationMs};if(!next.valid())return false;*this=next;return true;
    }
    bool markOut(double at){
        if(!std::isfinite(at)||!std::isfinite(durationMs)||at<=0||at>durationMs)return false;
        SourceRange next{inMs<at?inMs:0,at,durationMs};if(!next.valid())return false;*this=next;return true;
    }
};
}
