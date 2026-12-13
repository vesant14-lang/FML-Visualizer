#include "Visualizer.hpp"
#include "UiText.hpp"
#include <algorithm>
namespace fml {
bool VisualizerEditor::hasGameplayInRange(float fromMs,float toMs) const {
    for(const auto& layer:m_layers) {
        if(layer.type!=LayerType::Gameplay) continue;
        float from=fromMs,to=toMs;
        const Layer* current=&layer;bool visible=true;
        for(int depth=0;current && depth<16;++depth) {
            if(!current->visible || (current->channel>=0 && current->channel<int(m_channels.size()) && !m_channels[current->channel].enabled)) {visible=false;break;}
            from=std::max(from,current->startMs);to=std::min(to,current->endMs);
            if(from>=to) {visible=false;break;}
            if(current->parentGroupId<0) {current=nullptr;break;}
            const int index=layerIndexById(current->parentGroupId);
            if(index<0) {visible=false;break;}
            current=&m_layers[index];
        }
        if(visible && !current) return true;
    }
    return false;
}
std::string VisualizerEditor::exportSourceWarning(const VisualizerHost& host) const {
    for(const auto& l:m_layers)if(l.visible && l.transition.type && l.startMs<m_export.toMs && l.endMs>m_export.fromMs)
        if(const char* why=transitionError(l))return l.name+": "+uiText(why);
    for(const auto& layer:m_layers) if(layer.visible && (layer.mask.mode==1 || layer.mask.mode==2))
        if(const char* why=maskLinkError(layer.id,layer.mask.sourceId))return std::string(uiText("Invalid layer mask"))+": "+layer.name+" — "+uiText(why);
    if(hasGameplayInRange(m_export.fromMs,m_export.toMs) && !host.prepareGameplayExportFrame)
        return uiText("Gameplay export needs a synchronized offline source. Import a recorded gameplay video or hide that clip before exporting.");
    return {};
}
bool VisualizerEditor::prepareGameplayExport(VisualizerHost& host,float atMs,std::string& error) {
    if(!hasGameplayInRange(atMs,atMs+.01f)) return true;
    if(!host.prepareGameplayExportFrame) {error=exportSourceWarning(host);return false;}
    if(!host.prepareGameplayExportFrame(atMs,error)) {
        if(error.empty()) error=uiText("The gameplay source could not prepare the requested export frame.");
        return false;
    }
    if(!host.gameplayTexture || !host.gameplayTexture() || !host.gameplayTextureWidth ||
       host.gameplayTextureWidth()<=0 || !host.gameplayTextureHeight || host.gameplayTextureHeight()<=0) {
        error=uiText("The gameplay export frame has no valid texture.");return false;
    }
    return true;
}
}
