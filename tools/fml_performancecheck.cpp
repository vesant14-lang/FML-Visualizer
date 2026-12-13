#include "VisualPerformanceChecks.hpp"
#include "../fml_render/TimelineVideo.hpp"
#include <chrono>
#include <cstdio>
#include <functional>
namespace {
volatile double consumed=0;
using Clock=std::chrono::steady_clock;
double measure(const std::function<void()>& work,int iterations) {
    const auto start=Clock::now();for(int i=0;i<iterations;++i)work();
    return std::chrono::duration<double,std::milli>(Clock::now()-start).count()/iterations;
}
void compare(const char* name,const std::function<void()>& before,const std::function<void()>& after,int iterations) {
    before();after();std::vector<double> a,b;
    for(int run=0;run<7;++run) {
        // Alternate order to reduce drift/temperature bias.
        if(run%2){b.push_back(measure(after,iterations));a.push_back(measure(before,iterations));}
        else{a.push_back(measure(before,iterations));b.push_back(measure(after,iterations));}
    }
    std::sort(a.begin(),a.end());std::sort(b.begin(),b.end());
    std::printf("%s: before_ms=%.6f after_ms=%.6f speedup=%.3fx\n",name,a[3],b[3],a[3]/std::max(b[3],1e-12));
}
}
int main() {
    using namespace fml::viz;
    int failed=0;runVisualPerformanceChecks([&](bool ok,const char* name){std::printf("%s: %s\n",ok?"PASS":"FAIL",name);failed+=!ok;});
    if(failed)return 1;
    std::vector<TimelineLayer> growing;
    for(int i=0;i<10000;++i)growing.push_back({i,-1,0,10000-i,false,false,true});
    compare("timeline_10000_growing_clips",[&]{consumed+=referenceTimelineLayout(growing,30,12).height;},[&]{consumed+=timelineLayout(growing,30,12).height;},3);
    std::vector<ScopedTimelineLayer> tree;for(int i=0;i<5000;++i)tree.push_back({{i,-1,i,0,false,false,true},false});
    std::vector<int> scopeIndices;
    compare("timeline_scope_5000_clips",[&]{consumed+=referenceTimelineScope(tree,-1,scopeIndices).size();},[&]{consumed+=timelineScope(tree,-1,scopeIndices).size();},10);
    std::vector<float> pcm(1024);for(size_t i=0;i<pcm.size();++i)pcm[i]=float(.4*std::sin(i*.072)+.2*std::cos(i*.24));
    compare("spectrum_72_bands",[&]{consumed+=referenceSpectrum(pcm,48000,72)[12];},[&]{consumed+=analyzeSpectrum(pcm,48000,72)[12];},100);
    ParameterAudio p;p.attackMs=45;p.releaseMs=1000;
    const auto signal=[](double at){return float(.5+.5*std::sin(at*.017));};
    compare("audio_envelope",[&]{consumed+=referenceEnvelope(p,65000.25,signal);},[&]{consumed+=parameterEnvelope(p,65000.25,signal);},500);
    fml::video_detail::Requests mailbox;mailbox.opened(true,{});mailbox.request(0);
    fml::TimelineVideoFrame original;original.width=1920;original.height=1080;original.fromMs=0;original.toMs=34;
    original.bgra.resize(1920*1080*4,255);mailbox.complete(mailbox.wanted,std::move(original),{});
    fml::TimelineVideoFrame snapshot;std::string error;uint64_t revision=0;
    compare("paused_1080p_mailbox",[&]{mailbox.latest(snapshot,error);consumed+=snapshot.bgra[0];},[&]{mailbox.latestIfChanged(snapshot,revision,error);consumed+=snapshot.bgra[0];},100);
    return 0;
}
