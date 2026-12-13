#include "Visualizer.hpp"
#include "UiText.hpp"
#include <algorithm>
#include <cmath>
namespace fml {
namespace {
struct Recipe {const char* name;const char* description;int spectrum;};
constexpr Recipe recipes[]={
    {"Polar Signal","An orbital spectrum, cool glow and drifting particles.",1},
    {"Neon Current","Two mirrored waves with a pink-to-blue colour journey.",4},
    {"Sunset Session","Warm light, a calm background and precise spectrum bars.",0},
    {"Graphite Beat","A restrained ribbon, white highlights and fine film grain.",3},
    {"Prism Drift","An open neon arc with a slowly moving gradient.",2},
    {"Starfall","Floating particles above a minimal spectrum.",0}
};
}
bool VisualizerEditor::applyVideoPreset() {
    if(m_export.running || m_layers.size()>4090 || !std::isfinite(m_presetWizardSeconds) ||
       m_presetWizardStyle<0 || m_presetWizardStyle>=6) return false;
    // Flush a previous gesture, then commit this whole recipe as one undo step.
    pushUndoSnapshot(uiText("Edit"));
    const auto& recipe=recipes[m_presetWizardStyle];
    const float start=insertAtMs(),finish=start+std::clamp(m_presetWizardSeconds,1.f,3600.f)*1000;
    const float w=float(m_canvasWidth),h=float(m_canvasHeight);
    Layer group;group.id=m_nextId++;group.type=LayerType::Group;
    group.name=uiText(recipe.name);group.x=w*.5f;group.y=h*.5f;
    group.naturalWidth=w;group.naturalHeight=h;group.startMs=start;group.endMs=finish;
    group.fadeInMs=std::min(400.f,(finish-start)*.1f);
    group.fadeOutMs=std::min(800.f,(finish-start)*.1f);
    const int groupId=group.id;
    auto attach=[&](Layer& layer) {
        layer.parentGroupId=groupId;layer.startMs=start;layer.endMs=finish;
    };
    if(m_presetWizardBackground) {
        Layer background;background.id=m_nextId++;background.type=LayerType::Gradient;
        background.name=uiText("Preset background");background.x=w*.5f;background.y=h*.5f;
        background.color=m_presetWizardColorA;background.gradientColor=m_presetWizardColorB;
        for(int c=0;c<3;++c) {background.color[c]*=.1f;background.gradientColor[c]*=.06f;}
        background.gradientDriftHz=m_presetWizardStyle==4 ? .06f : .018f;
        background.gradientAngle=125;attach(background);m_layers.push_back(std::move(background));
    }
    addSpectrum(recipe.spectrum);
    auto& spectrum=m_layers.back();attach(spectrum);
    spectrum.color=m_presetWizardColorA;spectrum.spectrumPeakColor=m_presetWizardColorB;
    spectrum.spectrumGradient=true;spectrum.spectrumNoiseFloor=.015f;spectrum.spectrumSmoothing=.78f;
    spectrum.spectrumTimelineResponse=true;spectrum.spectrumGlow=2;
    if(m_presetWizardStyle==5) {spectrum.spectrumMinimum=.01f;spectrum.naturalHeight=h*.12f;spectrum.y=h*.85f;}
    if(m_presetWizardStyle==0 || m_presetWizardStyle==5) {
        auto particles=makeEffect(EffectType::BeatParticles,start,finish);
        particles.particleEngine=true;particles.particleContinuous=true;particles.particleLife=4;
        particles.particleDamping=.5f;particles.particleRadius=w*.3f;particles.particleSeed=137+m_presetWizardStyle;
        particles.audioBand=EffectAudioBand::Off;particles.params[0]=24;particles.params[1]=.18f;
        particles.params[2]=.45f;particles.params[3]=360;particles.params[4]=-.015f;
        particles.color=m_presetWizardColorB;particles.amount=.5f;group.effects.push_back(particles);
    }
    if(m_presetWizardTitle[0]) {
        addText();auto& title=m_layers.back();attach(title);
        title.text=m_presetWizardTitle;title.x=w*.5f;title.y=h*.42f;
        title.fontSize=h*.075f;title.textShadow=true;title.textShadowBlur=4;
        title.color={{.96f,.98f,1,1}};
    }
    auto bloom=makeEffect(EffectType::Bloom,start,finish);
    bloom.params[0]=.55f;bloom.params[1]=18;bloom.params[2]=.6f;
    bloom.params[4]=1;bloom.params[5]=0;group.effects.push_back(bloom);
    if(m_presetWizardAnimateColor) {
        auto wash=makeEffect(EffectType::ColourWash,start,finish);
        wash.amount=.35f;wash.animateColor=true;wash.color=m_presetWizardColorA;
        for(int c=0;c<3;++c) {
            wash.params[9+c]=m_presetWizardColorA[c];
            wash.keys.push_back({paramProperty(9+c),start,m_presetWizardColorA[c],1});
            wash.keys.push_back({paramProperty(9+c),start+(finish-start)*.5f,m_presetWizardColorB[c],1});
            wash.keys.push_back({paramProperty(9+c),finish,m_presetWizardColorA[c],1});
        }
        group.effects.push_back(wash);
    }
    if(m_presetWizardStyle==3) {
        auto grain=makeEffect(EffectType::Grain,start,finish);grain.amount=.045f;group.effects.push_back(grain);
    }
    m_layers.push_back(std::move(group));m_durationMs=std::max(m_durationMs,double(finish));
    m_orderedEffects=true;selectLayer(int(m_layers.size())-1);m_multiLayers.clear();
    markDirty();pushUndoSnapshot(uiText("Create video preset"));m_changedSinceSnapshot=false;
    m_status=uiText("Preset added as an editable group. Existing layers and audio were preserved.");
    return true;
}
void VisualizerEditor::drawPresetWizard() {
    const std::string title=std::string(uiText("Video preset wizard"))+"###viz-preset-wizard";
    if(m_presetWizardOpen && !ImGui::IsPopupOpen(title.c_str())) ImGui::OpenPopup(title.c_str());
    ImGui::SetNextWindowSize({600,0},ImGuiCond_Appearing);
    if(!ImGui::BeginPopupModal(title.c_str(),nullptr,ImGuiWindowFlags_AlwaysAutoResize)) return;
    if(!m_presetWizardOpen) {ImGui::CloseCurrentPopup();ImGui::EndPopup();return;}
    ImGui::Text("%s %d / 3",uiText("Step"),m_presetWizardStep+1);
    ImGui::TextWrapped("%s",uiText("Original FML compositions. Editable layers, not flattened videos."));
    ImGui::Separator();
    if(m_presetWizardStep==0) {
        for(int i=0;i<6;++i) {
            if(ImGui::Selectable(uiText(recipes[i].name),m_presetWizardStyle==i)) {
                m_presetWizardStyle=i;
                if(i==2) {m_presetWizardColorA={{1,.38f,.12f,1}};m_presetWizardColorB={{1,.12f,.45f,1}};}
                else if(i==3) {m_presetWizardColorA={{.85f,.9f,1,1}};m_presetWizardColorB={{1,1,1,1}};}
                else {m_presetWizardColorA={{1,.16f,.56f,1}};m_presetWizardColorB={{.12f,.6f,1,1}};}
            }
            ImGui::Indent();ImGui::TextWrapped("%s",uiText(recipes[i].description));ImGui::Unindent();
        }
    } else if(m_presetWizardStep==1) {
        ImGui::InputText(uiText("Title"),m_presetWizardTitle,sizeof(m_presetWizardTitle));
        ImGui::ColorEdit3(uiText("Primary colour"),m_presetWizardColorA.data());
        ImGui::ColorEdit3(uiText("Secondary colour"),m_presetWizardColorB.data());
        ImGui::Checkbox(uiText("Animate between these colours"),&m_presetWizardAnimateColor);
        ImGui::Checkbox(uiText("Include a generated background"),&m_presetWizardBackground);
        ImGui::TextWrapped("%s",uiText("Disable the background to overlay your current video. Colour animation uses ordinary editable keyframes."));
    } else {
        ImGui::Text("%s: %s",uiText("Style"),uiText(recipes[m_presetWizardStyle].name));
        ImGui::DragFloat(uiText("Duration (seconds)"),&m_presetWizardSeconds,1,1,3600,"%.1f");
        m_presetWizardSeconds=std::clamp(m_presetWizardSeconds,1.f,3600.f);
        ImGui::TextWrapped("%s",uiText("Inserted at the playhead as a new group. No audio is imported or replaced. Undo removes the entire preset."));
        ImGui::TextWrapped("%s",uiText("The spectrum reacts when this document has audio. Every element remains editable in Basic or Advanced mode."));
        if(!m_orderedEffects) ImGui::TextWrapped("%s",uiText("Groups require ordered rendering. This also changes how existing effect stacks are combined."));
    }
    ImGui::Separator();
    if(ImGui::Button(uiText("Cancel"))) {m_presetWizardOpen=false;ImGui::CloseCurrentPopup();}
    if(m_presetWizardStep>0) {ImGui::SameLine();if(ImGui::Button(uiText("Back"))) --m_presetWizardStep;}
    ImGui::SameLine();
    if(m_presetWizardStep<2) {if(ImGui::Button(uiText("Next"))) ++m_presetWizardStep;}
    else {
        ImGui::BeginDisabled(m_export.running || m_layers.size()>4090);
        if(ImGui::Button(uiText("Create editable composition")) && applyVideoPreset()) {
            m_presetWizardOpen=false;ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
    }
    ImGui::EndPopup();
}
}
