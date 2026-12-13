#pragma once
#include <chrono>
#include <algorithm>
#include <fstream>
#include <vector>
namespace fml {
// Offline diagnostic: timings include GPU completion/readback, not UI FPS.
template<class Render> bool measureVisualizerPerformance(VisualizerHost& host,Render render,const std::filesystem::path& dir) {
    using Clock=std::chrono::steady_clock;
    const auto original=host.renderAudioMix;
    struct Restore {VisualizerHost& host;decltype(original) callback;~Restore(){host.renderAudioMix=callback;}} restore{host,original};
    size_t calls=0;double audioMs=0;
    host.renderAudioMix=[&](double at,size_t count,const std::vector<float>& gain,const std::vector<float>& pan,std::vector<short>& pcm){
        const auto start=Clock::now();auto result=original(at,count,gain,pan,pcm);
        audioMs+=std::chrono::duration<double,std::milli>(Clock::now()-start).count();++calls;return result;
    };
    nlohmann::json report=nlohmann::json::array();std::vector<unsigned char> pixels;
    for(int width:{480,960,1920}) for(int at:{15000,65000,110000,170000}) {
        std::vector<double> samples;size_t totalCalls=0;double totalAudio=0;
        double coldMs=0;
        for(int frame=-2;frame<24;++frame) {
            calls=0;audioMs=0;const auto start=Clock::now();
            if(!render(float(at+std::max(0,frame)*1000./60.),width,width*9/16,pixels))return false;
            const double elapsed=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
            if(frame==-2)coldMs=elapsed;
            if(frame>=0){samples.push_back(elapsed);totalCalls+=calls;totalAudio+=audioMs;}
        }
        std::sort(samples.begin(),samples.end());
        report.push_back({{"width",width},{"atMs",at},{"coldFrameMs",coldMs},{"medianFrameMs",(samples[11]+samples[12])*.5},
            {"p95FrameMs",samples[22]},{"maxFrameMs",samples.back()},
            {"audioMixCallsPerFrame",double(totalCalls)/24},{"audioMixMsPerFrame",totalAudio/24},{"samples",samples}});
    }
    std::ofstream(dir/"performance.json")<<report.dump(2);return true;
}
}
