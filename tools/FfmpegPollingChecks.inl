{
    using Q=fml::FfmpegQueueState;using F=fml::FfmpegFinishState;
    check(pipe.writeState(1,error)==Q::Failed,"unopened pipe cannot report writable capacity");
    check(pipe.open(self,{"--child","stall"},error),"polling fixture starts a stalled consumer");
    std::vector<unsigned char> frame(2*1024*1024,43);
    bool accepted=true;
    for(int i=0;i<3;++i)accepted=(pipe.tryWrite(frame.data(),frame.size(),error)==Q::Ready)&&accepted;
    check(accepted && pipe.queueStats().queuedPackets==3,"nonwaiting writes fill only the bounded queue including its active packet");
    const auto before=std::chrono::steady_clock::now();bool busy=true;
    for(int i=0;i<100;++i)busy=busy && pipe.writeState(frame.size(),error)==Q::Busy &&
        pipe.tryWrite(frame.data(),frame.size(),error)==Q::Busy && error.empty();
    const auto busyMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-before).count();
    std::cout<<"POLL BUSY: "<<busyMs<<" ms for 100 full-queue retries\n";
    check(busy && busyMs<500,"full queue returns Busy without waiting for its blocked reader");
    check(pipe.queueStats().acceptedPackets==3 && pipe.queueStats().queuedBytes==frame.size()*3,
        "Busy neither accepts a frame nor grows memory or packet counters");
    check(pipe.tryWrite(nullptr,1,error)==Q::Failed && pipe.writeState(129u*1024*1024,error)==Q::Failed,
        "polling rejects invalid frames before accessing their data");
    const auto closing=std::chrono::steady_clock::now();
    check(pipe.pollFinish(error)==F::Pending &&
        std::chrono::duration<double>(std::chrono::steady_clock::now()-closing).count()<.5,
        "finalization returns Pending while accepted frames are still blocked");
    check(pipe.tryWrite(frame.data(),frame.size(),error)==Q::Failed,"EOF request seals the producer against later frames");
    const auto cancelled=std::chrono::steady_clock::now();pipe.abort();
    check(!pipe.isOpen() && std::chrono::duration<double>(std::chrono::steady_clock::now()-cancelled).count()<5,
        "pending finalization remains cancellable with a blocked writer");
    check(pipe.pollFinish(error)==F::Failed,"cancelled finalization is never reported successful");
    const auto target=directory/"polled-ordered.bin";
    check(pipe.open(self,{"--child","slowfinish",target.u8string()},error),"reopen resets all polling and cancellation state");
    std::vector<unsigned char> expected;frame.resize(64*1024);int next=0;bool ok=true;size_t retries=0;
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    while(next<12 && std::chrono::steady_clock::now()<deadline) {
        std::fill(frame.begin(),frame.end(),static_cast<unsigned char>(next*7));
        const auto state=pipe.tryWrite(frame.data(),frame.size(),error);
        if(state==Q::Failed){ok=false;break;}
        if(state==Q::Busy){++retries;Sleep(1);continue;}
        expected.insert(expected.end(),frame.begin(),frame.end());++next;
        std::fill(frame.begin(),frame.end(),255);
    }
    F result=F::Pending;size_t polls=0;double longest=0;
    while(result==F::Pending && std::chrono::steady_clock::now()<deadline) {
        const auto at=std::chrono::steady_clock::now();result=pipe.pollFinish(error);++polls;
        longest=std::max(longest,std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-at).count());
        if(result==F::Pending)Sleep(1);
    }
    std::cout<<"POLL FINISH: "<<polls<<" polls, longest "<<longest<<" ms\n";
    check(ok && next==12 && result==F::Succeeded && polls>10 && longest<500,
        "slow encoder finalization is polled without a process-exit wait on the caller");
    check(read(target)==expected && pipe.queueStats().completedPackets==12,
        "poll retries preserve every frame in exact order and own caller-buffer copies");
    check(pipe.finish(error) && pipe.pollFinish(error)==F::Succeeded && error.empty(),
        "publication reads cached success without closing the process twice");
    check(pipe.tryWrite(frame.data(),frame.size(),error)==Q::Failed,"finalized pipe rejects further frames");
    check(pipe.open(self,{"--child","fail"},error),"polled failure fixture starts");
    result=F::Pending;
    for(int i=0;i<3000 && result==F::Pending;++i){result=pipe.pollFinish(error);if(result==F::Pending)Sleep(1);}
    check(result==F::Failed && !pipe.finish(error) && !error.empty(),"nonzero encoder exit remains a cached failure, never a published success");
}
