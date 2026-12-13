#pragma once
#include "../fml_core/VisualEditorOperations.hpp"
#include <limits>
template<class Check>void runVisualEditorOperationsChecks(Check check) {
    using namespace fml::viz;
    const std::vector<GapClip> track{{1,100,300},{2,600,800},{3,1100,1400}};
    auto p=planCloseGaps(track,450,false);
    check(p.error.empty() && p.shifts.size()==2 && p.shifts[0].id==2 && p.shifts[0].delta==-300 && p.shifts[1].delta==-300,"one gap shifts the complete suffix and retains leading space");
    p=planCloseGaps(track,950,false);check(p.shifts.size()==1 && p.shifts[0].id==3 && p.shifts[0].delta==-300,"later gap leaves earlier clips untouched");
    p=planCloseGaps(track,0,true);check(p.shifts.size()==2 && p.shifts[0].delta==-300 && p.shifts[1].delta==-600,"all gaps accumulate only empty intervals");
    check(planCloseGaps(track,200,false).shifts.empty(),"occupied time is not a gap");
    check(planCloseGaps(track,50,false).shifts.empty() && planCloseGaps(track,1500,false).shifts.empty(),"leading and trailing empty time is retained");
    p=planCloseGaps({{1,0,500},{2,250,1000},{3,1300,1600}},1100,false);check(p.shifts.size()==1 && p.shifts[0].delta==-300,"overlaps occupy a union and do not create fake gaps");
    check(planCloseGaps({{1,0,500},{2,250,1000},{3,1000,1600}},0,true).shifts.empty(),"touching and overlapping clips stay in place");
    p=planCloseGaps({{3,1100,1400},{1,100,300},{2,600,800}},0,true);check(p.shifts.size()==2 && p.shifts.back().delta==-600,"gap planning is independent of storage order");
    check(!planCloseGaps({{1,0,100},{2,200,300,true},{3,400,500}},150,false).error.empty(),"locked moved clip rejects entire plan");
    check(planCloseGaps({{1,0,100,true},{2,200,300}},150,false).error.empty(),"stationary locked clip does not block the suffix");
    check(!planCloseGaps({{1,100,0}},0,true).error.empty(),"invalid interval rejected");
    check(!planCloseGaps(track,std::numeric_limits<double>::quiet_NaN(),true).error.empty(),"nonfinite gap location rejected");
    check(planCloseGaps({},0,true).shifts.empty(),"empty track is a no-op");
    check(std::abs(cutFrameTime(1018,0,5000,60)-1016.6666666666666)<1e-9,"cut rounds to an exact document frame");
    check(cutFrameTime(0,0,5000,60)<0 && cutFrameTime(5000,0,5000,60)<0,"cut cannot create an empty head or tail");
    check(cutFrameTime(50,0,100,0)<0 && cutFrameTime(std::numeric_limits<double>::infinity(),0,100,60)<0,"invalid cut clock rejected");
    check(std::abs(cutFrameTime(1010,0,5000,30000./1001.)/(1000.*1001/30000)-30)<1e-9,"fractional-rate cut keeps frame alignment");
    for(int curve=0;curve<4;++curve) {
        check(editorFadeCurve(0,curve)==0 && editorFadeCurve(1,curve)==1,"fade curves preserve exact endpoints");
        bool monotonic=true;float last=0;for(int i=0;i<=100;++i){const auto v=editorFadeCurve(i*.01f,curve);monotonic=monotonic && v>=last && v>=0 && v<=1;last=v;}
        check(monotonic,"fade curve is monotonic and bounded");
    }
    check(editorFadeCurve(.25f,0)==.25f && editorFadeCurve(.25f,2)==.0625f,"legacy linear fade is unchanged and ease-in has an independent curve");
    check(editorFadeCurve(-1,1)==0 && editorFadeCurve(2,1)==1,"fade evaluation clamps outside range");
    auto r=overviewRange(500,200,1000);check(r.start==400 && r.end==600,"overview centers without changing playback time");
    r=overviewRange(-100,200,1000);check(r.start==0 && r.end==200,"overview cannot pan before document start");
    r=overviewRange(1200,200,1000);check(r.start==800 && r.end==1000,"overview cannot pan beyond document end");
    r=overviewRange(500,5000,1000);check(r.start==0 && r.end==1000,"overview window cannot exceed document");
    r=overviewRange(0,0,0);check(r.start==0 && r.end==1,"empty overview has a finite interval");
}
