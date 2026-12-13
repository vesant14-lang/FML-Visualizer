#pragma once
#include <string>
#include <unordered_map>
#include <vector>
namespace fml::viz {
struct SceneNode {int id,parent;bool group;};
inline std::string validateSceneGraph(const std::vector<SceneNode>& nodes) {
    if(nodes.size()>4096) return "Too many layers";
    std::unordered_map<int,SceneNode> lookup;
    for(const auto& n:nodes) if(n.id<0 || !lookup.emplace(n.id,n).second) return "Duplicate or invalid layer ID";
    for(const auto& n:nodes) {
        int parent=n.parent,depth=0;
        while(parent>=0) {
            auto found=lookup.find(parent);
            if(found==lookup.end() || !found->second.group) return "Missing or invalid parent group";
            if(parent==n.id || ++depth>14) return "Cyclic or excessively nested group";
            parent=found->second.parent;
        }
    }
    return {};
}
}
