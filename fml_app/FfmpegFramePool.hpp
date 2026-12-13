#pragma once
#include <algorithm>
#include <array>
#include <stdexcept>
#include <vector>

namespace fml {
// Caller serializes access. Idle storage shares the queue's byte budget;
// active frames remain owned exclusively by the writer or FIFO.
class FfmpegFramePool {
    std::array<std::vector<unsigned char>,3> idle;
public:
    size_t bytes() const {size_t n=0;for(const auto& p:idle)n+=p.capacity();return n;}
    void clear(){for(auto& p:idle)std::vector<unsigned char>().swap(p);}
    std::vector<unsigned char> acquire(size_t size,size_t available) {
        if(size>available)throw std::length_error("frame pool budget");
        for(auto& p:idle)if(p.capacity()==size && bytes()<=available) {
            auto result=std::move(p);p={};result.resize(size);return result;
        }
        // Changing dimensions never accumulates idle allocations of old sizes.
        clear();std::vector<unsigned char> result(size);
        // Queue accounting uses packet size; do not accept hidden spare capacity.
        if(result.capacity()!=size)throw std::length_error("frame pool capacity");
        return result;
    }
    void recycle(std::vector<unsigned char>&& packet,size_t available) {
        const size_t capacity=packet.capacity();
        if(capacity>available || bytes()>available-capacity)return;
        for(auto& p:idle)if(!p.capacity()){p=std::move(packet);return;}
    }
};
}
