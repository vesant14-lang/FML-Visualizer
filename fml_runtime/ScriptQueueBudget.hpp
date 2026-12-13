#pragma once
#include "../../third_party/json.hpp"
#include <atomic>
#include <memory>
#include <limits>

namespace fml {
// Leases follow the data, including a batch already drained by the UI. All
// coordinators in a process share the second ceiling; windows cannot multiply it.
class ScriptQueueBudget {
    struct State { std::atomic<size_t> bytes{0}, count{0}; };
    std::shared_ptr<State> m_state = std::make_shared<State>();
    static std::shared_ptr<State> global() { static auto s=std::make_shared<State>(); return s; }
    static bool take(std::atomic<size_t>& counter,size_t amount,size_t limit) {
        auto old=counter.load();
        while(amount<=limit && old<=limit-amount) {
            if(counter.compare_exchange_weak(old,old+amount)) return true;
        }
        return false;
    }
public:
    struct Lease {
        std::shared_ptr<State> local,all; size_t bytes;
        Lease(std::shared_ptr<State> l,std::shared_ptr<State> g,size_t b):local(std::move(l)),all(std::move(g)),bytes(b){}
        ~Lease(){local->bytes-=bytes;--local->count;all->bytes-=bytes;--all->count;}
    };
    struct Stats {size_t bytes,count;};
    static constexpr size_t localBytes=384ull*1024*1024, globalBytes=512ull*1024*1024;
    std::shared_ptr<Lease> acquire(size_t bytes) {
        auto all=global();
        if(!take(m_state->count,1,256))return {};
        if(!take(m_state->bytes,bytes,localBytes)){--m_state->count;return {};}
        if(!take(all->count,1,1024)){m_state->bytes-=bytes;--m_state->count;return {};}
        if(!take(all->bytes,bytes,globalBytes)){--all->count;m_state->bytes-=bytes;--m_state->count;return {};}
        try { return std::make_shared<Lease>(m_state,all,bytes); }
        catch(...){all->bytes-=bytes;--all->count;m_state->bytes-=bytes;--m_state->count;throw;}
    }
    Stats stats() const {return {m_state->bytes.load(),m_state->count.load()};}
    // Conservative allocation estimate, without serializing an unbounded JSON.
    static size_t cost(const nlohmann::json& value,size_t cap=globalBytes,unsigned depth=0) {
        if(depth>128)return cap+1;
        size_t total=128;
        auto add=[&](size_t n){if(n>cap || total>cap-n){total=cap+1;return false;}total+=n;return true;};
        if(value.is_string()) {add(value.get_ref<const std::string&>().size());return total;}
        if(value.is_object()) {
            for(auto it=value.begin();it!=value.end();++it)
                if(!add(it.key().size()+128) || !add(cost(it.value(),cap,depth+1)))break;
        } else if(value.is_array()) for(const auto& child:value)if(!add(cost(child,cap,depth+1)))break;
        return total;
    }
};
}
