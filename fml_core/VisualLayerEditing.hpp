#pragma once
#include <algorithm>
#include <functional>
#include <numeric>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
namespace fml::viz {
struct LayerTreeItem {int id,parent;bool group,collapsed,locked;std::string name;bool audio=false;};
enum class GroupMoveProblem {None, Missing, Locked, MixedDomain, Cycle, Depth};
// Validate the complete proposed graph, including descendants of moved groups.
// Existing deep projects remain loadable; new edits are limited to four groups.
inline GroupMoveProblem validateGroupMove(const std::vector<LayerTreeItem>& items,
        const std::vector<int>& selected,int destination,bool createGroup) {
    std::unordered_map<int,const LayerTreeItem*> byId;
    for(const auto& item:items) byId[item.id]=&item;
    std::unordered_set<int> moving(selected.begin(),selected.end());
    if(moving.empty()) return GroupMoveProblem::Missing;
    for(int id:moving) if(!byId.count(id)) return GroupMoveProblem::Missing;
    const bool audio=byId[*moving.begin()]->audio;
    const auto locked=[&](int id) {
        std::unordered_set<int> seen;
        while(id>=0) {
            if(!seen.insert(id).second || !byId.count(id)) return true;
            if(byId[id]->locked) return true;
            id=byId[id]->parent;
        }
        return false;
    };
    if(destination>=0 && (!byId.count(destination) || !byId[destination]->group)) return GroupMoveProblem::Missing;
    if(locked(destination)) return GroupMoveProblem::Locked;
    if(destination>=0 && byId[destination]->audio!=audio) return GroupMoveProblem::MixedDomain;
    for(int id:moving) {
        if(byId[id]->audio!=audio) return GroupMoveProblem::MixedDomain;
        if(locked(id)) return GroupMoveProblem::Locked;
    }
    // A parent and its selected descendants move once as a subtree.
    for(const auto& item:items) {
        int p=item.id;bool affected=false;std::unordered_set<int> seen;
        while(p>=0 && byId.count(p) && seen.insert(p).second) {
            if(moving.count(p)) {affected=true;break;} p=byId[p]->parent;
        }
        if(!affected) continue;
        if(locked(item.id)) return GroupMoveProblem::Locked;
        p=item.id;seen.clear();int groups=0;
        while(p>=0) {
            if(!seen.insert(p).second) return GroupMoveProblem::Cycle;
            if(!byId.count(p)) return GroupMoveProblem::Missing;
            const auto& node=*byId[p];groups+=node.group;
            if(moving.count(p)) {
                // Skip selected nodes whose ancestor is also selected.
                bool ancestorSelected=false;int a=node.parent;std::unordered_set<int> ancestors;
                while(a>=0 && byId.count(a) && ancestors.insert(a).second) {
                    if(moving.count(a)) {ancestorSelected=true;break;} a=byId[a]->parent;
                }
                if(!ancestorSelected) {groups+=createGroup;p=destination;}
                else p=node.parent;
            } else p=node.parent;
            if(groups>4) return GroupMoveProblem::Depth;
        }
    }
    return GroupMoveProblem::None;
}
inline std::string layerSearchKey(std::string s) {
    for(size_t i=0;i<s.size();++i) {
        auto c=static_cast<unsigned char>(s[i]);
        if(c>='A' && c<='Z') s[i]=char(c+32);
        else if(c==0xc3 && i+1<s.size()) {
            auto next=static_cast<unsigned char>(s[i+1]);
            if(next>=0x80 && next<=0x9e && next!=0x97) s[i+1]=char(next+32);
            ++i;
        }
    }
    return s;
}
inline std::optional<std::string> validLayerName(std::string s) {
    const auto begin=s.find_first_not_of(" \t\r\n"),end=s.find_last_not_of(" \t\r\n");
    if(begin==std::string::npos) return {};
    s=s.substr(begin,end-begin+1);
    if(s.size()>240 || std::any_of(s.begin(),s.end(),[](unsigned char c){return c<32 || c==127;})) return {};
    return s;
}
inline std::vector<int> visibleLayerTree(const std::vector<LayerTreeItem>& items,const std::string& filter) {
    std::unordered_map<int,std::vector<const LayerTreeItem*>> children;
    std::unordered_map<int,const LayerTreeItem*> lookup;
    for(auto it=items.rbegin();it!=items.rend();++it) {children[it->parent].push_back(&*it);lookup[it->id]=&*it;}
    const auto needle=layerSearchKey(filter);
    std::unordered_set<int> matching,context;
    for(const auto& item:items) if(needle.empty() || layerSearchKey(item.name).find(needle)!=std::string::npos) {
        matching.insert(item.id);int parent=item.parent;
        for(int depth=0;parent>=0 && depth<14;++depth) {
            const auto at=lookup.find(parent);if(at==lookup.end()) break;
            context.insert(parent);parent=at->second->parent;
        }
    }
    std::vector<int> out;
    std::function<void(int,int,bool)> walk=[&](int parent,int depth,bool includedByParent) {
        if(depth>14) return;
        const auto found=children.find(parent);if(found==children.end()) return;
        for(const auto* item:found->second) {
            const bool matches=matching.count(item->id)>0;
            if(!needle.empty() && !includedByParent && !matches && !context.count(item->id)) continue;
            out.push_back(item->id);
            if(item->group && (!item->collapsed || !needle.empty()))
                walk(item->id,depth+1,includedByParent || (!needle.empty() && matches));
        }
    };
    walk(-1,0,false);return out;
}
// Permutation of storage slots: only siblings move. Children keep IDs/parents,
// and non-sibling slots stay untouched even when group records are interleaved.
inline std::optional<std::vector<int>> reorderLayerSiblings(const std::vector<LayerTreeItem>& items,int sourceId,int targetId) {
    int source=-1,target=-1;
    for(int i=0;i<int(items.size());++i) {if(items[i].id==sourceId) source=i;if(items[i].id==targetId) target=i;}
    if(source<0 || target<0 || source==target || items[source].parent!=items[target].parent) return {};
    const int low=std::min(source,target),high=std::max(source,target),parent=items[source].parent;
    std::vector<int> slots;
    for(int i=low;i<=high;++i) if(items[i].parent==parent) {if(items[i].locked) return {};slots.push_back(i);}
    std::vector<int> order(items.size());std::iota(order.begin(),order.end(),0);
    if(source<target) {
        for(size_t i=0;i+1<slots.size();++i) order[slots[i]]=slots[i+1];
        order[slots.back()]=source;
    } else {
        for(size_t i=1;i<slots.size();++i) order[slots[i]]=slots[i-1];
        order[slots.front()]=source;
    }
    return order;
}
} // namespace fml::viz
