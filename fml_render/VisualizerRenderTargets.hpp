#pragma once
#include "../fml_core/CreativeFx.hpp"
#include "../fml_core/VisualMask.hpp"
#include "VisualizerCompoundCache.hpp"
#include <memory>
#include <string>

namespace fml {
// GPU-only targets. Can nest groups and layers; UI and codecs never own FBOs.
// All methods run on the thread with the active GL context. Destroy before it.
class VisualizerRenderTargets {
public:
    VisualizerRenderTargets();
    ~VisualizerRenderTargets();
    bool begin(int width,int height);
    bool end(int blendMode=0);
    bool endMask(const viz::LayerMask&,int x,int y,int width,int height);
    bool beginEffectMask(int x,int y,int width,int height,int viewportW,int viewportH);
    bool endEffectMask(const viz::LayerMask&);
    bool apply(const fx::CreativePass& effect,int x,int y,int width,int height,
               int viewportW,int viewportH);
    const std::string& error() const;
    bool capture(int x,int y,int width,int height,int viewportW,int viewportH);
    unsigned int capturedTexture() const;
    bool restoreCompound(const std::string& key,int width,int height);
    void storeCompound(const std::string& key,int width,int height);
    void clearCompounds();
    void enableCompounds(bool enabled);
    CompoundCacheStats compoundStats() const;
private:
    struct Impl;
    std::unique_ptr<Impl> m;
};
}
