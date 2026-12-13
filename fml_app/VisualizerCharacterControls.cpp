#include "Visualizer.hpp"
#include "UiText.hpp"
#include <algorithm>
namespace fml {
double VisualizerEditor::characterBeatMs(const Layer& layer,float atMs) const {
    return layer.characterBpm>0 ? 60000./std::clamp(double(layer.characterBpm),20.,400.) : sourceBeatLengthMs(atMs);
}
void VisualizerEditor::drawCharacterTimingControls(Layer& layer) {
    if(ImGui::Checkbox(uiText("Character timing v2"),&layer.characterTimingV2)) markDirty();
    if(!layer.characterTimingV2) return;
    bool follow=layer.characterBpm<=0;
    if(ImGui::Checkbox(uiText("Follow document BPM"),&follow)) {layer.characterBpm=follow ? 0.f : 120.f;markDirty();}
    if(!follow && ImGui::SliderFloat(uiText("Character BPM"),&layer.characterBpm,20,400,"%.1f")) markDirty();
    if(ImGui::SliderFloat(uiText("Animation speed"),&layer.characterAnimationRate,.1f,3,"%.2fx")) markDirty();
    if(ImGui::Checkbox(uiText("Fit idle animation to beat cycle"),&layer.characterFitIdle)) markDirty();
    ImGui::TextWrapped("%s",uiText("Only idle/dance restarts on the beat. Singing keeps its own animation timing."));
}
}
