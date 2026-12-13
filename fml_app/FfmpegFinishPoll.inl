// Owner-thread polling; worker threads exclusively own blocking pipe I/O.
FfmpegQueueState FfmpegPipe::writeState(size_t bytes,std::string& error) {
    auto& impl=*m_impl;error.clear();
    if(!impl.open){error="ffmpeg no esta abierto";return FfmpegQueueState::Failed;}
    const auto state=impl.input.available(bytes,error);
    if(state!=FfmpegQueueState::Busy){impl.blocked=false;return state;}
    const auto now=std::chrono::steady_clock::now();
    if(!impl.blocked){impl.blocked=true;impl.blockedAt=now;}
    if(now-impl.blockedAt>=std::chrono::seconds(120)) {
        error="tiempo agotado esperando espacio en la cola de ffmpeg";return FfmpegQueueState::Failed;
    }
    return state;
}
FfmpegQueueState FfmpegPipe::tryWrite(const void* data,size_t bytes,std::string& error) {
    if(bytes && !data){error="fotograma invalido de ffmpeg";return FfmpegQueueState::Failed;}
    const auto state=writeState(bytes,error);if(state!=FfmpegQueueState::Ready)return state;
    bool busy=false;
    if(m_impl->input.submit(data,bytes,error,false,&busy))return FfmpegQueueState::Ready;
    return busy ? FfmpegQueueState::Busy:FfmpegQueueState::Failed;
}
FfmpegFinishState FfmpegPipe::pollFinish(std::string& error) {
    auto& impl=*m_impl;error.clear();
    if(impl.finished){error=impl.finishError;return impl.finishOk ? FfmpegFinishState::Succeeded:FfmpegFinishState::Failed;}
    if(!impl.open){error="ffmpeg no esta abierto";return FfmpegFinishState::Failed;}
    const auto fail=[&](const std::string& why) {
        impl.finished=true;impl.finishOk=false;impl.finishError=why;error=why;
        abort();return FfmpegFinishState::Failed;
    };
    const auto now=std::chrono::steady_clock::now();
    if(!impl.finalizing){impl.finalizing=true;impl.finishAt=now;}
    if(!impl.encoderWait) {
        const auto state=impl.input.drainState(error);
        if(state==FfmpegQueueState::Failed)return fail(error);
        if(state==FfmpegQueueState::Busy) {
            if(now-impl.finishAt>=std::chrono::seconds(120))return fail("tiempo agotado al vaciar la cola de ffmpeg");
            return FfmpegFinishState::Pending;
        }
        impl.encoderWait=true;impl.finishAt=now;
    }
    const DWORD waited=WaitForSingleObject(impl.process.hProcess,0);
    if(waited==WAIT_TIMEOUT) {
        if(now-impl.finishAt>=std::chrono::seconds(120))return fail("tiempo agotado al finalizar ffmpeg");
        return FfmpegFinishState::Pending;
    }
    if(waited!=WAIT_OBJECT_0)return fail("no se pudo consultar el estado de ffmpeg");
    DWORD code=1;
    if(!GetExitCodeProcess(impl.process.hProcess,&code))return fail("no se pudo leer la salida de ffmpeg");
    if(!impl.input.messagesFinished()) {
        if(!impl.messageWait){impl.messageWait=true;impl.messageAt=now;}
        if(now-impl.messageAt<std::chrono::seconds(2))return FfmpegFinishState::Pending;
    }
    // I/O is finished (or stderr's bounded grace elapsed); cleanup never waits
    // for an encoder process here. Cancellation/error cleanup can still join.
    impl.input.halt();impl.closeHandles();impl.finished=true;impl.finishOk=(code==0);
    impl.finishError=code==0 ? "":"ffmpeg termino con error";error=impl.finishError;
    return impl.finishOk ? FfmpegFinishState::Succeeded:FfmpegFinishState::Failed;
}
