#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>
namespace fml::viz {
// GL bottom-up premultiplied RGBA -> top-down straight RGBA. Shared by both paths.
inline bool normalizeReadbackPixels(std::vector<unsigned char>& rgba,int width,int height) {
    if(width<=0 || height<=0 || std::uint64_t(width)*height*4!=rgba.size())return false;
    for(size_t at=0;at+3<rgba.size();at+=4) {
        const unsigned alpha=rgba[at+3];if(alpha==0 || alpha==255)continue;
        for(int c=0;c<3;++c)rgba[at+c]=static_cast<unsigned char>(std::min(255u,(unsigned(rgba[at+c])*255u+alpha/2u)/alpha));
    }
    const size_t rowBytes=size_t(width)*4;std::vector<unsigned char> row(rowBytes);
    for(int y=0;y<height/2;++y) {
        auto* top=rgba.data()+rowBytes*size_t(y);auto* bottom=rgba.data()+rowBytes*size_t(height-1-y);
        std::memcpy(row.data(),top,rowBytes);std::memcpy(top,bottom,rowBytes);std::memcpy(bottom,row.data(),rowBytes);
    }
    return true;
}
}
