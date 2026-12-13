#pragma once
#include "VisualTimelineLayout.hpp"
namespace fml::viz {
struct ScopedTimelineLayer {TimelineLayer layout;bool compound=false;};
// Build membership once with indexed parents. No repeated linear ID search for
// every layer at each level; output still follows original storage order.
inline std::vector<TimelineLayer> timelineScope(const std::vector<ScopedTimelineLayer>& layers,int requested,
                                               std::vector<int>& indices) {
    std::unordered_map<int,size_t> byId;byId.reserve(layers.size());
    for(size_t i=0;i<layers.size();++i)byId.emplace(layers[i].layout.id,i);
    int scope=-1;const auto root=byId.find(requested);
    if(root!=byId.end() && layers[root->second].compound)scope=requested;
    std::vector<TimelineLayer> nodes;nodes.reserve(layers.size());indices.clear();indices.reserve(layers.size());
    for(size_t i=0;i<layers.size();++i){
        auto node=layers[i].layout;if(node.id==scope)continue;
        int parent=node.parent;bool included=false;
        for(int depth=0;depth<16;++depth){
            if(parent==scope){included=true;break;}if(parent<0)break;
            const auto p=byId.find(parent);if(p==byId.end() || layers[p->second].compound)break;
            parent=layers[p->second].layout.parent;
        }
        if(included){if(node.parent==scope)node.parent=-1;nodes.push_back(node);indices.push_back(int(i));}
    }
    return nodes;
}
}
