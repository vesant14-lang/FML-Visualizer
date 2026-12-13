#pragma once
#include "../../third_party/imgui/imgui.h"
#include <string>
#include <vector>
namespace fml {
struct CompoundCacheDraw {
    std::string key;
    std::vector<ImDrawCmd> commands;
    int first=0,last=0,vertex=0,index=0;
    bool hit=false,ready=false;
};
}
