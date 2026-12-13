#pragma once
#include "Pcm16WaveStream.hpp"
#include <chrono>

namespace fml::audio {
enum class WaveWriteState { Pending, Complete, Failed };
// Owner-thread, resumable writer. Never calls a host mixer from a worker thread.
// A step yields BETWEEN bounded blocks; a slow callback/disk operation is not preempted.
class Pcm16WaveWriter {
    std::ofstream output;
    std::filesystem::path path;
    std::vector<short> pcm;
    std::uint64_t next=0,total=0;
    size_t block=1,peak=0;
    int channelCount=0;
    bool ownsPartial=false;
    WaveWriteState state=WaveWriteState::Failed;
    std::string problem;
    WaveWriteState fail(const char* message) {
        problem=message;cancel();state=WaveWriteState::Failed;return state;
    }
public:
    ~Pcm16WaveWriter(){cancel();}
    void cancel() {
        if(output.is_open())output.close();
        if(ownsPartial){std::error_code ec;std::filesystem::remove(path,ec);}
        ownsPartial=false;
        if(state==WaveWriteState::Pending)state=WaveWriteState::Failed;
    }
    bool open(const std::filesystem::path& target,int rate,int channels,
              std::uint64_t frames,size_t requestedBlock,std::string& error) {
        cancel();problem.clear();error.clear();next=peak=0;total=frames;state=WaveWriteState::Failed;
        std::uint32_t dataBytes=0;
        if(!pcm16WaveLayout(rate,channels,frames,dataBytes)) {
            error="Audio exceeds the PCM WAV format limits.";return false;
        }
        block=std::clamp<size_t>(requestedBlock,1,32768/size_t(channels));channelCount=channels;
        try{pcm.clear();pcm.reserve(block*size_t(channels));}
        catch(...){error="Could not prepare the export audio block.";return false;}
        path=target;output.clear();output.open(path,std::ios::binary|std::ios::trunc);
        if(!output){error="Could not create the export audio file.";return false;}
        ownsPartial=true;
        const auto put=[&](std::uint32_t value,int count){for(int i=0;i<count;++i)output.put(char((value>>(8*i))&255));};
        output.write("RIFF",4);put(36+dataBytes,4);output.write("WAVEfmt ",8);
        put(16,4);put(1,2);put(channels,2);put(rate,4);put(std::uint32_t(rate)*channels*2,4);
        put(channels*2,2);put(16,2);output.write("data",4);put(dataBytes,4);
        if(!output){fail("Could not write the export audio file.");error=problem;return false;}
        state=WaveWriteState::Pending;return true;
    }
    template<class Mix>
    WaveWriteState step(Mix&& mix,std::string& error,size_t maxBlocks=32,
                        std::chrono::milliseconds budget=std::chrono::milliseconds(4)) {
        error=problem;if(state!=WaveWriteState::Pending)return state;
        const auto start=std::chrono::steady_clock::now();
        try {
            for(size_t i=0;i<std::clamp<size_t>(maxBlocks,1,64) && next<total;++i) {
                const auto count=size_t(std::min<std::uint64_t>(block,total-next));pcm.clear();
                mix(next,count,pcm);
                if(pcm.size()!=count*size_t(channelCount)) {
                    fail("Audio mixer returned an incomplete or invalid block.");break;
                }
                peak=std::max(peak,pcm.size());
                static_assert(sizeof(short)==2,"PCM16 needs 16-bit samples");
                output.write(reinterpret_cast<const char*>(pcm.data()),std::streamsize(pcm.size()*2));
                if(!output){fail("Could not write the export audio file.");break;}
                next+=count;
                if(std::chrono::steady_clock::now()-start>=budget)break;
            }
        }catch(...){fail("Could not prepare the export audio block.");}
        if(state==WaveWriteState::Pending && next==total) {
            output.flush();
            if(!output)fail("Could not write the export audio file.");
            else {
                output.close();
                if(output.fail())fail("Could not finish the export audio file.");
                else{state=WaveWriteState::Complete;ownsPartial=false;}
            }
        }
        error=problem;return state;
    }
    std::uint64_t writtenFrames()const{return next;}
    std::uint64_t totalFrames()const{return total;}
    size_t peakSamples()const{return peak;}
};
}
