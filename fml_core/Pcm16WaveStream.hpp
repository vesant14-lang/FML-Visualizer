#pragma once
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

namespace fml::audio {
// Known-length RIFF PCM. Validate before opening/truncating any output.
inline bool pcm16WaveLayout(int rate,int channels,std::uint64_t frames,
                            std::uint32_t& bytes) {
    if(rate<=0 || channels<=0 || channels>32767)return false;
    const auto align=std::uint64_t(channels)*2;
    const auto limit=std::uint64_t(std::numeric_limits<std::uint32_t>::max());
    if(std::uint64_t(rate)*align>limit || frames>(limit-36)/align)return false;
    bytes=static_cast<std::uint32_t>(frames*align);return true;
}

// mix(firstFrame, frameCount, output) must produce exactly frameCount*channels
// samples. A silent block is valid; a short block is not silently concatenated.
// AudioEngine's return value is content coverage, not its output buffer length.
template<class Mix>
bool streamPcm16Wave(const std::filesystem::path& path,int rate,int channels,
                    std::uint64_t frames,std::size_t requestedBlock,Mix&& mix,
                    std::string& error,std::size_t* peakSamples=nullptr) {
    error.clear();if(peakSamples)*peakSamples=0;
    std::uint32_t dataBytes=0;
    if(!pcm16WaveLayout(rate,channels,frames,dataBytes)) {
        error="Audio exceeds the PCM WAV format limits.";return false;
    }
    const auto block=std::clamp<std::size_t>(requestedBlock,1,32768/std::size_t(channels));
    std::ofstream out(path,std::ios::binary|std::ios::trunc);
    if(!out){error="Could not create the export audio file.";return false;}
    const auto put=[&](std::uint32_t value,int count){
        for(int i=0;i<count;++i)out.put(static_cast<char>((value>>(8*i))&255));
    };
    out.write("RIFF",4);put(36+dataBytes,4);out.write("WAVEfmt ",8);
    put(16,4);put(1,2);put(channels,2);put(rate,4);put(std::uint32_t(rate)*channels*2,4);
    put(channels*2,2);put(16,2);out.write("data",4);put(dataBytes,4);
    std::vector<short> pcm;
    try {
        pcm.reserve(block*std::size_t(channels));
        for(std::uint64_t at=0;at<frames;) {
            const auto count=static_cast<std::size_t>(std::min<std::uint64_t>(block,frames-at));
            pcm.clear(); // A callback that returns without filling cannot reuse old audio.
            mix(at,count,pcm);
            const auto wanted=count*std::size_t(channels);
            if(pcm.size()!=wanted){error="Audio mixer returned an incomplete or invalid block.";return false;}
            if(peakSamples)*peakSamples=std::max(*peakSamples,pcm.size());
            // Windows exports native little-endian signed PCM16.
            static_assert(sizeof(short)==2,"PCM16 needs 16-bit samples");
            out.write(reinterpret_cast<const char*>(pcm.data()),static_cast<std::streamsize>(wanted*2));
            if(!out){error="Could not write the export audio file.";return false;}
            at+=count;
        }
    } catch(...) {error="Could not prepare the export audio block.";return false;}
    out.flush();if(!out){error="Could not write the export audio file.";return false;}
    out.close();if(out.fail()){error="Could not finish the export audio file.";return false;}
    return true;
}
}
