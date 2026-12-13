{
    using S=fml::audio::WaveWriteState;using W=fml::audio::Pcm16WaveWriter;
    W writer;const auto target=directory/fs::path(L"pasos \u00e1.wav");
    size_t calls=0;std::uint64_t next=0;bool ordered=true;
    const auto mixer=[&](std::uint64_t at,size_t n,auto& pcm) {
        ordered=ordered && at==next;next=at+n;++calls;pcm.resize(n*2);
        for(size_t i=0;i<pcm.size();++i)pcm[i]=short((size_t(at)*2+i)*19);
    };
    check(writer.open(target,48000,2,1601,800,error) && !calls && !writer.writtenFrames(),
        "resumable writer opens a header without calling the mixer");
    check(writer.step(mixer,error,1)==S::Pending && writer.writtenFrames()==800 && calls==1,
        "bounded audio step yields with an exact retained sample cursor");
    check(writer.step(mixer,error,1)==S::Pending && writer.step(mixer,error,1)==S::Complete &&
        calls==3 && next==1601 && ordered && writer.peakSamples()==1600,
        "resumed audio covers all frames once including a partial last block");
    check(read(target)==read(directory/"reference.wav"),"resumed WAV is byte-identical to the complete-buffer reference");
    check(writer.step(mixer,error)==S::Complete && calls==3 && error.empty(),
        "completed audio writer is idempotent and does not mix extra samples");
    writer.cancel();check(fs::exists(target),"cancelling a completed writer does not delete its finished output");
    const auto original=read(target);
    check(!writer.open(target,48000,2,UINT64_MAX,800,error) && read(target)==original,
        "resumable writer validates layout before touching an existing file");
    const auto cancelled=directory/"cancelled.wav";
    check(writer.open(cancelled,48000,2,480000,800,error),"cancel fixture starts a long bounded audio preparation");
    writer.step(mixer,error,1);writer.cancel();
    check(!fs::exists(cancelled) && writer.step(mixer,error)==S::Failed,
        "cancel closes and removes partial audio and rejects later resume");
    const auto bad=directory/"bad-step.wav";
    check(writer.open(bad,48000,2,8,4,error) &&
        writer.step([](auto,size_t n,auto& pcm){pcm.assign(n,3);},error)==S::Failed && !fs::exists(bad) && !error.empty(),
        "short audio step fails and removes its incomplete output");
    check(writer.open(bad,48000,2,8,4,error) &&
        writer.step([](auto,size_t,auto&){throw 1;},error)==S::Failed && !fs::exists(bad),
        "throwing mixer leaves no partial audio and can be reopened afterwards");
    calls=0;
    check(writer.open(bad,48000,2,8,4,error) &&
        writer.step([&](auto,size_t n,auto& pcm){if(++calls==1)pcm.assign(n*2,0);},error,2,std::chrono::milliseconds(1000))==S::Failed &&
        !fs::exists(bad),"resumed writer clears the buffer before every callback");
    check(writer.open(bad,48000,2,48000,1000000,error) &&
        writer.step([](auto,size_t n,auto& pcm){pcm.assign(n*2,0);},error,64,std::chrono::milliseconds(0))==S::Pending &&
        writer.writtenFrames()==16384 && writer.peakSamples()<=32768,
        "zero time budget yields after one block capped at 64 KiB");
    writer.cancel();
    const auto destroyed=directory/"destroyed-partial.wav";
    {W temporary;temporary.open(destroyed,48000,2,48000,800,error);}
    check(!fs::exists(destroyed),"destroying a pending job closes and removes its owned partial WAV");
    check(writer.open(bad,48000,2,0,800,error) && writer.step(mixer,error)==S::Complete && fs::file_size(bad)==44,
        "empty PCM layout finalizes a valid header without a mixer call");
}
