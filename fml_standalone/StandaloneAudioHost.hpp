#pragma once
#include "../fml_app/Visualizer.hpp"
#include "../fml_audio/AudioEngine.hpp"
#include <chrono>
#include <future>
#include <unordered_map>
#include <thread>
namespace fml {
class StandaloneAudioHost {
    std::unique_ptr<AudioEngine> audio=std::make_unique<AudioEngine>();
    using Clock=std::chrono::steady_clock;
    Clock::time_point anchor=Clock::now();
    double silentMs=0;bool silentPlaying=false;
    struct Cached { std::future<VisualizerVideoAudio> work;VisualizerVideoAudio result;
        std::shared_ptr<std::atomic_bool> cancel=std::make_shared<std::atomic_bool>(false); };
    std::unordered_map<std::string,Cached> videoAudio;
    std::vector<VisualizerHost::AudioClip> clips;
    uint64_t audioRevision=1;
public:
    std::string error,ffmpeg;
    bool init(){return audio->init(&error);}
    bool checkSilentTransport() {
        if(!audio->ready() || audio->trackCount()==0)return false;
        audio->setMasterGain(0);audio->seekMs(1000);audio->play();
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        const bool moved=audio->playing() && audio->positionMs()>1020;
        audio->pause();audio->seekMs(30250);audio->setMasterGain(1);++audioRevision;return moved;
    }
    void cancelVideoAudio() {
        for(auto& item:videoAudio)item.second.cancel->store(true);
        videoAudio.clear();
    }
    void shutdown(){cancelVideoAudio();audio->pause();audio->shutdown();}
    void bind(VisualizerHost& h,const std::filesystem::path& cache,const std::string& executable) {
        ffmpeg=executable;
        h.positionMs=[this]{return audio->trackCount()?audio->positionMs():silentMs+(silentPlaying?std::chrono::duration<double,std::milli>(Clock::now()-anchor).count():0);};
        h.durationMs=[this]{return audio->durationMs();};
        h.playing=[this]{return audio->trackCount()?audio->playing():silentPlaying;};
        h.seek=[this](double ms){if(audio->trackCount())audio->seekMs(ms);else{silentMs=ms;anchor=Clock::now();}};
        h.togglePlay=[this,&h]{
            if(audio->trackCount()){if(audio->playing())audio->pause();else audio->play();}
            else {silentMs=h.positionMs();anchor=Clock::now();silentPlaying=!silentPlaying;}
        };
        h.loadOwnAudio=[this](const std::vector<std::string>& paths,std::string& why){
            if(paths.empty()){why="Choose at least one audio file.";return false;}
            auto candidate=std::make_unique<AudioEngine>();
            if(candidate->loadTracks(paths,&why)!=int(paths.size()))return false;
            if(!candidate->init(&why))return false;
            audio->pause();audio.swap(candidate);
            silentPlaying=false;silentMs=0;clips.clear();++audioRevision;return true;
        };
        h.clearOwnAudio=[this]{cancelVideoAudio();audio->clearTracks();clips.clear();silentPlaying=false;silentMs=0;++audioRevision;};
        h.audioAnalysisRevision=[this]{return audioRevision;};
        h.ownAudioReady=[this]{return audio->trackCount()>0;};
        h.audioTracks=[this]{std::vector<std::string> names;for(size_t i=0;i<audio->trackCount();++i)names.push_back(audio->trackName(i));return names;};
        h.waveformPeaks=[this](size_t n){return audio->waveformPeaks(n);};
        h.trackWaveformPeaks=[this](size_t n,int track){return audio->waveformPeaks(n,track);};
        h.trackDurationMs=[this](int track){return audio->trackDurationMs(track);};
        h.setTrackGain=[this](int track,float v){audio->setTrackGain(track,v);};
        h.setTrackPan=[this](int track,float v){audio->setTrackPan(track,v);};
        h.audioSampleRate=[this]{return audio->sampleRate();};h.audioChannels=[this]{return audio->channels();};
        h.renderAudioMix=[this](double ms,size_t n,const std::vector<float>& gains,const std::vector<float>& pans,std::vector<short>& pcm){return audio->renderMix(ms,n,gains,pcm,&pans);};
        h.setAudioClips=[this](const std::vector<VisualizerHost::AudioClip>& values) {
            if(clips.size()==values.size() && std::equal(clips.begin(),clips.end(),values.begin(),[](const auto& a,const auto& b){return a.track==b.track && a.startMs==b.startMs && a.endMs==b.endMs && a.sourceStartMs==b.sourceStartMs;}))return;
            ++audioRevision;
            clips=values;std::vector<std::vector<AudioEngine::TrackClip>> perTrack(audio->trackCount());
            for(const auto& c:clips)if(c.track>=0 && size_t(c.track)<perTrack.size())perTrack[c.track].push_back({c.startMs,c.endMs,c.sourceStartMs,1});
            audio->setTrackClips(perTrack);
        };
        h.spectrumBands=[this](double ms,size_t n) {
            if(clips.empty())return audio->spectrumBands(ms,n);
            std::vector<float> result(n);
            for(const auto& c:clips)if(ms>=c.startMs && ms<c.endMs) {
                auto v=audio->spectrumBands(ms-c.startMs+c.sourceStartMs,n,c.track);
                for(size_t i=0;i<std::min(n,v.size());++i)result[i]=std::max(result[i],v[i]);
            }
            return result;
        };
        h.waveformWindow=[this](double ms,double span,size_t n){return audio->waveformWindow(ms,span,n);};
        h.videoAudio=[this,cache](const std::string& source) {
            for(auto& item:videoAudio) {
                auto& job=item.second;
                if(job.work.valid() && job.work.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
                    try{job.result=job.work.get();}catch(const std::exception& e){job.result={VisualizerVideoAudio::State::Failed,"",e.what()};}
                }
            }
            std::error_code ec;const auto input=std::filesystem::u8path(source);
            const auto size=std::filesystem::file_size(input,ec);
            if(ec)return VisualizerVideoAudio{VisualizerVideoAudio::State::Unavailable,"",ec.message()};
            const auto modified=std::filesystem::last_write_time(input,ec);
            if(ec)return VisualizerVideoAudio{VisualizerVideoAudio::State::Unavailable,"",ec.message()};
            const auto key=source+"|"+std::to_string(size)+"|"+std::to_string(modified.time_since_epoch().count());
            auto found=videoAudio.find(key);
            if(found==videoAudio.end()) {
                if(ffmpeg.empty())return VisualizerVideoAudio{VisualizerVideoAudio::State::Unavailable,"","FFmpeg no disponible / unavailable"};
                size_t pending=0;for(auto& entry:videoAudio)if(entry.second.work.valid())++pending;
                if(pending>=2)return VisualizerVideoAudio{VisualizerVideoAudio::State::Pending,"",""};
                if(videoAudio.size()>=128)for(auto it=videoAudio.begin();it!=videoAudio.end();) {
                    if(!it->second.work.valid())it=videoAudio.erase(it);else ++it;
                }
                Cached entry;entry.result.state=VisualizerVideoAudio::State::Pending;
                const auto path=cache/(sha256Hex(key)+"-"+std::to_string(GetCurrentProcessId())+".wav");
                const auto exe=ffmpeg;const auto cancel=entry.cancel;
                entry.work=std::async(std::launch::async,[source,path,exe,cancel] {
                    bool has=false;std::string why;
                    const bool ok=extractAudioWav(exe,std::filesystem::u8path(source),path,has,why,cancel.get());
                    return VisualizerVideoAudio{!ok?VisualizerVideoAudio::State::Failed:has?VisualizerVideoAudio::State::Ready:VisualizerVideoAudio::State::Silent,has?path.u8string():"",why};
                });
                found=videoAudio.emplace(key,std::move(entry)).first;
            }
            auto& entry=found->second;
            if(entry.work.valid() && entry.work.wait_for(std::chrono::seconds(0))==std::future_status::ready)entry.result=entry.work.get();
            return entry.result;
        };
    }
};
}
