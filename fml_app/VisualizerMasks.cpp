#include "Visualizer.hpp"
#include "UiText.hpp"
#include "../fml_render/GlRenderer.hpp"
#include "../fml_core/VisualMaskProperties.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace fml {
bool VisualizerEditor::usesMaskAnimation() const {
    for(const auto& layer:m_layers) {
        for(int i=int(LayerProperty::MaskCenterX);i<=int(LayerProperty::MaskFeather);++i)
            if(!layer.tracks[i].keys.empty())return true;
        for(const auto& p:layer.parameterAudio)
            if(p.property>=int(LayerProperty::MaskCenterX) && p.property<=int(LayerProperty::MaskFeather))return true;
        for(const auto& p:layer.patternLinks)
            if(p.property>=int(LayerProperty::MaskCenterX) && p.property<=int(LayerProperty::MaskFeather))return true;
    }
    return false;
}
viz::LayerMask VisualizerEditor::evaluatedMask(const Layer& layer,float atMs) const {
    auto result=layer.mask;
    for(int i=0;i<7;++i) {
        const auto property=static_cast<LayerProperty>(int(LayerProperty::MaskCenterX)+i);
        const auto& spec=viz::maskProperties()[i];
        float value=sampleProperty(layer,property,atMs);
        if(!layer.patternLinks.empty())value+=patternModulation(layer.patternLinks,int(property),atMs);
        value=modulateParameter(layer.parameterAudio,int(property),value,atMs);
        result.*spec.member=viz::boundedMaskProperty(i,value,layer.mask.*spec.member);
    }
    return result;
}
const char* VisualizerEditor::maskLinkError(int targetId,int sourceId) const {
    const int target=layerIndexById(targetId),source=layerIndexById(sourceId);
    if(target<0 || source<0) return "Mask source is missing. Relink it or disable the mask.";
    if(targetId==sourceId) return "A layer cannot mask itself.";
    const auto visual=[](const Layer& l){return l.type!=LayerType::Audio && !l.audioGroup;};
    if(!visual(m_layers[target]) || !visual(m_layers[source])) return "Masks need visual layers, not audio layers.";
    const int parent=m_layers[target].parentGroupId;
    if(m_layers[source].parentGroupId!=parent) return "Mask and target must share the same parent. Move both together.";
    std::unordered_set<int> seen{targetId};int next=sourceId;
    for(int depth=0;depth<4;++depth) {
        if(!seen.insert(next).second)return "Circular mask links are not allowed.";
        const int i=layerIndexById(next);
        if(i<0)return "Mask source is missing. Relink it or disable the mask.";
        const auto& l=m_layers[i];
        if(!visual(l) || l.parentGroupId!=parent)return "Mask and target must share the same parent. Move both together.";
        if(l.mask.mode!=1 && l.mask.mode!=2)return nullptr;
        next=l.mask.sourceId;
    }
    return "A mask chain supports at most four source layers.";
}
bool VisualizerEditor::assignMaskSource(int targetId,int sourceId) {
    const int i=layerIndexById(targetId);if(i<0 || layerEditingLocked(targetId))return false;
    if(const char* why=maskLinkError(targetId,sourceId)){m_status=uiText(why);return false;}
    pushUndoSnapshot(uiText("Edit"));m_layers[i].mask.sourceId=sourceId;
    if(m_layers[i].mask.mode!=2)m_layers[i].mask.mode=1;
    markDirty();pushUndoSnapshot(uiText("Link mask source"));m_changedSinceSnapshot=false;return true;
}
void VisualizerEditor::endMaskCallback(const ImDrawList*,const ImDrawCmd* command) {
    auto* ctx=static_cast<PostCallbackContext*>(command->UserCallbackData);
    if(!ctx->isolated)return;
    if(!ctx->renderer->endVisualizerMask(ctx->mask,ctx->x,ctx->y,ctx->width,ctx->height) && ctx->failed)*ctx->failed=true;
    ctx->isolated=false;
}
void VisualizerEditor::composeMaskedLayer(VisualizerHost& host,ImDrawList* draw,int index,const ImVec2& origin,float fit,float atMs,
        std::vector<CanvasHit>* hits,CanvasSelection* selection,int outputWidth,int outputHeight) {
    const auto& owner=m_layers[index];const int id=owner.id;
    if((owner.mask.mode==1 || owner.mask.mode==2) && maskLinkError(id,owner.mask.sourceId))return;
    m_layerPostContexts.emplace_back();auto& color=m_layerPostContexts.back();
    configurePostContext(host,color,origin,fit,outputWidth,outputHeight);color.blendMode=int(owner.blend);
    draw->AddCallback(beginLayerPostCallback,&color);draw->AddCallback(ImDrawCallback_ResetRenderState,nullptr);
    struct RestoreRouting {
        VisualizerEditor& e;int parent,only,bypass,source;Layer& layer;BlendMode blend;
        ~RestoreRouting(){e.m_renderParent=parent;e.m_renderOnlyLayer=only;e.m_maskBypassId=bypass;e.m_maskSourceId=source;layer.blend=blend;}
    } restore{*this,m_renderParent,m_renderOnlyLayer,m_maskBypassId,m_maskSourceId,m_layers[index],owner.blend};
    // Root blend is applied only once, when the masked result joins its parent.
    m_layers[index].blend=BlendMode::Normal;m_renderOnlyLayer=id;m_maskBypassId=id;
    composeLayers(host,draw,origin,fit,atMs,hits,selection,outputWidth,outputHeight);
    m_layers[index].blend=restore.blend;
    m_layerPostContexts.emplace_back();auto& matte=m_layerPostContexts.back();
    configurePostContext(host,matte,origin,fit,outputWidth,outputHeight);matte.mask=evaluatedMask(owner,atMs);
    matte.mask.feather*=float(matte.width)/std::max(1,m_canvasWidth);
    draw->AddCallback(beginLayerPostCallback,&matte);draw->AddCallback(ImDrawCallback_ResetRenderState,nullptr);
    if(owner.mask.mode==1 || owner.mask.mode==2) {
        m_renderOnlyLayer=owner.mask.sourceId;m_maskSourceId=owner.mask.sourceId;m_maskBypassId=-1;
        composeLayers(host,draw,origin,fit,atMs,nullptr,nullptr,outputWidth,outputHeight);
    }
    draw->AddCallback(endMaskCallback,&matte);draw->AddCallback(ImDrawCallback_ResetRenderState,nullptr);
    draw->AddCallback(endLayerPostCallback,&color);draw->AddCallback(ImDrawCallback_ResetRenderState,nullptr);
}
void VisualizerEditor::drawMaskInspector(Layer& layer,float atMs) {
    ImGui::SeparatorText(uiText("Layer mask"));
    const auto label=[](const char* text){ImGui::TextWrapped("%s",uiText(text));ImGui::SetNextItemWidth(-1.f);};
    const auto control=[&](int i) {
        const auto& p=viz::maskProperties()[i];
        const auto property=static_cast<LayerProperty>(int(LayerProperty::MaskCenterX)+i);
        propertyDrag(layer,property,uiText(p.name),atMs,p.step,p.minimum,p.maximum,p.format);
    };
    bool changed=ImGui::Checkbox(uiText("Use only as a mask source"),&layer.maskOnly);
    ImGui::TextWrapped("%s",uiText("Mask-only keeps this layer available to masks without drawing it over the composition. It does not mute its audio."));
    const std::string labels[]={uiText("Disabled"),uiText("Layer transparency"),uiText("Layer luminance"),uiText("Ellipse"),uiText("Rectangle")};
    const char* names[]={labels[0].c_str(),labels[1].c_str(),labels[2].c_str(),labels[3].c_str(),labels[4].c_str()};
    label("Mask type");changed|=ImGui::Combo("##maskType",&layer.mask.mode,names,5);
    if(layer.mask.mode==1 || layer.mask.mode==2) {
        const int source=layerIndexById(layer.mask.sourceId);
        const std::string name=source>=0 ? m_layers[source].name : uiText("Choose mask layer...");
        label("Mask source layer");if(ImGui::BeginCombo("##maskSource",name.c_str())) {
            for(const auto& candidate:m_layers) {
                if(candidate.id==layer.id || candidate.type==LayerType::Audio || candidate.audioGroup || candidate.parentGroupId!=layer.parentGroupId)continue;
                ImGui::PushID(candidate.id);
                const char* why=maskLinkError(layer.id,candidate.id);ImGui::BeginDisabled(why!=nullptr);
                if(ImGui::Selectable(candidate.name.c_str(),layer.mask.sourceId==candidate.id))assignMaskSource(layer.id,candidate.id);
                ImGui::EndDisabled();if(why && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))ImGui::SetTooltip("%s",uiText(why));
                ImGui::PopID();
            }ImGui::EndCombo();
        }
        if(const char* why=maskLinkError(layer.id,layer.mask.sourceId))ImGui::TextWrapped("%s",uiText(why));
        ImGui::TextWrapped("%s",uiText("White reveals, black hides in luminance mode. Transparency mode uses alpha. Source transforms, keyframes and effects are included."));
    }
    if(layer.mask.mode>=3) {
        for(int i=0;i<5;++i)control(i);
    }
    if(layer.mask.mode) {
        changed|=ImGui::Checkbox(uiText("Invert mask"),&layer.mask.inverted);
        control(5);control(6);
        ImGui::TextWrapped("%s",uiText("Animate mask controls with their diamonds and the layer curve editor. Coordinates belong to the parent canvas; source-layer animation remains independent."));
    }
    if(changed)markDirty();
}
}
