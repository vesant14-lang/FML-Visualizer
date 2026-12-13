#include "../fml_app/FfmpegPipe.cpp"
#include <chrono>
#include <cstdio>
#include <thread>

int main(int argc,char** argv) {
    if(argc==2 && std::string(argv[1])=="--owned-hung-child") {Sleep(17000);return 0;}
    if(argc==2 && std::string(argv[1])=="--owned-output-child") {
        for(int i=0;i<400;++i){char text[4096]{};std::fwrite(text,1,sizeof text,stdout);}return 0;
    }
    wchar_t module[32768]{};GetModuleFileNameW(nullptr,module,32768);
    const auto executable=std::filesystem::path(module).u8string();
    int failed=0;std::string output;unsigned long code=0;
    auto begin=std::chrono::steady_clock::now();
    const bool deadline=fml::runCapturing(executable,{"--owned-hung-child"},output,&code,200);
    const bool deadlineOk=!deadline && std::chrono::steady_clock::now()-begin<std::chrono::seconds(2);
    std::printf("%s: total process deadline includes pipe reads\n",deadlineOk?"PASS":"FAIL");failed+=!deadlineOk;
    std::atomic_bool cancel{false};output.clear();
    std::thread signal([&]{Sleep(100);cancel.store(true);});begin=std::chrono::steady_clock::now();
    const bool cancelled=fml::runCapturing(executable,{"--owned-hung-child"},output,&code,15000,&cancel);
    signal.join();const bool cancelOk=!cancelled && std::chrono::steady_clock::now()-begin<std::chrono::seconds(2);
    std::printf("%s: cancellation reaps the owned child\n",cancelOk?"PASS":"FAIL");failed+=!cancelOk;
    output.clear();const bool overflow=fml::runCapturing(executable,{"--owned-output-child"},output,&code,5000);
    const bool capOk=!overflow && output.size()<1024u*1024+100;
    std::printf("%s: captured output remains bounded\n",capOk?"PASS":"FAIL");failed+=!capOk;
    std::printf("SUMMARY: 3 checks, %d failures\n",failed);return failed?1:0;
}
