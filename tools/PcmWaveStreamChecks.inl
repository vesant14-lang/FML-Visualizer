{
    using fml::audio::pcm16WaveLayout;using fml::audio::streamPcm16Wave;
    std::uint32_t bytes=0;
    check(pcm16WaveLayout(48000,2,48000*60*60,bytes) && bytes==691200000,
          "one-hour PCM layout is checked without allocating song-sized memory");
    check(!pcm16WaveLayout(48000,2,UINT64_MAX,bytes) && !pcm16WaveLayout(0,2,10,bytes) &&
          !pcm16WaveLayout(48000,32768,10,bytes),"RIFF overflow and invalid PCM layout are rejected");
    const auto wave=directory/fs::path(L"audio \u00e1 con espacios.wav");
    const auto old=directory/"reference.wav";
    std::vector<short> reference(1601*2);for(size_t i=0;i<reference.size();++i)reference[i]=short(i*19);
    size_t peak=0,calls=0;std::uint64_t next=0;bool ordered=true;
    auto mixer=[&](std::uint64_t at,size_t count,std::vector<short>& pcm){
        ordered=ordered && at==next;next=at+count;++calls;
        pcm.assign(reference.begin()+size_t(at)*2,reference.begin()+size_t(at+count)*2);
    };
    check(streamPcm16Wave(wave,48000,2,1601,800,mixer,error,&peak),"streamed WAV accepts Unicode paths and a partial last block");
    check(ordered && calls==3 && next==1601 && peak==1600,"PCM streaming preserves sample positions with one reusable block");
    check(fml::writeWavPcm16(old.u8string(),reference,48000,2,error) && read(old)==read(wave),
          "streamed PCM and header match the previous complete-buffer writer byte for byte");
    const auto preserved=read(wave);
    check(!streamPcm16Wave(wave,48000,2,UINT64_MAX,800,mixer,error) && read(wave)==preserved,
          "invalid audio dimensions are rejected before touching an existing destination");
    check(!streamPcm16Wave(directory/"missing"/"out.wav",48000,2,4,4,mixer,error),"audio output creation failure is reported");
    check(!streamPcm16Wave(directory/"short.wav",48000,2,4,4,[](auto,size_t n,auto& out){out.assign(n*2-1,5);},error),
          "short PCM cannot silently shorten or desynchronize export");
    check(!streamPcm16Wave(directory/"oversized.wav",48000,2,4,4,[](auto,size_t n,auto& out){out.assign(n*2+1,5);},error),
          "oversized PCM block is rejected instead of hiding a mixer contract error");
    calls=0;
    check(!streamPcm16Wave(directory/"stale.wav",48000,2,8,4,[&](auto,size_t n,auto& out){if(++calls==1)out.assign(n*2,7);},error),
          "an empty callback cannot reuse stale samples from the previous block");
    check(!streamPcm16Wave(directory/"exception.wav",48000,2,4,4,[](auto,size_t,auto&){throw 1;},error),
          "audio callback exceptions produce a failed export");
    check(streamPcm16Wave(directory/"silent.wav",48000,2,4,4,[](auto,size_t n,auto& out){out.assign(n*2,0);},error) &&
          fs::file_size(directory/"silent.wav")==60,"intentional silence has the full requested duration");
    check(streamPcm16Wave(directory/"bounded.wav",48000,2,48000*30,800,
          [](auto,size_t n,auto& out){out.assign(n*2,23);},error,&peak) && peak==1600 &&
          fs::file_size(directory/"bounded.wav")==5760044,"30-second export writes 5.76 MB using 3200-byte PCM blocks");
    check(streamPcm16Wave(directory/"block-cap.wav",48000,2,48000,1000000,
          [](auto,size_t n,auto& out){out.assign(n*2,1);},error,&peak) && peak<=32768,
          "large requested audio blocks are capped at 64 KiB");
}
