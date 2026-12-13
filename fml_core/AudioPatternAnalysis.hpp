#pragma once
#include "VisualPatterns.hpp"
#include <cstdint>

namespace fml::viz {
struct AudioFeature { double atMs=0; std::array<float,3> energy{}; };
// Streaming energy bands, with a separate filter per channel: anti-phase
// stereo is not mistaken for silence. Nothing here touches a transport.
struct AudioFeatureExtractor {
    std::array<double,8> low{},high{};
    AudioFeature block(const std::vector<short>& pcm,int rate,int channels,double atMs) {
        AudioFeature f; f.atMs=atMs;
        if(rate<8000 || rate>384000 || channels<1 || channels>8 || pcm.empty()) return f;
        const double a=1-std::exp(-6.28318530718*180/rate), b=1-std::exp(-6.28318530718*2200/rate);
        std::array<double,3> sum{};
        const size_t count=pcm.size()/channels*channels;
        for(size_t i=0;i<count;++i) {
            const int c=static_cast<int>(i%channels);const double x=pcm[i]/32768.0;
            low[c]+=a*(x-low[c]);high[c]+=b*(x-high[c]);
            const double bands[]={low[c],high[c]-low[c],x-high[c]};
            for(int band=0;band<3;++band) sum[band]+=bands[band]*bands[band];
        }
        if(count) for(int band=0;band<3;++band) f.energy[band]=static_cast<float>(std::sqrt(sum[band]/count));
        return f;
    }
};
struct AudioPatternOptions {
    float sensitivity=.55f, floorDb=-42, velocity=1;
    double minimumGapMs=130;
    std::array<bool,3> bands{{true,true,false}};
};
inline std::vector<PatternEvent> detectAudioOnsets(const std::vector<AudioFeature>& frames,const AudioPatternOptions& options) {
    std::vector<PatternEvent> result;
    if(frames.size()<3 || frames.size()>120002 || !std::isfinite(options.sensitivity) ||
       !std::isfinite(options.floorDb) || !std::isfinite(options.minimumGapMs) || !std::isfinite(options.velocity)) return result;
    for(size_t i=0;i<frames.size();++i) {
        if(!std::isfinite(frames[i].atMs) || (i && frames[i].atMs<=frames[i-1].atMs)) return {};
        for(float energy:frames[i].energy) if(!std::isfinite(energy) || energy<0) return {};
    }
    const float floor=std::pow(10.f,std::clamp(options.floorDb,-80.f,-6.f)/20);
    const float threshold=3.5f-2.5f*std::clamp(options.sensitivity,0.f,1.f);
    for(int band=0;band<3;++band) {
        if(!options.bands[band]) continue;
        std::vector<float> flux(frames.size());float maximum=floor;
        for(size_t i=0;i<frames.size();++i) {
            maximum=std::max(maximum,frames[i].energy[band]);
            flux[i]=std::max(0.f,frames[i].energy[band]-(i ? frames[i-1].energy[band] : 0));
        }
        double last=-1e12;
        for(size_t i=0;i<frames.size();++i) {
            const float current=flux[i];
            if(current<floor*.18f || frames[i].energy[band]<floor ||
               (i && current<=flux[i-1]) || (i+1<frames.size() && current<flux[i+1])) continue;
            double mean=0,variance=0;const size_t begin=i>30 ? i-30 : 0;
            for(size_t j=begin;j<i;++j) mean+=flux[j];
            mean/=std::max<size_t>(1,i-begin);
            for(size_t j=begin;j<i;++j) variance+=(flux[j]-mean)*(flux[j]-mean);
            variance/=std::max<size_t>(1,i-begin);
            if(current<mean+threshold*std::sqrt(variance)+floor*.18f ||
               frames[i].atMs-last<std::clamp(options.minimumGapMs,30.,2000.)) continue;
            PatternEvent e;e.atMs=frames[i].atMs;e.lane=band;e.durationMs=80;
            e.velocity=std::clamp(static_cast<float>(std::sqrt(frames[i].energy[band]/maximum))*options.velocity,.05f,1.f);
            result.push_back(e);last=e.atMs;
            if(result.size()>100000) return {};
        }
    }
    std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){return a.atMs==b.atMs ? a.lane<b.lane : a.atMs<b.atMs;});
    return result;
}
// Atomic publication: no partial track/pattern remains if capacity is exceeded.
inline bool appendAudioPattern(PatternProject& project,const std::vector<PatternEvent>& events,
        double startMs,double endMs,bool place,const std::string& source,int& patternId,int& clipId) {
    if(events.empty() || project.eventCount()+events.size()>100000 || !std::isfinite(startMs) || !std::isfinite(endMs) ||
       startMs<0 || endMs<=startMs || endMs>PatternProject::maxTimeMs) return false;
    auto candidate=project;const int id=candidate.addPattern("Audio / golpes detectados",endMs-startMs);
    auto* pattern=candidate.pattern(id);if(!pattern) return false;
    pattern->lanes={"Graves / Kick?","Medios / Ataque","Agudos / Hats?"};pattern->source=source;pattern->group="Audio analysis";
    for(auto event:events) {
        if(!std::isfinite(event.atMs) || !std::isfinite(event.velocity) || event.atMs<startMs || event.atMs>=endMs ||
           event.lane<0 || event.lane>2 || event.velocity<=0 || event.velocity>1) return false;
        event.id=candidate.nextId++;event.atMs-=startMs;event.durationMs=std::min(80.,pattern->lengthMs-event.atMs);pattern->events.push_back(event);
    }
    PatternProject::sortEvents(*pattern);
    int clip=-1;
    if(place) {
        const int track=candidate.addTrack();if(track<0) return false;
        candidate.track(track)->name="Audio / eventos detectados";clip=candidate.place(id,track,startMs);if(clip<0) return false;
        candidate.clip(clip)->loop=false;
    }
    project=std::move(candidate);patternId=id;clipId=clip;return true;
}
}
