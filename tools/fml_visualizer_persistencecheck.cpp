#include "../fml_app/VisualizerPersistence.hpp"
#include <cstdio>
#include <fstream>
#include <iterator>

int wmain(int argc,wchar_t** argv) {
    using namespace fml::viz::persist;
    if(argc!=2)return 2;
    const fs::path root=argv[1];std::error_code ec;
    if(fs::exists(root))return 2; // Do not overwrite an earlier run or user files.
    fs::create_directories(root,ec);if(ec)return 2;
    int failed=0,checks=0;
    const auto check=[&](bool ok,const char* label){++checks;std::printf("%s: %s\n",ok?"PASS":"FAIL",label);if(!ok)++failed;};
    const auto read=[](const fs::path& p){std::ifstream f(p,std::ios::binary);return std::string(std::istreambuf_iterator<char>(f),{});};
    std::string error;
    const auto target=root/fs::path(L"José_資料_\U0001F600.fmlviz");
    Revision absent;
    check(atomicWrite(target,"original\n",&absent,error),"Unicode project creation");
    Revision original;check(readRevision(target,original,error),"Read native-path revision");
    check(original==revisionOf("original\n"),"Revision matches exact bytes");
    check(atomicWrite(target,"outside\n",nullptr,error),"External writer fixture");
    check(!atomicWrite(target,"stale\n",&original,error),"Stale save rejected");
    check(read(target)=="outside\n","External revision preserved");
    Revision current;check(readRevision(target,current,error),"Refresh revision");
    check(!atomicWrite(target,"new\n",&current,error,[](std::string& e){e="injected backup failure";return false;}),"Pre-publication failure returned");
    check(read(target)=="outside\n","Failed publish preserves previous file");
    const bool late=atomicWrite(target,"new\n",&current,error,[&](std::string&){std::ofstream f(target,std::ios::binary|std::ios::trunc);f<<"late external edit\n";f.close();return true;});
    check(!late,"External change immediately before publication rejected");
    check(read(target)=="late external edit\n","Late external revision preserved");
    {
        WriteLease first(target),second(target);
        check(first.valid()&&!second.valid(),"Concurrent cooperative writer excluded");
        check(!atomicWrite(target,"blocked\n",nullptr,error),"Busy writer returns error");
    }
    check(!fs::exists(suffix(target,".fml-save-lock")),"Owned lease removed after close");
    const auto foreign=suffix(target,".fml-save-lock");
    {std::ofstream f(foreign);f<<"unowned";}
    check(!atomicWrite(target,"blocked\n",nullptr,error),"Pre-existing lock never adopted");
    check(read(foreign)=="unowned","Pre-existing file never deleted");
    fs::remove(foreign,ec); // Exact file created immediately above by this fixture.
    const auto recovery=suffix(target,".autosave");
    check(atomicWrite(recovery,"recovery one\n",&absent,error),"Recovery created");
    Revision recoveryRev;readRevision(recovery,recoveryRev,error);
    check(atomicWrite(recovery,"recovery two\n",&recoveryRev,error),"Existing recovery atomically replaced");
    check(read(recovery)=="recovery two\n","Latest recovery readable");
    Revision ignored;
    check(!readRevision(root,ignored,error),"Directory rejected as project file");
    size_t temporaries=0;
    for(const auto& e:fs::directory_iterator(root))if(e.path().extension()==".tmp")++temporaries;
    check(temporaries==0,"Failed and successful writes leave no owned temporary");
    std::printf("SUMMARY: %d checks, %d failures\n",checks,failed);
    return failed?1:0;
}
