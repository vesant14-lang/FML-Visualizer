#pragma once
#include "TimelineVideo.hpp"
#include <algorithm>
#include <filesystem>
#include <memory>
#include <vector>
namespace fml {
// Identical source/time requests share one publication. Different timestamps
// get independent mailboxes, bounded by the preview reader budget.
class SharedTimelineVideoPool {
public:
    struct Slot {
        std::string source;std::unique_ptr<TimelineVideo> decoder;
        TimelineVideoFrame frame;uint64_t revision=0,tick=0,used=0;double wanted=-1,lastRequest=-1;
        std::filesystem::file_time_type stamp{};std::uintmax_t bytes=0;
    };
    size_t limit=8;uint64_t tick=0,hits=0,misses=0;
    std::vector<std::unique_ptr<Slot>> slots;
    void beginTick(){++tick;}
    Slot* acquire(const std::string& source,double at,bool offline=false) {
        std::error_code ec;const auto path=std::filesystem::u8path(source);
        const auto stamp=std::filesystem::last_write_time(path,ec);
        const auto bytes=ec?0:std::filesystem::file_size(path,ec);
        for(auto& s:slots)if(s->source==source && s->stamp==stamp && s->bytes==bytes && s->wanted==at) {
            s->tick=tick;s->used=tick;++hits;return s.get();
        }
        Slot* candidate=nullptr;
        for(auto& s:slots)if(s->tick!=tick || offline) {
            if(!candidate || (s->source==source && candidate->source!=source) ||
               (s->source==candidate->source && s->used<candidate->used))candidate=s.get();
        }
        if(!candidate && slots.size()<limit){slots.push_back(std::make_unique<Slot>());candidate=slots.back().get();}
        if(!candidate)return nullptr;
        if(candidate->source!=source || candidate->stamp!=stamp || candidate->bytes!=bytes || !candidate->decoder) {
            candidate->decoder=std::make_unique<TimelineVideo>(path);candidate->source=source;
            candidate->stamp=stamp;candidate->bytes=bytes;candidate->frame={};candidate->revision=0;candidate->lastRequest=-1;
        }
        candidate->wanted=at;candidate->tick=candidate->used=tick;++misses;return candidate;
    }
    void trim(){
        slots.erase(std::remove_if(slots.begin(),slots.end(),[&](const auto& s){return tick-s->used>180;}),slots.end());
        size_t bytes=0;for(const auto& s:slots)bytes+=s->frame.bgra.capacity();
        for(auto& s:slots)if(bytes>128ull*1024*1024 && s->tick!=tick){bytes-=s->frame.bgra.capacity();s->frame={};}
        while(slots.size()>limit){const auto i=std::min_element(slots.begin(),slots.end(),[](const auto& a,const auto& b){return a->used<b->used;});if((*i)->tick==tick)break;slots.erase(i);}
    }
};
}
