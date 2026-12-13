#pragma once
#include <array>
#include <cmath>
namespace fml {
inline const std::array<double,1024>& audioSpectrumWindow() {
    static const auto values=[] {
        std::array<double,1024> result{};
        constexpr double pi=3.14159265358979323846;
        for(size_t i=0;i<result.size();++i)
            result[i]=0.5-0.5*std::cos(2.0*pi*static_cast<double>(i)/static_cast<double>(result.size()-1));
        return result;
    }();
    return values;
}
}
