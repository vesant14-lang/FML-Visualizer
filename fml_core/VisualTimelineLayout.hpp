#pragma once
#include <algorithm>
#include <functional>
#include <unordered_map>
#include <vector>
namespace fml::viz {
struct TimelineLayer {
    int id,parent,track,effects;
    bool group,collapsed,expanded;
};
struct TimelineRow {
    int index,depth;
    float offset,height;
    bool firstInTrack;
};
struct TimelineLayout {std::vector<TimelineRow> rows;float height=0;};
inline TimelineLayout timelineLayout(const std::vector<TimelineLayer>& layers,float rowHeight,float effectHeight) {
    TimelineLayout out;out.rows.reserve(layers.size());
    std::unordered_map<int,std::vector<int>> children;
    for(int i=int(layers.size())-1;i>=0;--i) children[layers[i].parent].push_back(i);
    std::function<void(int,int)> visit=[&](int parent,int depth) {
        if(depth>14) return;
        const auto found=children.find(parent);if(found==children.end()) return;
        int previousTrack=-1;size_t sharedStart=out.rows.size(),sharedEnd=sharedStart;
        const auto finishShared=[&]{
            if(sharedStart<sharedEnd){const float h=out.rows[sharedStart].height;
                for(size_t i=sharedStart+1;i<sharedEnd;++i)out.rows[i].height=h;}
            sharedStart=sharedEnd;
        };
        for(int index:found->second) {
            const auto& layer=layers[index];
            const float height=rowHeight+((layer.expanded || layer.effects>1) ? effectHeight*layer.effects : 0);
            const bool shares=!layer.group && layer.track>=0 && layer.track==previousTrack;
            if(shares) {
                auto& first=out.rows[sharedStart];
                const float growth=std::max(0.f,height-first.height);
                // Finalize shared heights once, even when every successive clip
                // grows. Preserve the original float accumulation on the first.
                if(growth>0)first.height+=growth;
                out.height+=growth;
                out.rows.push_back({index,depth,first.offset,first.height,false});
            } else {
                finishShared();
                sharedStart=out.rows.size();
                out.rows.push_back({index,depth,out.height,height,true});out.height+=height;
            }
            sharedEnd=out.rows.size();
            previousTrack=layer.group ? -1 : layer.track;
            if(layer.group && !layer.collapsed) {finishShared();visit(layer.id,depth+1);previousTrack=-1;}
        }
        finishShared();
    };
    visit(-1,0);return out;
}
}
