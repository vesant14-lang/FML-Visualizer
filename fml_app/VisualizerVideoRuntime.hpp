#pragma once
#include "Visualizer.hpp"
#include "../fml_render/TimelineVideo.hpp"
#include "../fml_render/SharedTimelineVideoPool.hpp"
#include <map>
#include "VisualizerProxyCache.hpp"
namespace fml {
struct VisualizerEditor::VideoRuntime {
    ~VideoRuntime(){native.clear();} // Release file handles before the proxy cache removes owned files.
    struct Native {
        std::string source;
        double uploadedMs = -1, lastWallMs = 0, lastRequestMs=-1;
        double presentFrom=-1,presentTo=-1;
        uint64_t serviced=0;
    };
    std::map<int, Native> native;
    SharedTimelineVideoPool readers;
    VisualizerProxyCache proxies;
    VlcVideoBackend backend;
    std::filesystem::path root;
    std::string error;
};

}
