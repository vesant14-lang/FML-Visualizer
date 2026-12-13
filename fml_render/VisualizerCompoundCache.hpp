#pragma once
#include <cstddef>
#include <cstdint>
namespace fml {
struct CompoundCacheStats {
    uint64_t hits=0,misses=0,stores=0,evictions=0;
    size_t bytes=0,entries=0;
    bool enabled=true;
};
}
