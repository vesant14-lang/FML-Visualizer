#include "../fml_app/FfmpegPipe.hpp"
#include "../fml_app/FfmpegFramePool.hpp"
#include "../fml_core/Pcm16WaveStream.hpp"
#include "../fml_core/Pcm16WaveWriter.hpp"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <fstream>
#include <iostream>
#include <chrono>
#include <vector>
#include <algorithm>
namespace fs=std::filesystem;
static int child(int argc,char** argv) {
    const std::string mode=argv[2];
    if(mode=="stall"){Sleep(30000);return 0;}
    if(mode=="fail"){const char text[]="intentional child failure";DWORD n;WriteFile(GetStdHandle(STD_ERROR_HANDLE),text,sizeof(text)-1,&n,nullptr);return 7;}
    if(argc<4)return 2;
    if(mode=="flood"){
        std::vector<char> message(4096,'x');DWORD n;
        for(int i=0;i<1024;++i)if(!WriteFile(GetStdHandle(STD_ERROR_HANDLE),message.data(),DWORD(message.size()),&n,nullptr))return 3;
        const char tail[]="FML_QUEUE_LOG_TAIL";WriteFile(GetStdHandle(STD_ERROR_HANDLE),tail,sizeof(tail)-1,&n,nullptr);
    }
    Sleep(100);std::ofstream out(fs::u8path(argv[3]),std::ios::binary);std::vector<char> bytes(512*1024);DWORD n=0;
    while(ReadFile(GetStdHandle(STD_INPUT_HANDLE),bytes.data(),DWORD(bytes.size()),&n,nullptr) && n){out.write(bytes.data(),n);Sleep(1);}
    if(mode=="slowfinish")Sleep(600);
    return out?0:4;
}
static std::vector<unsigned char> read(const fs::path& file){std::ifstream in(file,std::ios::binary);return {std::istreambuf_iterator<char>(in),{}};}
int main(int argc,char** argv) {
    if(argc>=3 && std::string(argv[1])=="--child")return child(argc,argv);
    if(argc!=3)return 2;
    const auto directory=fs::absolute(fs::u8path(argv[2]));if(fs::exists(directory))return 2;fs::create_directories(directory);
    wchar_t exe[32768]{};GetModuleFileNameW(nullptr,exe,32768);const auto self=fs::path(exe).u8string();
    int failures=0;const auto check=[&](bool ok,const char* s){std::cout<<(ok?"PASS: ":"FAIL: ")<<s<<std::endl;failures+=!ok;};
    fml::FfmpegPipe pipe;std::string error;
    #include "PcmWaveStreamChecks.inl"
    #include "PcmWaveStepChecks.inl"
    #include "FfmpegPollingChecks.inl"
    {
        fml::FfmpegFramePool pool;auto first=pool.acquire(4096,8192);
        const auto address=first.data();pool.recycle(std::move(first),8192);
        auto reused=pool.acquire(4096,8192);
        check(reused.data()==address && !pool.bytes(),"same-sized frame reuses its allocation");
        pool.recycle(std::move(reused),8192);auto resized=pool.acquire(8192,8192);
        check(resized.size()==8192 && pool.bytes()==0,"dimension change releases old idle storage before allocation");
        pool.recycle(std::move(resized),0);
        check(pool.bytes()==0,"idle buffer cannot exceed budget left by active frames");
        bool rejected=false;try{pool.acquire(4096,4095);}catch(const std::length_error&){rejected=true;}
        check(rejected,"pool rejects oversized request before allocation");
        for(int i=0;i<5;++i){std::vector<unsigned char> p(1024);pool.recycle(std::move(p),8192);}
        check(pool.bytes()==3072,"pool retains at most three idle allocations");pool.clear();
        check(pool.bytes()==0,"clearing pool releases all retained frame memory");
    }
    for(const auto* mode:{"sink","flood"}){
        const auto target=directory/(std::string(mode)+".bin");
        check(pipe.open(self,{"--child",mode,target.u8string()},error),"transport child starts without a shell");
        std::vector<unsigned char> expected,frame(512*1024);bool accepted=true;
        for(int i=0;i<32;++i){for(size_t b=0;b<frame.size();++b)frame[b]=static_cast<unsigned char>(b*13+i*7);
            expected.insert(expected.end(),frame.begin(),frame.end());accepted=accepted && pipe.write(frame.data(),frame.size(),error);
            std::fill(frame.begin(),frame.end(),0); // caller can immediately reuse its source buffer
        }
        check(accepted && pipe.finish(error),"finish drains every accepted packet before closing stdin");
        check(read(target)==expected,"ordered bytes survive queueing and immediate caller buffer reuse");
        const auto stats=pipe.queueStats();
        check(stats.acceptedPackets==32 && stats.completedPackets==32 && !stats.queuedBytes,"accepted and completed packet counts agree");
        check(stats.peakPackets<=3 && stats.peakPackets>1 && stats.peakBytes<=128u*1024*1024,"queue includes active writes in packet and memory limits");
        if(std::string(mode)=="flood")check(pipe.log().size()<=16384 && pipe.log().find("FML_QUEUE_LOG_TAIL")!=std::string::npos,"independent stderr drain avoids flood deadlock and retains bounded tail");
    }
    check(pipe.open(self,{"--child","fail"},error),"failing child starts");
    unsigned char sample=1;pipe.write(&sample,1,error);
    check(!pipe.finish(error) && !pipe.isOpen(),"child failure is not reported as successful export");
    check(pipe.open(self,{"--child","stall"},error),"blocked child starts");
    check(!pipe.write(&sample,129u*1024*1024,error),"oversize packet rejected before accessing its data");
    std::vector<unsigned char> block(2*1024*1024,42);
    check(pipe.write(block.data(),block.size(),error) && pipe.write(block.data(),block.size(),error),"bounded queue accepts frames while the consumer is blocked");
    const auto before=std::chrono::steady_clock::now();pipe.abort();
    check(!pipe.isOpen() && std::chrono::duration<double>(std::chrono::steady_clock::now()-before).count()<5,"abort cancels blocked IO and joins both workers");
    const auto video=directory/"rgba.mkv",raw=directory/"rgba.raw";
    check(pipe.open(argv[1],{"-hide_banner","-loglevel","error","-f","rawvideo","-pix_fmt","rgba","-s","64x36","-r","60","-i","pipe:0","-an","-c:v","ffv1","-threads","1","-pix_fmt","bgra","-n",video.u8string()},error),"real lossless RGBA encoder starts");
    std::vector<unsigned char> expected,frame(64*36*4);bool accepted=true;
    for(int f=0;f<30;++f){for(size_t p=0;p<frame.size();p+=4){frame[p]=static_cast<unsigned char>(p+f*7);frame[p+1]=static_cast<unsigned char>(p/4+f);frame[p+2]=static_cast<unsigned char>(f*8);frame[p+3]=(p/4)%2?255:0;}
        expected.insert(expected.end(),frame.begin(),frame.end());accepted=accepted && pipe.write(frame.data(),frame.size(),error);}
    check(accepted && pipe.finish(error),"real 30-frame encode finalizes");
    check(pipe.open(argv[1],{"-hide_banner","-loglevel","error","-i",video.u8string(),"-threads","1","-f","rawvideo","-pix_fmt","rgba","-n",raw.u8string()},error) && pipe.finish(error),"decode-only child finishes with an empty input queue");
    check(read(raw)==expected,"all 30 decoded frames retain exact order, pixels and alpha");
    check(!pipe.write(&sample,1,error),"writes after finalization are rejected");
    std::cout<<"Queue checks: "<<failures<<" failures\n";return failures?1:0;
}
