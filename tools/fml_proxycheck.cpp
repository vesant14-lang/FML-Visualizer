#include "../fml_app/VisualizerProxyCache.hpp"
#include <iostream>
#include <thread>
int main(int argc,char** argv){
    if(argc!=3)return 2;
    fml::VisualizerProxyCache cache;
    cache.store.root=std::filesystem::absolute("proxy-persistence-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));
    if(!cache.start(argv[1],argv[2])){std::cout<<cache.status;return 1;}
    for(int i=0;i<2000 && cache.busy();++i){cache.poll();std::this_thread::sleep_for(std::chrono::milliseconds(10));}
    std::cout<<cache.status<<"\n"<<cache.problem<<"\n";
    if(!cache.find(argv[1]))return 1;
    int failures=0;const auto check=[&](bool ok,const char* name){std::cout<<(ok?"PASS: ":"FAIL: ")<<name<<"\n";failures+=!ok;};
    const auto saved=cache.find(argv[1])->file;
    check(saved.parent_path()==cache.store.root,"validated proxy persisted inside dedicated cache");
    fml::VisualizerProxyCache reopened;reopened.store.root=cache.store.root;
    check(reopened.find(argv[1]) && reopened.find(argv[1])->file==saved,"new cache instance reuses validated proxy");
    check(reopened.sourceFor(argv[1],true)==argv[1],"exact export bypasses persistent proxies");
    int w=0,h=0;double duration=0;
    check(reopened.store.find("different fingerprint",w,h,duration).empty(),"different source fingerprint cannot reuse proxy");
    const auto bytes=reopened.store.bytes();check(bytes>0,"persistent budget counts video bytes");
    reopened.store.budgetBytes=bytes-1;
    check(reopened.store.prune()==1 && reopened.store.bytes()==0,"budget evicts an owned validated pair");
    check(reopened.sourceFor(argv[1],false)==argv[1],"evicted proxy falls back to original");
    const auto foreign=cache.store.root/"unrelated.mp4";
    {std::ofstream out(foreign);out<<"not owned by the proxy cache";}
    check(reopened.store.prune(0,true)==0 && std::filesystem::exists(foreign),"cleanup never deletes unowned files");
    fml::VisualizerProxyStore limited;limited.root=cache.store.root/"budget-test";limited.budgetBytes=1;
    check(limited.publish(foreign,"fixture",10,10,1000).empty(),"oversize proxy is not persisted");
    limited.budgetBytes=1000;
    const auto fixture=limited.publish(foreign,"fixture",10,10,1000);
    check(!fixture.empty() && limited.find("fixture",w,h,duration)==fixture,"store publishes and reloads its exact metadata");
    {std::ofstream out(fixture,std::ios::app);out<<"changed";}
    check(limited.find("fixture",w,h,duration).empty(),"modified proxy payload invalidates its saved stamp");
    std::cout<<"Persistent proxy checks: "<<failures<<" failures\n";return failures?1:0;
}
