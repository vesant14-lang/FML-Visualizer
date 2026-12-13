#include "../fml_standalone/StandaloneAudioHost.hpp"
#include <atomic>
#include <cstdio>
#include <fstream>

static std::atomic<int> runs{0};
namespace fml {
bool extractAudioWav(const std::string&,const std::filesystem::path&,
    const std::filesystem::path&,bool& has,std::string&,const std::atomic_bool* cancel) {
    ++runs;
    for(int i=0;i<25;++i) {
        if(cancel && cancel->load()){has=false;return false;}
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    has=true;return true;
}
}
int wmain(int argc,wchar_t** argv) {
    namespace fs=std::filesystem;
    if(argc!=2)return 2;const fs::path root=argv[1];
    if(fs::exists(root))return 2;fs::create_directories(root);
    int checks=0,failed=0;
    const auto check=[&](bool ok,const char* label){++checks;std::printf("%s: %s\n",ok?"PASS":"FAIL",label);if(!ok)++failed;};
    for(const char* name:{"a.mp4","b.mp4","c.mp4"}){std::ofstream out(root/name);out<<name;}
    fml::StandaloneAudioHost audio;fml::VisualizerHost host;
    audio.bind(host,root/"cache","test-extractor");
    using State=fml::VisualizerVideoAudio::State;
    check(host.videoAudio((root/"a.mp4").u8string()).state==State::Pending,"First extraction queued");
    check(host.videoAudio((root/"b.mp4").u8string()).state==State::Pending,"Second extraction queued");
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    const auto third=host.videoAudio((root/"c.mp4").u8string());
    check(third.state==State::Pending,"Third extraction admitted after unpolled completions");
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    check(host.videoAudio((root/"c.mp4").u8string()).state==State::Ready,"Third extraction completes without polling old sources");
    check(runs.load()==3,"All three extractors actually started");
    {std::ofstream out(root/"a.mp4",std::ios::app);out<<" changed source revision";}
    check(host.videoAudio((root/"a.mp4").u8string()).state==State::Pending,"Changed source schedules a new extraction");
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    check(host.videoAudio((root/"a.mp4").u8string()).state==State::Ready && runs.load()==4,"Changed source does not reuse stale result");
    {std::ofstream out(root/"d.mp4");out<<"d";}
    host.videoAudio((root/"d.mp4").u8string());
    const auto before=std::chrono::steady_clock::now();audio.shutdown();
    check(std::chrono::steady_clock::now()-before<std::chrono::milliseconds(500),"Shutdown cancels owned extraction promptly");
    const auto wav=root/std::filesystem::path(L"audio_資料.wav");
    {
        std::ofstream output(wav,std::ios::binary);const unsigned dataBytes=48000*2*2*3;
        const auto u16=[&](unsigned v){for(int i=0;i<2;++i)output.put(char(v>>(8*i)));};
        const auto u32=[&](unsigned v){for(int i=0;i<4;++i)output.put(char(v>>(8*i)));};
        output.write("RIFF",4);u32(36+dataBytes);output.write("WAVEfmt ",8);u32(16);
        u16(1);u16(2);u32(48000);u32(48000*4);u16(4);u16(16);output.write("data",4);u32(dataBytes);
        const std::string silence(dataBytes,'\0');output.write(silence.data(),silence.size());
    }
    std::string audioError;
    check(host.loadOwnAudio({wav.u8string()},audioError),"Unicode audio loads into the real device host");
    const auto names=host.audioTracks();const auto duration=host.durationMs();
    check(names.size()==1 && duration>2990,"Loaded audio bank has the expected track and duration");
    check(!host.loadOwnAudio({wav.u8string(),(root/"missing.wav").u8string()},audioError),"Partial replacement reports failure");
    check(host.audioTracks()==names && host.durationMs()==duration,"Failed audio replacement preserves the previous bank");
    audio.shutdown();
    std::printf("SUMMARY: %d checks, %d failures\n",checks,failed);return failed?1:0;
}
