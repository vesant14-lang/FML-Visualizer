#pragma once
// Included after windows.h by FfmpegPipe.cpp; no UI, renderer or COM work here.
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <chrono>
#include <cstring>
#include "FfmpegFramePool.hpp"
namespace fml {
class FfmpegQueuedInput {
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<std::vector<unsigned char>> packets;
    FfmpegFramePool pool;
    std::thread writer,reader;
    HANDLE input=nullptr,errors=nullptr;
    bool stopping=false,closing=false,done=false,readerDone=false;
    std::string failure,messages;
    FfmpegQueueStats stats;
    static constexpr size_t maxPackets=3,maxBytes=128u*1024*1024;
    void writeLoop() {
        try {
            for(;;){
                std::vector<unsigned char> packet;
                {std::unique_lock<std::mutex> lock(mutex);changed.wait(lock,[&]{return stopping||closing||!packets.empty();});
                    if(stopping || (closing && packets.empty()))break;
                    packet=std::move(packets.front());packets.pop_front();}
                size_t at=0;bool ok=true;
                while(at<packet.size()){
                    {std::lock_guard<std::mutex> lock(mutex);if(stopping){ok=false;break;}}
                    DWORD written=0;
                    if(!WriteFile(input,packet.data()+at,DWORD(std::min<size_t>(packet.size()-at,1u<<20)),&written,nullptr) || !written){ok=false;break;}
                    at+=written;
                }
                const size_t completedBytes=packet.size();
                {std::lock_guard<std::mutex> lock(mutex);
                    stats.queuedBytes-=completedBytes;--stats.queuedPackets;
                    if(ok && !stopping)pool.recycle(std::move(packet),maxBytes-stats.queuedBytes);
                    // Drop any unretained allocation before waking producers.
                    std::vector<unsigned char>().swap(packet);
                    if(ok)++stats.completedPackets;
                    else if(!stopping)failure="ffmpeg dejo de aceptar fotogramas";
                }
                changed.notify_all();if(!ok)break;
            }
        }catch(...){std::lock_guard<std::mutex> lock(mutex);failure="fallo del hilo de escritura de ffmpeg";}
        // EOF belongs to the writer, after the final accepted packet, never earlier.
        if(input){CloseHandle(input);input=nullptr;}
        {std::lock_guard<std::mutex> lock(mutex);packets.clear();pool.clear();stats.queuedBytes=stats.queuedPackets=0;done=true;}
        changed.notify_all();
    }
    void readLoop() {
        // Independent stderr drain prevents full-pipe deadlocks during WriteFile
        // and during encoder finalization. Preserve only a bounded diagnostic tail.
        for(;;){
            {std::lock_guard<std::mutex> lock(mutex);if(stopping)break;}
            char buffer[4096];DWORD read=0;
            if(!ReadFile(errors,buffer,sizeof(buffer),&read,nullptr) || !read)break;
            std::lock_guard<std::mutex> lock(mutex);messages.append(buffer,read);
            if(messages.size()>16384)messages.erase(0,messages.size()-8192);
        }
        {std::lock_guard<std::mutex> lock(mutex);readerDone=true;}changed.notify_all();
    }
public:
    ~FfmpegQueuedInput(){halt();}
    void start(HANDLE in,HANDLE err) {
        input=in;errors=err;stopping=closing=done=readerDone=false;failure.clear();messages.clear();messages.reserve(32768);stats={};packets.clear();pool.clear();
        reader=std::thread([this]{readLoop();});writer=std::thread([this]{writeLoop();});
    }
    FfmpegQueueState available(size_t bytes,std::string& error) {
        error.clear();
        if(bytes>maxBytes){error="fotograma mayor que el limite de cola de ffmpeg (128 MiB)";return FfmpegQueueState::Failed;}
        std::lock_guard<std::mutex> lock(mutex);
        if(stopping||closing||done||!failure.empty()){error=failure.empty()?"la cola de ffmpeg esta cerrada":failure;return FfmpegQueueState::Failed;}
        return stats.queuedPackets<maxPackets && stats.queuedBytes<=maxBytes-bytes ? FfmpegQueueState::Ready:FfmpegQueueState::Busy;
    }
    bool submit(const void* data,size_t bytes,std::string& error,bool wait=true,bool* busy=nullptr) {
        error.clear();if(busy)*busy=false;
        if(bytes>maxBytes || (bytes && !data)){error="fotograma invalido o mayor que el limite de cola de ffmpeg (128 MiB)";return false;}
        std::unique_lock<std::mutex> lock(mutex);
        const auto available=[&]{return stopping||closing||done||!failure.empty() || (stats.queuedPackets<maxPackets && stats.queuedBytes<=maxBytes-bytes);};
        if(!wait && !available()){if(busy)*busy=true;return false;}
        if(wait && !changed.wait_for(lock,std::chrono::seconds(120),available)){error="tiempo agotado esperando espacio en la cola de ffmpeg";return false;}
        if(stopping||closing||done||!failure.empty()){error=failure.empty()?"la cola de ffmpeg esta cerrada":failure;return false;}
        if(!bytes)return true;
        try {auto packet=pool.acquire(bytes,maxBytes-stats.queuedBytes);
            std::memcpy(packet.data(),data,bytes);packets.push_back(std::move(packet));}
        catch(...){error="sin memoria para el fotograma de ffmpeg";return false;}
        stats.queuedBytes+=bytes;++stats.queuedPackets;++stats.acceptedPackets;
        stats.peakBytes=std::max(stats.peakBytes,stats.queuedBytes);stats.peakPackets=std::max(stats.peakPackets,stats.queuedPackets);
        lock.unlock();changed.notify_all();return true;
    }
    bool drain(std::string& error) {
        std::unique_lock<std::mutex> lock(mutex);closing=true;changed.notify_all();
        if(!changed.wait_for(lock,std::chrono::seconds(120),[&]{return done;})){error="tiempo agotado al vaciar la cola de ffmpeg";return false;}
        if(!failure.empty()){error=failure;return false;}
        return !stopping && stats.acceptedPackets==stats.completedPackets;
    }
    FfmpegQueueState drainState(std::string& error) {
        std::lock_guard<std::mutex> lock(mutex);error.clear();
        if(!closing){closing=true;changed.notify_all();}
        if(stopping || !failure.empty() || (done && stats.acceptedPackets!=stats.completedPackets)) {
            error=failure.empty()?"cola de ffmpeg cancelada o incompleta":failure;return FfmpegQueueState::Failed;
        }
        return done ? FfmpegQueueState::Ready:FfmpegQueueState::Busy;
    }
    bool messagesFinished(){std::lock_guard<std::mutex> lock(mutex);return readerDone;}
    void halt() {
        {std::lock_guard<std::mutex> lock(mutex);stopping=true;}
        changed.notify_all();
        if(writer.joinable()){CancelSynchronousIo(writer.native_handle());writer.join();}
        if(reader.joinable()){CancelSynchronousIo(reader.native_handle());reader.join();}
        if(input){CloseHandle(input);input=nullptr;}
        errors=nullptr;
    }
    void finishMessages(){std::unique_lock<std::mutex> lock(mutex);changed.wait_for(lock,std::chrono::seconds(2),[&]{return readerDone;});}
    std::string log(){std::lock_guard<std::mutex> lock(mutex);return messages;}
    FfmpegQueueStats snapshot(){std::lock_guard<std::mutex> lock(mutex);return stats;}
};
}
