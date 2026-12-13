#pragma once
#include "../fml_core/VisualSpectrumAnalysis.hpp"
#include "../fml_core/VisualParameterAudio.hpp"
#include "../fml_core/AudioSpectrumWindow.hpp"
#include "../fml_core/VisualTimelineLayout.hpp"
#include <cstdint>
#include "../fml_core/VisualAdaptivePreview.hpp"
#include <limits>
#include "VisualTimelinePerformanceChecks.hpp"
namespace fml::viz {
// Frozen RC9.1 numerical paths: compare complete float vectors, not tolerances.
inline std::vector<float> referenceSpectrum(const std::vector<float>& pcm,int rate,size_t count) {
    std::vector<float> result(count,0);if(pcm.size()<2)return result;
    constexpr double pi=3.14159265358979323846;
    std::vector<double> window(pcm.size());
    for(size_t n=0;n<pcm.size();++n)window[n]=pcm[n]*(.5-.5*std::cos(2*pi*n/(pcm.size()-1)));
    for(size_t band=0;band<count;++band) {
        const double frequency=45.*std::pow(std::min(16000.,rate*.45)/45.,double(band)/(count-1));
        const double coefficient=2*std::cos(2*pi*frequency/rate);double a=0,b=0;
        for(double x:window){const double v=x+coefficient*a-b;b=a;a=v;}
        const double magnitude=std::sqrt(std::max(0.,a*a+b*b-coefficient*a*b))/window.size();
        result[band]=float(std::clamp(std::log1p(magnitude*40)/std::log(41.),0.,1.));
    }
    return result;
}
template<class Sample> float referenceEnvelope(const ParameterAudio& p,double at,Sample sample) {
    const auto signal=[&](double t){if(t<0)return 0.f;const float v=sample(t);return std::clamp((std::isfinite(v)?v:0.f)-p.threshold,0.f,1.f)*std::max(0.f,p.gain);};
    const double horizon=std::clamp(6.*std::max(p.attackMs,p.releaseMs),100.,12000.);
    const double step=std::max(10.,std::ceil(horizon/1280.)*10.);
    const double first=std::floor((at-horizon)/step)*step;
    float value=0;double prev=first;
    for(double t=first+step;t<at;t+=step){const float target=std::clamp(signal(t),0.f,1.f),tau=target>value?p.attackMs:p.releaseMs;
        value+=(target-value)*float(tau<=0?1.:1.-std::exp(-(t-prev)/tau));prev=t;}
    const float target=std::clamp(signal(at),0.f,1.f),tau=target>value?p.attackMs:p.releaseMs;
    value+=(target-value)*float(tau<=0?1.:1.-std::exp(-(at-prev)/tau));return std::clamp(value,0.f,1.f);
}
template<class Check> void runVisualPerformanceChecks(Check check) {
    runTimelinePerformanceChecks(check);
    AdaptivePreview preview;
    check(preview.longestSide()==640 && preview.targetFps==30,"adaptive preview starts at 640px / 30 FPS target");
    for(int i=0;i<8;++i)preview.observe(100,100);
    check(preview.longestSide()==640,"adaptive warmup ignores cold shader and texture work");
    for(int i=0;i<12;++i)preview.observe(5,60);
    check(preview.longestSide()==480,"GPU pressure lowers adaptive size without synchronous waits");
    for(int i=0;i<80;++i)preview.observe(100,0);
    check(preview.longestSide()==320,"adaptive floor is bounded even when CPU bound");
    preview.reset();for(int i=0;i<127;++i)preview.observe(1,1);
    check(preview.longestSide()==640,"adaptive recovery requires sustained headroom");
    preview.observe(1,1);check(preview.longestSide()==800,"adaptive recovery raises one discrete level");
    for(int i=0;i<1000;++i)preview.observe(1,1);
    check(preview.longestSide()==1280,"adaptive ceiling is bounded");
    preview.reset();for(int i=0;i<200;++i){preview.observe(std::numeric_limits<double>::quiet_NaN(),0);preview.observe(1000,0);}
    check(preview.longestSide()==640,"adaptive controller ignores invalid and suspended frame samples");
    for(int i=0;i<100;++i)preview.observe(24,24);
    check(preview.longestSide()==640,"30 FPS target retains a sustainable resolution");
    preview.targetFps=60;preview.reset();for(int i=0;i<20;++i)preview.observe(24,24);
    check(preview.longestSide()==480,"60 FPS target uses a tighter frame budget");
    bool hannExact=true;constexpr double pi=3.14159265358979323846;
    for(size_t i=0;i<1024;++i)hannExact=hannExact && audioSpectrumWindow()[i]==.5-.5*std::cos(2.*pi*double(i)/1023.);
    check(hannExact,"shared audio Hann window matches all 1024 original coefficients exactly");
    bool exact=true;uint32_t seed=17;size_t comparisons=0;
    for(int rate:{8000,22050,44100,48000,96000,192000})for(size_t count:{8u,9u,32u,71u,72u,128u})for(size_t n:{2u,127u,1024u}) {
        std::vector<float> pcm(n);
        for(auto& value:pcm){seed=seed*1664525u+1013904223u;value=float(int(seed>>16)-32768)/32768.f;}
        const auto reference=referenceSpectrum(pcm,rate,count);
        exact=exact && analyzeSpectrum(pcm,rate,count)==reference && analyzeSpectrum(pcm,rate,count)==reference;++comparisons;
    }
    check(exact && comparisons==108,"batched spectrum and bounded kernel reuse exactly match RC9.1 (108 configurations)");
    check(analyzeSpectrum(std::vector<float>(1024),48000,72)==std::vector<float>(72,0),"silent spectrum is exactly zero");
    check(analyzeSpectrum({},48000,32)==std::vector<float>(32,0),"empty spectrum input is safe");
    bool envelopes=true;
    const auto sample=[](double at){return float(.5+.5*std::sin(at*.017));};
    for(float attack:{0.f,20.f,400.f})for(float release:{0.f,180.f,2000.f})for(double at:{0.,1.,15.25,1234.56,65000.,170012.5,86400000.}) {
        ParameterAudio p;p.attackMs=attack;p.releaseMs=release;
        envelopes=envelopes && parameterEnvelope(p,at,sample)==referenceEnvelope(p,at,sample);
    }
    check(envelopes,"precomputed envelope coefficients exactly match RC9.1 (63 configurations)");
    std::vector<TimelineLayer> clips;
    for(int i=0;i<4096;++i)clips.push_back({i,-1,0,2,false,false,true});
    auto layout=timelineLayout(clips,30,12);
    bool shared=layout.rows.size()==4096 && layout.height==54;
    for(const auto& row:layout.rows)shared=shared && row.height==54 && row.offset==0;
    check(shared,"4096 split clips retain one shared row without redundant height walks");
    clips.front().effects=5;layout=timelineLayout(clips,30,12);
    bool grown=layout.height==90;for(const auto& row:layout.rows)grown=grown && row.height==90;
    check(grown,"late taller split clip still expands every shared row correctly");
}
}
