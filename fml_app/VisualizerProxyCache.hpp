#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "../fml_render/TimelineVideo.hpp"
#include <filesystem>
#include <future>
#include <fstream>
#include <map>
#include <sstream>
#include <chrono>
#include <cmath>
#include "VisualizerProxyStore.hpp"
namespace fml {
// Optional, session-indexed cache. Original document paths/audio are never rewritten.
// Child process uses CreateProcess (no shell), -n and an owned unique temp directory.
class VisualizerProxyCache {
public:
    struct Record {std::filesystem::path file;std::string fingerprint;int width=0,height=0;double duration=0;std::string proxyStamp;};
    struct Result {bool ok=false;Record record;std::string error;};
    bool enabled=true;
    bool persistent=true;
    VisualizerProxyStore store;
    std::string status="Original video";
    std::string problem;
    mutable std::map<std::string,Record> records;
    ~VisualizerProxyCache(){
        cancel();if(validation.valid())validation.wait();
        // Only files in directories created by this instance, never input or shared caches.
        for(const auto& file:owned){std::error_code ec;std::filesystem::remove(file,ec);std::filesystem::remove(file.parent_path(),ec);}
    }
    static std::string fingerprint(const std::string& source) {
        std::error_code ec;const auto p=std::filesystem::u8path(source);
        const auto size=std::filesystem::file_size(p,ec);if(ec)return {};
        const auto time=std::filesystem::last_write_time(p,ec);if(ec)return {};
        return source+"|"+std::to_string(size)+"|"+std::to_string(time.time_since_epoch().count());
    }
    bool busy()const{return process || validation.valid();}
    const Record* find(const std::string& source)const {
        auto it=records.find(source);std::error_code ec;
        if(enabled && persistent && it==records.end() && !store.root.empty()) {
            Record cached;cached.fingerprint=fingerprint(source);
            const auto now=std::chrono::steady_clock::now();const auto miss=misses.find(source);
            if(miss!=misses.end() && miss->second.first==cached.fingerprint && now<miss->second.second)return nullptr;
            cached.file=store.find(cached.fingerprint,cached.width,cached.height,cached.duration);
            cached.proxyStamp=VisualizerProxyStore::stamp(cached.file);
            if(!cached.file.empty())it=records.emplace(source,std::move(cached)).first;
            else {
                if(misses.size()>=128)misses.erase(misses.begin());
                misses[source]={cached.fingerprint,now+std::chrono::seconds(2)};
            }
        }
        return enabled && it!=records.end() && it->second.fingerprint==fingerprint(source) &&
            std::filesystem::is_regular_file(it->second.file,ec) &&
            (it->second.proxyStamp.empty() || it->second.proxyStamp==VisualizerProxyStore::stamp(it->second.file)) ? &it->second:nullptr;
    }
    std::string sourceFor(const std::string& source,bool exact)const {
        const auto* record=exact?nullptr:find(source);return record?record->file.u8string():source;
    }
    static std::wstring quote(const std::wstring& value) {
        std::wstring out=L"\"";size_t slash=0;
        for(wchar_t c:value){if(c==L'\\'){++slash;continue;}out.append(c==L'"'?slash*2+1:slash,L'\\');out+=c;slash=0;}
        out.append(slash*2,L'\\');return out+L"\"";
    }
    bool start(const std::string& source,const std::string& ffmpeg) {
        if(busy())return false;
        problem.clear();
        misses.erase(source);
        const auto stamp=fingerprint(source);if(stamp.empty()){status="Proxy source is unavailable.";return false;}
        if(persistent && find(source)){status="Reusing validated persistent proxy.";return true;}
        std::error_code ec;auto temp=std::filesystem::temp_directory_path(ec);if(ec){status="Proxy cache is unavailable.";return false;}
        bool created=false;
        for(int i=0;i<100 && !created;++i){directory=temp/("FML-Proxy-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64())+"-"+std::to_string(i));created=std::filesystem::create_directory(directory,ec);}
        if(!created){status="Proxy cache is unavailable.";return false;}
        input=source;identity=stamp;output=directory/"preview.mp4";
        owned.push_back(output);
        const auto exe=std::filesystem::u8path(ffmpeg).wstring();
        std::wstring command=quote(exe)+L" -hide_banner -nostdin -n -i "+quote(std::filesystem::u8path(source).wstring())+
            L" -map 0:v:0 -an -sn -dn -filter_threads 2 -vf \"scale=w='max(2,trunc(min(960,iw)/2)*2)':h=-2\" -c:v libx264 -threads 2 -preset veryfast -crf 20 -pix_fmt yuv420p -g 15 -bf 0 -enc_time_base demux -video_track_timescale 10000000 -fps_mode passthrough -movflags +faststart "+quote(output.wstring());
        STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION child{};
        if(!CreateProcessW(nullptr,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW|BELOW_NORMAL_PRIORITY_CLASS,nullptr,nullptr,&startup,&child)) {
            status="Could not start proxy generation.";return false;
        }
        CloseHandle(child.hThread);process=child.hProcess;status="Generating proxy...";return true;
    }
    void cancel() {
        if(process){TerminateProcess(process,1);WaitForSingleObject(process,2000);CloseHandle(process);process=nullptr;
            std::error_code ec;std::filesystem::remove(output,ec);status="Proxy generation cancelled.";}
        // Validation owns local readers and is read-only; cancellation discards its result.
        discard=true;
    }
    void poll() {
        if(process && WaitForSingleObject(process,0)==WAIT_OBJECT_0) {
            DWORD code=1;GetExitCodeProcess(process,&code);CloseHandle(process);process=nullptr;
            if(code!=0){status="Proxy generation failed; the original remains active.";return;}
            status="Validating proxy timing...";discard=false;
            const auto source=input,stamp=identity;const auto path=output;
            validation=std::async(std::launch::async,[source,stamp,path]{
                Result result;TimelineVideoReader original,proxy;TimelineVideoFrame a,b;
                if(!original.open(std::filesystem::u8path(source),result.error)||!proxy.open(path,result.error)||
                   !original.frameAt(0,a,result.error)||!proxy.frameAt(0,b,result.error))return result;
                result.record={path,stamp,a.width,a.height,a.durationMs};
                if(a.durationMs<=0 || std::abs(a.durationMs-b.durationMs)>std::max(40.,a.toMs-a.fromMs)){result.error="Duration: "+std::to_string(a.durationMs)+" / "+std::to_string(b.durationMs);return result;}
                if(std::abs(double(a.width)/a.height-double(b.width)/b.height)>.015){result.error="Aspect ratio mismatch";return result;}
                // Compare sample presentation intervals, not only total duration.
                for(double t:{0.,a.durationMs*.25,a.durationMs*.5,a.durationMs*.75,std::max(0.,a.durationMs-100.)}) {
                    if(!original.frameAt(t,a,result.error)||!proxy.frameAt(t,b,result.error) ||
                       std::abs(a.fromMs-b.fromMs)>2. || std::abs(a.toMs-b.toMs)>2.){result.error+=" Timing at "+std::to_string(t)+": "+std::to_string(a.fromMs)+".."+std::to_string(a.toMs)+" / "+std::to_string(b.fromMs)+".."+std::to_string(b.toMs);return result;}
                }
                result.ok=fingerprint(source)==stamp;return result;
            });
        }
        if(validation.valid() && validation.wait_for(std::chrono::milliseconds(0))==std::future_status::ready) {
            Result result;
            try{result=validation.get();}catch(...){status="Proxy validation failed; the original remains active.";return;}
            if(discard){status="Proxy generation cancelled.";return;}
            if(result.ok){
                if(persistent){const auto saved=store.publish(result.record.file,result.record.fingerprint,result.record.width,result.record.height,result.record.duration);if(!saved.empty())result.record.file=saved;}
                result.record.proxyStamp=VisualizerProxyStore::stamp(result.record.file);
                records[input]=std::move(result.record);status="Proxy ready (960px maximum).";
            }
            else {status="Proxy validation failed; the original remains active.";problem=result.error;}
        }
    }
private:
    mutable std::map<std::string,std::pair<std::string,std::chrono::steady_clock::time_point>> misses;
    HANDLE process=nullptr;
    std::filesystem::path directory,output;
    std::vector<std::filesystem::path> owned;
    std::string input,identity;
    std::future<Result> validation;
    bool discard=false;
};
}
