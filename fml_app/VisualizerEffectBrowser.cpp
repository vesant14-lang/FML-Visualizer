#include "Visualizer.hpp"
#include "UiText.hpp"
#include "../fml_render/GlRenderer.hpp"
#include "../fml_core/VisualEffectPlacement.hpp"
#include <algorithm>
#include <cstring>
#include <cmath>
#include <cctype>
namespace fml {
namespace { constexpr float kMinimumClipMs=1.0f; constexpr float kDefaultEffectMs=10000.0f; constexpr const char* kEffectPayload="FML_VIS_EFFECT";
std::string folded(std::string text) {for(auto& c:text) c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return text;}
}
void VisualizerEditor::requestEffectBrowser(bool master) {
    m_effectLibraryMaster=master;m_effectTabRequested=true;m_leftTabInitialized=true;
}
void VisualizerEditor::captureEffectPreviewCallback(const ImDrawList*,const ImDrawCmd* command) {
    auto* ctx=static_cast<PostCallbackContext*>(command->UserCallbackData);
    if(ctx && ctx->renderer && ctx->captureValid)
        *ctx->captureValid=ctx->renderer->captureVisualizerCanvas(ctx->x,ctx->y,ctx->width,ctx->height,ctx->viewportW,ctx->viewportH);
}
void VisualizerEditor::queueEffectPreviewCapture(VisualizerHost& host,ImDrawList* draw,const ImVec2& origin,float fit) {
    if(!host.renderer || !m_effectPreviewEnabled || !m_effectBrowserVisible) return;
    const bool content=std::any_of(m_layers.begin(),m_layers.end(),[&](const auto& l) {
        return l.type!=LayerType::Audio && !l.audioGroup && l.visible && m_playheadMs>=l.startMs && m_playheadMs<l.endMs;
    });
    if(!content) {m_effectPreviewSourceValid=false;return;}
    m_layerPostContexts.emplace_back();auto& ctx=m_layerPostContexts.back();
    configurePostContext(host,ctx,origin,fit,0,0);ctx.captureValid=&m_effectPreviewSourceValid;
    draw->AddCallback(captureEffectPreviewCallback,&ctx);
    draw->AddCallback(ImDrawCallback_ResetRenderState,nullptr);
}
void VisualizerEditor::drawEffectHoverPreview(VisualizerHost& host,EffectType type) {
    const auto& entry=fxOf(type);
    ImGui::BeginTooltip();ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+340);
    ImGui::TextDisabled("%s",uiText("Video effect preview"));
    ImGui::TextUnformatted(uiText(entry.name));
    if(entry.detail) ImGui::TextWrapped("%s",uiText(entry.detail));
    if(m_effectPreviewEnabled && host.renderer) {
        const float fit=std::min(320.f/std::max(1,m_canvasWidth),220.f/std::max(1,m_canvasHeight));
        const ImVec2 origin=ImGui::GetCursorScreenPos(),end(origin.x+m_canvasWidth*fit,origin.y+m_canvasHeight*fit);
        ImGui::Dummy({end.x-origin.x,end.y-origin.y});
        auto* draw=ImGui::GetWindowDrawList();draw->PushClipRect(origin,end,true);
        const auto texture=host.renderer->visualizerCanvasTexture();
        const bool actual=m_effectPreviewSourceValid && texture;
        if(actual) draw->AddImage(ImTextureRef(static_cast<ImTextureID>(texture)),origin,end,{0,1},{1,0});
        else {
            draw->AddRectFilledMultiColor(origin,end,IM_COL32(14,28,60,255),IM_COL32(40,175,190,255),
                IM_COL32(230,80,40,255),IM_COL32(65,28,115,255));
            const float h=end.y-origin.y,w=end.x-origin.x;
            draw->AddRectFilled({origin.x+w*.12f,origin.y+h*.28f},{origin.x+w*.36f,origin.y+h*.8f},IM_COL32(0,255,0,255),5);
            draw->AddCircleFilled({origin.x+w*.67f,origin.y+h*.48f},h*.22f,IM_COL32(255,255,235,255),48);
            for(int i=1;i<9;++i) draw->AddLine({origin.x+w*i/10,origin.y+h*.9f},{origin.x+w*i/10,origin.y+h*.75f},IM_COL32(245,245,255,255),2);
        }
        const Effect sample=hoverEffectSample(type);
        const float previewMs=m_effectHoverClock.sample(static_cast<int>(type),ImGui::GetFrameCount(),ImGui::GetTime());
        if(type!=EffectType::Camera3D) appendOrderedEffects(host,draw,origin,fit,previewMs,{sample},-1000,
            {m_canvasWidth*.5f,m_canvasHeight*.5f},0,0,nullptr,nullptr);
        draw->PopClipRect();
        if(type==EffectType::Camera3D) ImGui::TextWrapped("%s",uiText("3D Camera preview requires layers with depth."));
        ImGui::TextDisabled("%s",uiText(actual ? "Current frame - temporary preview" : "Test image - temporary preview"));
    }
    ImGui::TextWrapped("%s",uiText("Double-click to add. Drag onto a layer or MASTER."));
    ImGui::PopTextWrapPos();ImGui::EndTooltip();
}
void VisualizerEditor::drawEffectLibrary(VisualizerHost& host) {
    m_effectBrowserVisible=true;
    ImGui::TextUnformatted(uiText("EFFECT STUDIO"));
    ImGui::TextDisabled("%s",uiText("Explore, preview and add"));
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##effect-search",uiText("Search effects..."),m_effectSearch,sizeof(m_effectSearch));
    if(ImGui::SmallButton(uiText("Preview options"))) ImGui::OpenPopup("##effect-options");
    if(ImGui::BeginPopup("##effect-options")) {
        ImGui::Checkbox(uiText("Hover previews"),&m_effectPreviewEnabled);
        ImGui::Checkbox(uiText("Compact cards"),&m_effectCardsCompact);
        ImGui::EndPopup();
    }
    const bool hasLayer=m_selected>=0 && m_selected<int(m_layers.size()) && !m_layers[m_selected].audioGroup && m_layers[m_selected].type!=LayerType::Audio;
    if(!hasLayer) m_effectLibraryMaster=true;
    ImGui::SetNextItemWidth(-1);
    if(ImGui::BeginCombo("##insert-target",uiText(m_effectLibraryMaster ? "Target: MASTER" : "Target: selected layer"))) {
        if(ImGui::Selectable(uiText("MASTER / whole video"),m_effectLibraryMaster)) m_effectLibraryMaster=true;
        ImGui::BeginDisabled(!hasLayer);
        if(ImGui::Selectable(uiText("Selected layer"),!m_effectLibraryMaster)) m_effectLibraryMaster=false;
        ImGui::EndDisabled();ImGui::EndCombo();
    }

    if(ImGui::CollapsingHeader(uiText("Music-aware recipes"))) {
    const struct Recipe { const char* name; const char* detail; } recipes[] = {
        {"Soft reveal", "Blur plus a camera pull-back with editable keys."},
        {"Bass pulse", "Short 1.00 -> 1.03 -> 1.00 kick response."},
        {"Subtle beat flash", "A restrained flash driven by real song energy."},
        {"Film texture", "Grain, warm grade and vignette as three clips."},
        {"Kick accents", "Small shake and RGB separation on strong kicks."},
    };
    for (int recipe = 0;
         recipe < static_cast<int>(sizeof recipes / sizeof recipes[0]); ++recipe) {
        ImGui::PushID(recipe);
        if (ImGui::Button(uiText(recipes[recipe].name), ImVec2(-1.0f, 0.0f)))
            addEffectRecipe(recipe, host, insertAtMs());
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(recipes[recipe].detail));
        ImGui::PopID();
    }

    }
    const auto addCatalogEffect = [&](EffectType type) {
        if(hasLayer && !m_effectLibraryMaster && layerEditingLocked(m_layers[m_selected].id)) {
            m_status=uiText("Unlock the layer before adding an effect");return;
        }
        const bool master = m_effectLibraryMaster || !hasLayer ||
                            effectMasterOnly(type);
        const auto placement=viz::placeEffect(insertAtMs(),master ? 0.f : m_layers[m_selected].startMs,
            master ? float(m_durationMs) : m_layers[m_selected].endMs,float(m_durationMs),kDefaultEffectMs);
        if(!placement) {m_status=uiText("The target has no usable time inside the document.");return;}
        const float start=placement->start,end=placement->end;
        if (master) {
            m_selected = -1;
            m_selectedChannel = -1;
            m_selectedMarker = -1;
            m_masterTimelineExpanded = true;
            addEffectTo(m_masterEffects, type, start,end);
            if (effectMasterOnly(type) && !m_effectLibraryMaster)
                m_status = uiText("This post effect was placed on MASTER");
        } else {
            Layer& layer = m_layers[static_cast<std::size_t>(m_selected)];
            layer.timelineExpanded = true;
            addEffectTo(layer.effects, type,start,end);
        }
    };

    ImGui::SeparatorText(uiText("Effect clips"));
    if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s",uiText("Double-click to add. Drag onto a layer or MASTER."));
    // Del catalogo, no de una tabla propia. Tenerla aparte permitia que la
    // lista de efectos y sus categorias discreparan sin que nada fallara.
    const std::string search=folded(m_effectSearch);
    int shown=0;
    for (const char* category : fxCategories()) {
        bool categoryOpen=false,titled=false;
        for (const FxDescriptor& entry : fxCatalog()) {
            if (std::strcmp(entry.category, category) != 0) continue;
            if(!search.empty() && folded(std::string(uiText(entry.name))+" "+entry.name+" "+uiText(category)).find(search)==std::string::npos) continue;
            if (!titled) {
                ImGui::SetNextItemOpen(true,search.empty() ? ImGuiCond_Once : ImGuiCond_Always);
                categoryOpen=ImGui::CollapsingHeader(uiText(category));titled=true;
            }
            if(!categoryOpen) continue;
            ++shown;
            ImGui::PushID(static_cast<int>(entry.type));
            const ImVec2 at=ImGui::GetCursorScreenPos();
            const float width=std::max(80.f,ImGui::GetContentRegionAvail().x)-32,height=m_effectCardsCompact ? 34.f : 57.f;
            ImGui::InvisibleButton("##effect-card",{width,height});
            const bool doubleAdd=ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
            const bool hover=ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal);
            auto* draw=ImGui::GetWindowDrawList();
            draw->PushClipRect(at,{at.x+width,at.y+height},true);
            draw->AddRectFilled(at,{at.x+width,at.y+height},ImGui::IsItemHovered() ? IM_COL32(43,57,78,255) : IM_COL32(29,35,47,255),6);
            draw->AddRectFilled({at.x,at.y+5},{at.x+3,at.y+height-5},entry.laneColor,2);
            draw->AddText({at.x+12,at.y+8},IM_COL32(235,240,250,255),uiText(entry.name));
            if(!m_effectCardsCompact) draw->AddText({at.x+12,at.y+32},IM_COL32(150,166,192,255),
                uiText(effectMasterOnly(entry.type) ? "MASTER" : "Layer / group / MASTER"));
            draw->PopClipRect();
            if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
                const int payload = static_cast<int>(entry.type);
                ImGui::SetDragDropPayload(kEffectPayload, &payload, sizeof payload);
                ImGui::TextUnformatted(uiText(entry.name));
                if (entry.detail) ImGui::TextDisabled("%s", uiText(entry.detail));
                ImGui::EndDragDropSource();
            }
            if(doubleAdd) addCatalogEffect(entry.type);
            if(hover) drawEffectHoverPreview(host,entry.type);
            ImGui::SameLine(0,4);
            if(ImGui::Button("+",ImVec2(28,height))) addCatalogEffect(entry.type);
            if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s",uiText("Add to the chosen target"));
            ImGui::PopID();
        }
    }
    if(!shown) ImGui::TextDisabled("%s",uiText(search.empty() ? "Expand a category to see its effects" : "No matching effects"));
}
} // namespace fml
