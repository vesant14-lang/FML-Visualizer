#pragma once
#include <cstdint>
#include <cstddef>
#include <map>
#include <tuple>
#include <vector>
namespace fml::viz {
// Exact, bounded memoization; no resampling or approximation of the spectrum.
struct SpectrumAnalysisCache {
    using Key=std::tuple<double,size_t,int,int,int,float,float>;
    std::map<Key,std::vector<float>> values;
    const void* host=nullptr;
    uint64_t documentRevision=0,sourceRevision=0;
    void clear(){values.clear();}
    void validate(const void* owner,uint64_t document,uint64_t source) {
        if(host!=owner || documentRevision!=document || sourceRevision!=source)clear();
        host=owner;documentRevision=document;sourceRevision=source;
    }
    void remember(const Key& key,const std::vector<float>& result) {
        // Keep the timeline history bounded, even after arbitrary seeks.
        if(values.size()>=4096)values.erase(values.begin());
        values.emplace(key,result);
    }
};
}
