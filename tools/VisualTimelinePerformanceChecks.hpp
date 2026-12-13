#pragma once
#include <algorithm>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>
#include "../fml_core/VisualTimelineLayout.hpp"
#include "../fml_core/VisualTimelineScope.hpp"
namespace fml::viz {
inline TimelineLayout referenceTimelineLayout(const std::vector<TimelineLayer>& layers,float rowHeight,float effectHeight) {
    TimelineLayout out;out.rows.reserve(layers.size());
    std::unordered_map<int,std::vector<int>> children;
    for(int i=int(layers.size())-1;i>=0;--i) children[layers[i].parent].push_back(i);
    std::function<void(int,int)> visit=[&](int parent,int depth) {
        if(depth>14) return;
        const auto found=children.find(parent);if(found==children.end()) return;
        int previousTrack=-1;size_t sharedStart=out.rows.size();
        for(int index:found->second) {
            const auto& layer=layers[index];
            const float height=rowHeight+((layer.expanded || layer.effects>1) ? effectHeight*layer.effects : 0);
            const bool shares=!layer.group && layer.track>=0 && layer.track==previousTrack;
            if(shares) {
                auto& first=out.rows[sharedStart];
                const float growth=std::max(0.f,height-first.height);
                // Split clips usually have identical heights. Do not revisit
                // the entire shared row when nothing grows (quadratic work).
                if(growth>0)for(size_t i=sharedStart;i<out.rows.size();++i) out.rows[i].height+=growth;
                out.height+=growth;
                out.rows.push_back({index,depth,first.offset,first.height,false});
            } else {
                sharedStart=out.rows.size();
                out.rows.push_back({index,depth,out.height,height,true});out.height+=height;
            }
            previousTrack=layer.group ? -1 : layer.track;
            if(layer.group && !layer.collapsed) {visit(layer.id,depth+1);previousTrack=-1;}
        }
    };
    visit(-1,0);return out;
}
}


namespace fml::viz {
inline bool sameTimeline(const TimelineLayout& a,const TimelineLayout& b) {
    if(a.height!=b.height || a.rows.size()!=b.rows.size())return false;
    for(size_t i=0;i<a.rows.size();++i){const auto& x=a.rows[i];const auto& y=b.rows[i];
        if(x.index!=y.index || x.depth!=y.depth || x.offset!=y.offset || x.height!=y.height || x.firstInTrack!=y.firstInTrack)return false;}
    return true;
}
inline std::vector<TimelineLayer> referenceTimelineScope(const std::vector<ScopedTimelineLayer>& layers,int requested,std::vector<int>& indices) {
    const auto index=[&](int id){for(int i=0;i<int(layers.size());++i)if(layers[i].layout.id==id)return i;return -1;};
    int root=index(requested);const int scope=root>=0 && layers[root].compound?requested:-1;
    indices.clear();std::vector<TimelineLayer> out;
    for(int i=0;i<int(layers.size());++i){
        const auto& original=layers[i];if(original.layout.id==scope)continue;
        int at=index(original.layout.id),parent=layers[at].layout.parent;bool include=false;
        for(int depth=0;depth<16;++depth){if(parent==scope){include=true;break;}if(parent<0)break;
            at=index(parent);if(at<0 || layers[at].compound)break;parent=layers[at].layout.parent;}
        if(include){auto node=original.layout;if(node.parent==scope)node.parent=-1;out.push_back(node);indices.push_back(i);}
    }
    return out;
}
template<class Check> void runTimelinePerformanceChecks(Check check) {
    uint32_t seed=43;const auto next=[&]{seed=seed*1664525u+1013904223u;return seed;};
    bool same=true,scopeSame=true;
    for(int scene=0;scene<100;++scene){
        std::vector<ScopedTimelineLayer> all;
        for(int i=0;i<300;++i){const int parent=i && next()%3?int(next()%i):-1;const bool group=next()%4==0,compound=group && next()%3==0;
            all.push_back({{i,parent,int(next()%12)-1,int(next()%15),group && !compound,next()%2!=0,next()%2!=0},compound});}
        std::vector<TimelineLayer> flat;for(const auto& node:all)flat.push_back(node.layout);
        same=same && sameTimeline(timelineLayout(flat,30.3f,12.7f),referenceTimelineLayout(flat,30.3f,12.7f));
        for(int scope:{-1,int(next()%300),9999}){std::vector<int> a,b;const auto x=timelineScope(all,scope,a),y=referenceTimelineScope(all,scope,b);
            scopeSame=scopeSame && a==b && x.size()==y.size();
            for(size_t i=0;i<x.size() && scopeSame;++i)scopeSame=scopeSame && x[i].id==y[i].id && x[i].parent==y[i].parent;
            scopeSame=scopeSame && sameTimeline(timelineLayout(x,30,12),referenceTimelineLayout(y,30,12));}
    }
    check(same,"linear row finalization exactly matches RC9.3 across 100 nested layouts");
    check(scopeSame,"indexed scope matches prior parent search across 300 scopes");
    std::vector<TimelineLayer> growing;for(int i=0;i<20000;++i)growing.push_back({i,-1,0,20000-i,false,false,true});
    const auto layout=timelineLayout(growing,30,12);
    bool heights=layout.rows.size()==20000 && layout.height==240030;
    for(const auto& row:layout.rows)heights=heights && row.height==240030 && row.offset==0;
    check(heights,"20000 progressively taller split clips finalize a shared row once");
}
}
