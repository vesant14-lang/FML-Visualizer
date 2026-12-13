#include "../fml_core/VisualParticles.hpp"
#include "../fml_core/VisualSpectrumResponse.hpp"
#include "../fml_core/VisualSceneGraph.hpp"
#include "../fml_core/VisualEffectPlan.hpp"
#include "../fml_core/VisualCharacterTiming.hpp"
#include "../fml_core/VisualExportCompletion.hpp"
#include "../fml_core/VisualTimelineLayout.hpp"
#include "../fml_core/VisualEffectPlacement.hpp"
#include "../fml_core/VisualMediaValidation.hpp"
#include "../fml_core/VisualLayerEditing.hpp"
#include "../fml_core/VisualAffine2D.hpp"
#include "VisualParticleChecks.hpp"
#include "VisualPerformanceChecks.hpp"
#include "CreativePassTimingChecks.hpp"
#include "VisualEditorOperationsChecks.hpp"
#include "../fml_core/VisualParticleTriggers.hpp"
#include <chrono>
#include <cstdio>
#include <limits>
int main() {
    using namespace fml::viz;int failed=0;
    auto check=[&](bool ok,const char* name){std::printf("%s: %s\n",ok ? "PASS" : "FAIL",name);failed+=!ok;};
    runVisualParticleChecks(check);
    runVisualPerformanceChecks(check);
    runCreativePassTimingChecks(check);
    runVisualEditorOperationsChecks(check);
    {
        PatternProject project;const int id=project.addPattern("hits",100),track=project.addTrack();
        project.addEvent(id,0,1,0,0);project.addEvent(id,0,.5f,0,1);project.addEvent(id,50,1);
        const int clip=project.place(id,track,0);project.clip(clip)->lengthMs=1000;
        auto hits=particlePatternHits(project,id,-1,0,250);
        check(hits.size()==9 && hits.front().atMs==250 && hits.back().atMs==0,"particle trigger streams retain simultaneous hits and loop boundaries");
        check(particlePatternHits(project,id,1,0,250).size()==3,"particle trigger lane filter");
        check(particlePatternHits(project,id,-1,251,300).size()==2,"particle trigger lifetime window");
        project.clip(clip)->timeScale=2;
        check(particlePatternHits(project,id,-1,0,250).size()==5,"particle trigger time scale");
        project.track(track)->enabled=false;
        check(particlePatternHits(project,id,-1,0,250).empty(),"particle trigger muted track");
        project.track(track)->enabled=true;project.clip(clip)->timeScale=1;project.clip(clip)->lengthMs=86400000;
        check(particlePatternHits(project,id,-1,0,86400000).size()==2048,"particle trigger long loops bounded by output limit");
        check(particlePatternHits(project,id,-1,0,std::numeric_limits<double>::infinity()).empty(),"particle trigger invalid time rejected");
    }
    ExportCompletion completion;
    {
    const auto near=[](float a,float b){return std::abs(a-b)<.001f;};
    const auto outer=Affine2D::around(640,360,70,-30,.7f,.4f,.45f);
    const auto inner=Affine2D::around(640,360,-25,40,1.3f,.8f,-.7f);
    const auto nested=outer*inner;const auto inverse=nested.inverse();
    const auto p=nested.point(123,456),q=inner.point(123,456),r=outer.point(q[0],q[1]);
    check(near(p[0],r[0]) && near(p[1],r[1]),"nested affine multiplication follows render order");
    check(inverse.has_value(),"nonuniform rotated parent chain is invertible");
    const auto restored=inverse->point(p[0],p[1]);
    check(near(restored[0],123) && near(restored[1],456),"nested point roundtrip preserves local coordinates");
    const auto delta=inverse->vector(17,-9),screen=nested.vector(delta[0],delta[1]);
    check(near(screen[0],17) && near(screen[1],-9),"pointer delta follows cursor under rotated anisotropic parents");
    const auto translation=Affine2D::around(100,50,800,-200,1,1,0).vector(3,7);
    check(near(translation[0],3) && near(translation[1],7),"translation does not affect drag vectors");
    check(!Affine2D::around(0,0,0,0,0,1,0).inverse(),"singular parent rejects inverse instead of dividing by zero");
    const auto mirror=Affine2D::around(640,360,0,0,-1,1,.2f);
    check(mirror.inverse().has_value(),"mirrored parent is invertible");
    Affine2D invalid;invalid.a=std::numeric_limits<float>::quiet_NaN();
    check(!invalid.inverse(),"nonfinite affine input rejected");
    }
    check(validLayerName("  Title  ")==std::optional<std::string>("Title"),"layer name trims edges");
    check(!validLayerName(" \t ") && !validLayerName(std::string(241,'x')) && !validLayerName("a\nb"),"invalid names rejected");
    check(validLayerName("Escena ##1").has_value(),"user names may contain ImGui markers");
    std::vector<LayerTreeItem> tree={{1,3,false,false,false,"Child"},{2,-1,false,false,false,"Other"},{3,-1,true,true,false,"Folder"}};
    check(visibleLayerTree(tree,"")==std::vector<int>({3,2}),"folded groups hide children");
    check(visibleLayerTree(tree,"CHILD")==std::vector<int>({3,1}),"search includes folded ancestor context");
    check(visibleLayerTree(tree,"folder")==std::vector<int>({3,1}),"matching group includes descendants");
    check(visibleLayerTree(tree,"missing").empty(),"unmatched layer search is empty");
    check(layerSearchKey("\xc3\x81RBOL")=="\xc3\xa1rbol","Spanish case-insensitive search");
    auto reordered=reorderLayerSiblings(tree,2,3);
    check(reordered && *reordered==std::vector<int>({0,2,1}),"reorder leaves child slots unchanged");
    check(!reorderLayerSiblings(tree,1,2),"reorder cannot silently change parents");
    tree[2].locked=true;check(!reorderLayerSiblings(tree,2,3),"locked sibling cannot be crossed");tree[2].locked=false;
    check(validateGroupMove(tree,{1},-1,true)==GroupMoveProblem::None,"nested layer can enter new root group");
    check(validateGroupMove(tree,{1},3,true)==GroupMoveProblem::None,"subgroup creation within existing parent");
    check(validateGroupMove(tree,{3},3,false)==GroupMoveProblem::Cycle,"group cannot parent itself");
    check(validateGroupMove(tree,{999},-1,true)==GroupMoveProblem::Missing,"deleted selection rejected");
    check(validateGroupMove(tree,{1},2,false)==GroupMoveProblem::Missing,"non-group destination rejected");
    tree.push_back({4,-1,false,false,false,"Audio",true});
    tree.push_back({5,-1,true,false,false,"Audio bus",true});
    check(validateGroupMove(tree,{4},5,false)==GroupMoveProblem::None,"audio layer can move to audio group");
    check(validateGroupMove(tree,{4},3,false)==GroupMoveProblem::MixedDomain,"audio cannot enter visual group");
    check(validateGroupMove(tree,{4,2},-1,true)==GroupMoveProblem::MixedDomain,"mixed audio and video selection rejected");
    tree[0].locked=true;
    check(validateGroupMove(tree,{3},-1,true)==GroupMoveProblem::Locked,"locked descendants prevent subtree move");tree[0].locked=false;
    tree[2].locked=true;
    check(validateGroupMove(tree,{1},-1,false)==GroupMoveProblem::Locked,"locked ancestor prevents moving its child");tree[2].locked=false;
    std::vector<LayerTreeItem> deep={{1,-1,true,false,false,"a"},{2,1,true,false,false,"b"},{3,2,true,false,false,"c"},{4,3,true,false,false,"d"},{5,4,false,false,false,"clip"}};
    check(validateGroupMove(deep,{5},4,false)==GroupMoveProblem::None,"four group levels allowed");
    check(validateGroupMove(deep,{5},4,true)==GroupMoveProblem::Depth,"fifth group level rejected");
    check(validateGroupMove(deep,{1},-1,true)==GroupMoveProblem::Depth,"subtree depth counts when wrapping root");
    check(validateGroupMove(deep,{1},3,false)==GroupMoveProblem::Cycle,"group cannot enter descendant");
    check(validateGroupMove(deep,{3,4,5},-1,true)==GroupMoveProblem::None,"parent and selected descendants move once");
    const auto late=placeEffect(0,30000,50000,60000);
    check(late && late->start==30000 && late->end==40000,"effect duration starts at the clamped late clip position");
    const auto early=placeEffect(12000,30000,35000,60000);
    check(early && early->start==30000 && early->end==35000,"effect trims to short owner");
    const auto tail=placeEffect(99999,0,10000,10000);
    check(tail && tail->start==9999 && tail->end==10000,"effect placed at owner end retains one millisecond");
    check(!placeEffect(0,20000,30000,10000),"owner outside document rejected");
    check(!placeEffect(0,0,0,10000),"zero duration owner rejected");
    check(!placeEffect(std::numeric_limits<float>::quiet_NaN(),0,10000,10000),"nonfinite effect placement rejected");
    check(inspectMediaFile("")==MediaFileProblem::InvalidPath,"empty media path rejected");
    check(inspectMediaFile("https://invalid.test/video.mp4")==MediaFileProblem::InvalidPath,"external URL is not a local import");
    check(inspectMediaFile(std::string("a\0b",3))==MediaFileProblem::InvalidPath,"embedded NUL rejected");
    const auto fixture=std::filesystem::current_path()/("media-check-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directory(fixture);
    {std::ofstream empty(fixture/"empty.mp4",std::ios::binary);}
    {std::ofstream readable(fixture/"readable.mp4",std::ios::binary);readable.put('x');}
    check(inspectMediaFile(fixture.u8string())==MediaFileProblem::Missing,"folder is not an importable media file");
    check(inspectMediaFile((fixture/"missing.mp4").u8string())==MediaFileProblem::Missing,"missing media rejected");
    check(inspectMediaFile((fixture/"empty.mp4").u8string())==MediaFileProblem::Empty,"zero-byte media rejected");
    check(inspectMediaFile((fixture/"readable.mp4").u8string())==MediaFileProblem::None,"readability preflight does not pretend to validate codec");
    std::vector<TimelineLayer> rows={{1,3,7,1,false,false,true},{2,3,7,3,false,false,true},{3,-1,-1,0,true,false,false},{4,-1,7,0,false,false,false}};
    auto layout=timelineLayout(rows,28,17);
    check(layout.rows.size()==4 && layout.rows[0].index==3 && layout.rows[1].index==2 &&
        layout.rows[2].index==1 && layout.rows[2].depth==1,"timeline follows hierarchy and draw order");
    check(layout.rows[2].offset==layout.rows[3].offset && layout.rows[2].height==79 &&
        layout.rows[3].height==79 && layout.height==135,"split clips share exact measured row including effect height");
    rows[2].collapsed=true;layout=timelineLayout(rows,28,17);
    check(layout.rows.size()==2 && layout.height==56,"collapsed group removes children from both drawing and hit layout");
    completion.selected=CompletionAction::Shutdown;completion.sound=true;
    completion.begin();
    check(completion.armed==CompletionAction::None,"power action requires per-export authorization");
    completion.confirmed=true;completion.begin();
    check(completion.armed==CompletionAction::Shutdown && !completion.confirmed,"power authorization consumed once");
    check(completion.finish(true,false,0) && completion.pending,"success notifies and starts countdown");
    check(completion.tick(1,false)==CompletionAction::None,"countdown cannot act early");
    completion.cancel();
    check(!completion.pending && completion.tick(30,false)==CompletionAction::None,"cancel prevents action");
    completion.begin();
    check(completion.armed==CompletionAction::None,"next export cannot reuse authorization");
    completion.confirmed=true;completion.begin();completion.finish(false,false,0);
    check(!completion.pending,"failed export never triggers completion");
    completion.confirmed=true;completion.begin();completion.finish(true,true,0);
    check(!completion.pending,"unsaved project prevents power action");
    completion.confirmed=true;completion.begin();completion.finish(true,false,0);
    check(completion.tick(10,false)==CompletionAction::None && !completion.pending,"hidden or stalled UI cancels power action");
    completion.selected=CompletionAction::CloseModule;completion.begin();completion.finish(true,true,0);
    for(int i=1;i<30;++i) completion.tick(i,true);
    check(completion.tick(30,true)==CompletionAction::CloseModule && !completion.pending,"completed countdown dispatches once without executing OS actions");
    check(idleFrame(900,8,24,1000,false)==7,"idle holds final frame until next beat cycle");
    check(idleFrame(1000,8,24,1000,false)==0,"idle restarts at exact cycle boundary");
    check(idleFrame(500,8,24,1000,true)==4,"idle fit spans the full beat cycle");
    check(validateSceneGraph({{1,-1,true},{2,1,false},{3,1,true},{4,3,false}}).empty(),"nested scene accepted");
    check(!validateSceneGraph({{1,2,true},{2,1,true}}).empty(),"group cycle rejected");
    check(!validateSceneGraph({{1,9,false}}).empty(),"orphan rejected");
    check(!validateSceneGraph({{1,-1,false},{1,-1,true}}).empty(),"duplicate IDs rejected");
    ParticleSettings p;p.rate=40;p.life=2;p.continuous=true;
    auto first=particlesAt(4,p);particlesAt(8,p);auto replay=particlesAt(4,p);
    bool same=first.size()==replay.size();
    for(size_t i=0;same && i<first.size();++i) same=first[i].x==replay[i].x && first[i].y==replay[i].y && first[i].alpha==replay[i].alpha;
    check(same && first.size()>60,"particles seek/replay and lifetime overlap");
    p.seed=22;auto changed=particlesAt(4,p);check(!changed.empty() && changed[0].x!=first[0].x,"particle seed changes positions");
    check(particlesAt(-1,p).empty() && particlesAt(std::numeric_limits<float>::quiet_NaN(),p).empty(),"particle invalid times rejected");
    p.rate=256;p.life=10;p.continuous=false;p.period=.05f;check(particlesAt(100,p).size()<=2048,"particle work bounded");
    auto sample=[](double ms,size_t count){return std::vector<float>(count,ms<500 ? .8f : .1f);};
    auto bands=spectrumResponse(550,48,.85f,0,0,1,sample);
    spectrumResponse(1000,48,.85f,0,0,1,sample);
    check(bands==spectrumResponse(550,48,.85f,0,0,1,sample) && bands[0]>.1f,"spectrum deterministic release");
    auto silence=spectrumResponse(1000,48,.85f,.2f,0,1,sample);
    check(silence[0]==0,"spectrum noise gate");
    auto bloom=fml::fx::creativeDefaults(fml::fx::creativeCatalog().front());
    auto plan=fml::fx::planEffect(bloom);
    bloom.variant=-1;
    check(fml::fx::planEffect(bloom).size()==1,"legacy Bloom keeps its single-pass shader");
    check(plan.size()==4 && plan.front().input==0 && plan.back().output==3,"Bloom four-pass plan");
    for(auto pass:plan) check(pass.input!=pass.output,"render pass never reads its output");
    return failed ? 1 : 0;
}
