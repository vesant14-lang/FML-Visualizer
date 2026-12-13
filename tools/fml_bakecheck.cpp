#include "../fml_app/VisualizerBakeJob.hpp"
#include <atomic>
#include <cmath>
#include <cstdio>
#include <limits>
#include <thread>

int main(int argc,char** argv) {
    using namespace fml::viz;namespace fs=std::filesystem;
    if(argc!=2){std::puts("Usage: fml_bakecheck <new-output-directory>");return 2;}
    const auto root=fs::absolute(fs::u8path(argv[1]));std::error_code ec;
    if(!fs::create_directory(root,ec)){std::puts("Output must be a NEW directory with an existing parent.");return 2;}
    int checks=0,failed=0;
    const auto check=[&](bool ok,const char* label){++checks;failed+=!ok;std::printf("%s: %s\n",ok?"PASS":"FAIL",label);};
    const auto exists=[&](const char* name){return fs::exists(root/name);};
    const BakeSpec spec{2,1,60,1,1000000,1050000};const std::string identity="render-profile-1|original-layers|asset-revision-17";
    const std::vector<unsigned char> rgba{231,17,19,0,34,129,255,127};
    const auto plan=planBake(spec,identity.size());
    check(plan && plan->frames==3 && plan->frameBytes==8 && plan->totalBytes==56+identity.size()+36,"exact frame count and disk admission size");
    if(!plan)return 1;
    check(std::abs(plan->timeMs(2)-1033.3333333333333)<1e-9,"render clock uses absolute document time");
    check(!plan->frameAt(999999) && !plan->frameAt(1050000),"range is half-open and never wraps before start");
    check(plan->frameAt(1000000)==0 && plan->frameAt(1016666)==0 && plan->frameAt(1016667)==1 && plan->frameAt(1049999)==2,"preview lookup follows integer microsecond frame boundaries");
    auto changed=spec;changed.toUs=changed.fromUs+1;
    check(planBake(changed,1)->frames==1,"sub-frame duration still contains the starting frame");
    changed=spec;changed.fpsNum=30000;changed.fpsDen=1001;changed.toUs=1000000+1001000;
    const auto fractional=planBake(changed,1);
    check(fractional && fractional->frames==30 && std::abs(fractional->timeMs(29)-1967.6333333333332)<1e-8,"fractional FPS has no cumulative clock drift");
    changed=spec;changed.toUs=changed.fromUs;
    check(!planBake(changed,1),"empty range rejected");
    changed.toUs=0;check(!planBake(changed,1),"reversed range rejected without unsigned underflow");
    changed=spec;changed.toUs=std::numeric_limits<std::uint64_t>::max();check(!planBake(changed,1),"huge document times rejected before multiplication");
    changed=spec;changed.width=0;check(!planBake(changed,1),"zero dimensions rejected");
    changed.width=8193;check(!planBake(changed,1),"unsupported dimensions rejected");
    changed=spec;changed.width=4096;changed.height=4097;check(!planBake(changed,1),"single frame allocation capped at 64 MiB");
    changed.height=4096;check(bool(planBake(changed,1)),"64 MiB frame boundary accepted");
    for(auto fps: {0u,240001u}){changed=spec;changed.fpsNum=fps;check(!planBake(changed,1),"invalid numerator rejected");}
    for(auto den: {0u,10001u}){changed=spec;changed.fpsDen=den;check(!planBake(changed,1),"invalid denominator rejected");}
    changed=spec;changed.fpsNum=241;check(!planBake(changed,1),"rate above 240 FPS rejected");
    changed.fpsNum=1;changed.fpsDen=2;check(!planBake(changed,1),"rate below 1 FPS rejected");
    check(!planBake(spec,0) && !planBake(spec,65537),"empty or unbounded source identity rejected");
    check(bool(planBake(spec,65536)),"bounded full source identity retained without hash-only comparison");
    check(!planBake(spec,identity.size(),plan->totalBytes-1) && bool(planBake(spec,identity.size(),plan->totalBytes)),"budget includes header and checksums with exact boundary");
    check(!planBake({1920,1080,60,1,0,60000000},1),"raw 1080p minute cannot silently exceed the 8 GiB job budget");
    check(bake_detail::crc32(reinterpret_cast<const unsigned char*>("123456789"),9)==0xcbf43926u,"frame integrity CRC matches the standard reference");
    BakeWriter w;BakeReader r;std::vector<unsigned char> out{1};
    for(const auto* id:{"","../escape","a/b","a\\b","UPPER","a:b",".",".."})
        check(!w.begin(root,id,spec,identity),"invalid cache names cannot escape the cache root");
    check(!w.begin(root,std::string(65,'a'),spec,identity),"unbounded cache name rejected");
    check(!w.begin("relative-cache","safe",spec,identity),"relative root rejected");
    check(!w.begin(root/"missing","safe",spec,identity),"caller must explicitly create the cache root");
    check(!w.begin(root,"budget-denied",spec,identity,plan->totalBytes-1) && !exists("budget-denied.partial"),"budget denial happens before creating files");
    check(w.begin(root,"complete",spec,identity),"start a new private transaction");
    check(!r.open(root,"complete",spec,identity),"reader cannot open a partial bake");
    check(w.append(0,rgba) && w.append(1,rgba) && w.append(2,rgba),"frames append exactly once in sequence");
    check(w.publish() && exists("complete.bake") && !exists("complete.partial"),"only fully closed sequences are published");
    w.cancel();check(exists("complete.bake"),"cancel after completion never removes the completed bake");
    check(fs::file_size(root/"complete.bake"/"frames.rgba")==plan->totalBytes,"disk bytes agree with the admission estimate");
    check(r.open(root,"complete",spec,identity),"reopen completed sequence with matching source identity");
    check(r.read(2,out) && out==rgba && r.read(0,out) && out==rgba && r.read(1,out) && out==rgba,"random access preserves exact RGBA including transparent RGB");
    check(!r.read(3,out) && out.empty() && r.read(0,out) && out==rgba,"out of range read clears stale pixels without poisoning valid seeks");
    r.close();check(!r.read(0,out) && out.empty(),"closed reader cannot return stale pixels");
    check(!w.begin(root,"complete",spec,identity),"existing completed bakes are never overwritten");
    check(!r.open(root,"complete",spec,identity+"changed"),"changed source identity rejects stale bake");
    auto sameSizeIdentity=identity;sameSizeIdentity.back()='8';
    check(!r.open(root,"complete",spec,sameSizeIdentity),"same-length stale identity is compared byte for byte");
    changed=spec;changed.fromUs+=1;
    check(!r.open(root,"complete",changed,identity),"changed absolute range rejects stale bake");
    changed=spec;changed.width=1;changed.height=2;
    check(!r.open(root,"complete",changed,identity),"same byte count but different dimensions rejected");
    changed=spec;changed.fpsNum=59;
    check(!r.open(root,"complete",changed,identity),"same frame count but changed FPS rejected");
    check(!r.open(root,"complete",spec,identity,plan->totalBytes-1),"reader also enforces allocation and storage limits");
    check(w.begin(root,"cancel",spec,identity) && w.append(0,rgba),"partial cancellation fixture");
    w.cancel();w.cancel();check(!exists("cancel.partial") && !exists("cancel.bake"),"cancel is idempotent and removes only its partial transaction");
    {BakeWriter dying;check(dying.begin(root,"destructor",spec,identity) && dying.append(0,rgba),"destructor cleanup fixture");}
    check(!exists("destructor.partial"),"abandoned writer closes and cleans its partial transaction");
    check(w.begin(root,"short",spec,identity) && w.append(0,rgba) && !w.publish() && !exists("short.partial") && !exists("short.bake"),"publishing an incomplete sequence fails and rolls back");
    check(w.begin(root,"order",spec,identity) && !w.append(1,rgba) && !exists("order.partial"),"out of order frame cancels transaction");
    check(w.begin(root,"duplicate",spec,identity) && w.append(0,rgba) && !w.append(0,rgba) && !exists("duplicate.partial"),"duplicate frame cancels transaction");
    check(w.begin(root,"size",spec,identity) && !w.append(0,{1,2,3}) && !exists("size.partial"),"incomplete pixel buffers cannot publish");
    check(w.begin(root,"overflow",spec,identity) && w.append(0,rgba) && w.append(1,rgba) && w.append(2,rgba) && !w.append(3,rgba) && !exists("overflow.bake"),"extra frames fail without a partial publication");
    {BakeWriter rival;check(w.begin(root,"reserved",spec,identity) && !rival.begin(root,"reserved",spec,identity) && exists("reserved.partial"),"another writer cannot acquire or clean the current reservation");w.cancel();}
    std::atomic<int> barrier{0},winners{0};
    const auto compete=[&]{BakeWriter candidate;++barrier;while(barrier.load()<2)std::this_thread::yield();
        const bool won=candidate.begin(root,"race",spec,identity);if(won)++winners;
        ++barrier;while(barrier.load()<4)std::this_thread::yield();};
    std::thread a(compete),b(compete);a.join();b.join();
    check(winners==1 && !exists("race.partial"),"exclusive directory reservation admits exactly one concurrent writer");
    fs::create_directory(root/"orphan.partial");{std::ofstream keep(root/"orphan.partial"/"keep.txt");keep<<"untouched";}
    check(!w.begin(root,"orphan",spec,identity) && fs::exists(root/"orphan.partial"/"keep.txt"),"leftovers from another process are never guessed or deleted");
    check(w.begin(root,"unknown",spec,identity),"unknown-content cleanup fixture");
    {std::ofstream keep(root/"unknown.partial"/"keep.txt");keep<<"untouched";}
    w.cancel();check(fs::exists(root/"unknown.partial"/"keep.txt") && !fs::exists(root/"unknown.partial"/"frames.rgba"),"cleanup is nonrecursive and preserves unexpected contents");
    check(w.begin(root,"collision",spec,identity) && w.append(0,rgba) && w.append(1,rgba) && w.append(2,rgba),"late publication collision fixture");
    fs::create_directory(root/"collision.bake");{std::ofstream keep(root/"collision.bake"/"keep.txt");keep<<"untouched";}
    check(!w.publish() && fs::exists(root/"collision.bake"/"keep.txt") && !exists("collision.partial"),"late destination collision leaves previous content untouched");
    const auto clone=[&](const char* name){fs::create_directory(root/(std::string(name)+".bake"));fs::copy_file(root/"complete.bake"/"frames.rgba",root/(std::string(name)+".bake")/"frames.rgba");};
    clone("truncated");fs::resize_file(root/"truncated.bake"/"frames.rgba",plan->totalBytes-1);
    check(!r.open(root,"truncated",spec,identity),"truncated container rejected before allocation");
    clone("extra");{std::ofstream append(root/"extra.bake"/"frames.rgba",std::ios::app|std::ios::binary);append.put('x');}
    check(!r.open(root,"extra",spec,identity),"trailing unexpected bytes reject container");
    clone("header");{std::fstream corrupt(root/"header.bake"/"frames.rgba",std::ios::in|std::ios::out|std::ios::binary);corrupt.seekp(0);corrupt.put('X');}
    check(!r.open(root,"header",spec,identity),"unknown profile rejected without parsing allocations from disk");
    clone("corrupt");{std::fstream corrupt(root/"corrupt.bake"/"frames.rgba",std::ios::in|std::ios::out|std::ios::binary);corrupt.seekp(std::streamoff(plan->headerBytes+4));corrupt.put('X');}
    check(r.open(root,"corrupt",spec,identity) && !r.read(0,out) && out.empty() && !r.read(1,out),"same-size damaged frame invalidates reader and never returns bad pixels");
    clone("crc");{std::fstream corrupt(root/"crc.bake"/"frames.rgba",std::ios::in|std::ios::out|std::ios::binary);corrupt.seekp(std::streamoff(plan->headerBytes));corrupt.put(0);corrupt.put(0);corrupt.put(0);corrupt.put(0);}
    check(r.open(root,"crc",spec,identity) && !r.read(0,out) && out.empty(),"damaged checksum rejected");
    clone("short-after-open");check(r.open(root,"short-after-open",spec,identity),"post-open truncation fixture");
    fs::resize_file(root/"short-after-open.bake"/"frames.rgba",plan->headerBytes);
    check(!r.read(2,out) && out.empty(),"truncation after opening is caught on frame read");
    clone("changed-after-open");check(r.open(root,"changed-after-open",spec,identity) && r.read(0,out),"post-open corruption fixture warms the reader");
    {std::fstream corrupt(root/"changed-after-open.bake"/"frames.rgba",std::ios::in|std::ios::out|std::ios::binary);corrupt.seekp(std::streamoff(plan->headerBytes+4));corrupt.put('X');}
    check(!r.read(0,out) && out.empty(),"same-size post-open mutation cannot be hidden by stream buffering");
    // Linked directories are unsafe, including Windows junctions. Symlink creation
    // may require Developer Mode; report absence rather than pretending coverage.
    fs::create_directory_symlink(root/"complete.bake",root/"linked.bake",ec);
    if(!ec)check(!r.open(root,"linked",spec,identity),"linked cache directories rejected");
    else std::puts("SKIP: linked-directory fixture needs symlink privileges");
    BakeJob job;std::vector<double> times;std::string current=identity;
    check(job.status()==BakeState::Idle && !job.completedFrames() && !job.totalFrames(),"new job has no inherited progress");
    const auto getIdentity=[&]{return current;};
    const auto render=[&](double at,std::uint32_t width,std::uint32_t height,std::vector<unsigned char>& target) {
        if(width!=2 || height!=1)return false;times.push_back(at);target=rgba;return true;
    };
    check(job.begin(root,"job",spec,identity) && job.totalFrames()==3,"cooperative job begins with known frame count");
    check(job.step(getIdentity,render)==BakeState::Pending && job.completedFrames()==1 && times.size()==1,"one step renders exactly one frame and yields");
    check(job.step(getIdentity,render)==BakeState::Pending && job.completedFrames()==2,"next step does not replay the previous frame");
    check(job.step(getIdentity,render)==BakeState::Complete && job.completedFrames()==3,"last step closes and publishes complete job");
    check(times.size()==3 && std::abs(times.back()-plan->timeMs(2))<1e-9,"callback receives exact absolute rational timestamps");
    check(job.step(getIdentity,render)==BakeState::Complete && times.size()==3,"completed jobs never render again");
    job.cancel();check(job.status()==BakeState::Complete && exists("job.bake"),"cancel cannot erase a completed job");
    check(r.open(root,"job",spec,identity) && r.read(2,out) && out==rgba,"cooperative output is readable with exact pixels");r.close();
    check(job.begin(root,"job-cancel",spec,identity) && job.step(getIdentity,render)==BakeState::Pending,"cancelable job fixture");
    job.cancel();const auto before=times.size();
    check(job.status()==BakeState::Canceled && !exists("job-cancel.partial") && job.step(getIdentity,render)==BakeState::Canceled && before==times.size(),"canceled job cleans staging and calls no renderer");
    check(job.begin(root,"changed-before",spec,identity),"revision invalidation fixture");current+="changed";
    check(job.step(getIdentity,render)==BakeState::Failed && times.size()==before && !exists("changed-before.partial"),"changed source aborts before rendering");current=identity;
    check(job.begin(root,"changed-during",spec,identity),"in-frame revision change fixture");
    check(job.step(getIdentity,[&](double,std::uint32_t,std::uint32_t,std::vector<unsigned char>& target){target=rgba;current+="changed";return true;})==BakeState::Failed && !exists("changed-during.bake") && !exists("changed-during.partial"),"revision is rechecked after rendering before writing or publishing");current=identity;
    auto single=spec;single.toUs=single.fromUs+1;
    check(job.begin(root,"changed-final",single,identity) && job.step(getIdentity,[&](double,std::uint32_t,std::uint32_t,std::vector<unsigned char>& target){target=rgba;current+="changed";return true;})==BakeState::Failed && !exists("changed-final.bake"),"source change in final frame cannot publish stale output");current=identity;
    check(job.begin(root,"render-failed",spec,identity) && job.step(getIdentity,[](double,std::uint32_t,std::uint32_t,std::vector<unsigned char>&){return false;})==BakeState::Failed && !exists("render-failed.partial"),"renderer failure cancels entire job");
    check(job.begin(root,"render-throw",spec,identity) && job.step(getIdentity,[](double,std::uint32_t,std::uint32_t,std::vector<unsigned char>&)->bool{throw 1;})==BakeState::Failed && !exists("render-throw.partial"),"renderer exception cleans owned staging");
    check(job.begin(root,"identity-throw",spec,identity) && job.step([]()->std::string{throw 1;},render)==BakeState::Failed && !exists("identity-throw.partial"),"identity callback exception cleans owned staging");
    check(job.begin(root,"render-size",spec,identity) && job.step(getIdentity,[](double,std::uint32_t,std::uint32_t,std::vector<unsigned char>& target){target={1};return true;})==BakeState::Failed && !exists("render-size.partial"),"wrong renderer output size cannot reach ready state");
    check(job.begin(root,"restart",single,identity) && job.step(getIdentity,render)==BakeState::Complete,"failed job can be restarted with a clean reservation");
    const std::string binaryIdentity("a\0b",3);
    check(job.begin(root,"binary-id",single,binaryIdentity) && job.step([&]{return binaryIdentity;},render)==BakeState::Complete && r.open(root,"binary-id",single,binaryIdentity) && r.read(0,out) && out==rgba,"source identity comparison preserves embedded bytes");r.close();
    const auto unicode=root/fs::u8path("cach\xc3\xa9-prueba");fs::create_directory(unicode);
    check(job.begin(unicode,"unicode",single,identity) && job.step(getIdentity,render)==BakeState::Complete && r.open(unicode,"unicode",single,identity) && r.read(0,out) && out==rgba,"Unicode cache roots use native filesystem paths");r.close();
    check(!job.begin(root,"invalid-after-complete",{},identity) && job.status()==BakeState::Failed && !job.totalFrames() && !job.completedFrames(),"invalid new job cannot expose progress from an earlier completed bake");
    std::printf("SUMMARY: %d checks, %d failures\n",checks,failed);return failed?1:0;
}
