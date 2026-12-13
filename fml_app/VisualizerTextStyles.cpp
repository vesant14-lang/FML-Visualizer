#include "Visualizer.hpp"
#include "UiText.hpp"
namespace fml {
bool VisualizerEditor::applyTextStyle(int layerId,int style) {
    const int index=layerIndexById(layerId);
    if(index<0 || style<0 || style>4) return false;
    auto& l=m_layers[index];
    if(l.type!=LayerType::Text || l.locked) return false;
    pushUndoSnapshot(uiText("Edit"));
    // Appearance only: never replace content, font, layout, deformation,
    // colour animation, effect stack, transforms or clip timing.
    l.textBold=0;l.textItalic=0;l.textBorderStyle=0;l.textBorderSize=1;
    l.textBorderQuality=1;l.textBorderColor={{.025f,.035f,.06f,1}};
    l.textShadow=false;l.textShadowX=0;l.textShadowY=3;l.textShadowBlur=4;
    l.textShadowColor={{0,0,0,.7f}};
    l.textGradientSet=false;l.textBoxSet=false;l.textBoxPadding=12;
    switch(style) {
    case 0: // Clean title.
        l.textShadow=true;l.textShadowBlur=2;l.textShadowY=2;break;
    case 1: // Legible subtitle over busy footage.
        l.textBorderStyle=2;l.textBorderSize=1.5f;l.textBoxSet=true;
        l.textBoxColor={{.015f,.02f,.035f,.78f}};l.textShadow=true;break;
    case 2: // Poster-like lettering without changing typeface or case.
        l.textBold=1.5f;l.textItalic=.12f;l.textBorderStyle=2;l.textBorderSize=3;
        l.textShadow=true;l.textShadowX=5;l.textShadowY=5;l.textShadowBlur=0;break;
    case 3: // Cool edge light, tint remains editable.
        l.textBorderStyle=2;l.textBorderSize=1;l.textBorderColor={{.25f,.65f,1,1}};
        l.textShadow=true;l.textShadowY=0;l.textShadowBlur=12;
        l.textShadowColor={{.2f,.45f,1,.85f}};
        l.textGradientSet=true;l.textGradientColor={{.35f,.65f,1,1}};break;
    case 4: // Label card.
        l.textBoxSet=true;l.textBoxColor={{.04f,.07f,.09f,.9f}};
        l.textBoxPadding=18;l.textBorderStyle=2;l.textBorderSize=.75f;break;
    }
    l.textSignature.clear();
    markDirty();pushUndoSnapshot(uiText("Apply text style"));m_changedSinceSnapshot=false;
    return true;
}
void VisualizerEditor::drawTextStyles(Layer& layer) {
    if(ImGui::BeginCombo(uiText("Quick text style"),uiText("Choose a style..."))) {
        const char* names[]={"Clean title","Lyric card","Poster lettering","Ice light","Label card"};
        for(int i=0;i<5;++i) if(ImGui::Selectable(uiText(names[i]))) applyTextStyle(layer.id,i);
        ImGui::EndCombo();
    }
    if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s",uiText("Changes appearance only. Keeps your text, font, animation, effects and timing. Undo restores the previous style."));
}
} // namespace fml
