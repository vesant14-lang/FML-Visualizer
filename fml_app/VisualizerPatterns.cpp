#include "Visualizer.hpp"
#include "UiText.hpp"
#include "../fml_core/VisualPatternEditing.hpp"
#include "../fml_core/VisualPlaylistEditing.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <unordered_map>
#include <fstream>
#include "../../third_party/json.hpp"

namespace fml {
namespace {
void patternText(ImDrawList* draw, ImVec2 lo, ImVec2 hi, ImU32 color, const std::string& text) {
    if (hi.x <= lo.x || hi.y <= lo.y) return;
    draw->PushClipRect(lo,hi,true); draw->AddText(lo,color,text.c_str()); draw->PopClipRect();
}
bool patternName(const char* label, std::string& value) {
    char buffer[256]{}; std::snprintf(buffer,sizeof buffer,"%s",value.c_str());
    if (!ImGui::InputText(label,buffer,sizeof buffer)) return false;
    value=buffer; return true;
}
}

void VisualizerEditor::patternChanged(const char* label) {
    m_pendingLabel=label; markDirty();
}
void VisualizerEditor::editPatternEvents(PatternEdit action) {
    auto* p=m_patterns.pattern(m_selectedPattern); if(!p) return;
    if(m_patternSelectionOwner!=p->id) { m_patternEventSelection.clear(); m_patternSelectionOwner=p->id; }
    if(action==PatternEdit::All) {
        m_patternEventSelection.clear(); for(const auto& e:p->events) m_patternEventSelection.push_back(e.id); return;
    }
    if(action==PatternEdit::Copy) { m_patternEventClipboard=viz::copyPatternEvents(*p,m_patternEventSelection); return; }
    if(action==PatternEdit::Paste || action==PatternEdit::Duplicate) {
        auto clipboard=m_patternEventClipboard; double at=m_patternCursorMs; int lane=m_selectedPatternLane;
        if(action==PatternEdit::Duplicate) {
            clipboard=viz::copyPatternEvents(*p,m_patternEventSelection);
            const auto chosen=viz::selectedPatternEvents(*p,m_patternEventSelection);
            at=0; lane=static_cast<int>(p->lanes.size())-1;
            for(const auto& e:chosen) { at=std::max(at,e.atMs+std::max(1.0,e.durationMs)); lane=std::min(lane,e.lane); }
        }
        const auto pasted=viz::pastePatternEvents(m_patterns,p->id,clipboard,at,lane);
        if(pasted.empty()) { m_status="No cabe la seleccion: amplia el ciclo o elige otro tiempo/fila. No se pego parcialmente."; return; }
        m_patternEventSelection=pasted; m_selectedPatternEvent=pasted.front(); patternChanged("Pegar eventos"); return;
    }
    if(m_patternEventSelection.empty()) return;
    const std::unordered_set<int> selected(m_patternEventSelection.begin(),m_patternEventSelection.end());
    if(action==PatternEdit::Delete) {
        p->events.erase(std::remove_if(p->events.begin(),p->events.end(),[&](const auto& e){return selected.count(e.id)>0;}),p->events.end());
        m_patternEventSelection.clear(); m_selectedPatternEvent=-1; patternChanged("Quitar eventos");
    } else if(action==PatternEdit::Quantize) {
        if(viz::quantizePatternEvents(*p,m_patternEventSelection,p->lengthMs/m_patternGrid)) patternChanged("Cuantizar eventos");
    } else if(action==PatternEdit::Half || action==PatternEdit::Double) {
        if(viz::scalePatternEvents(*p,m_patternEventSelection,action==PatternEdit::Half ? .5 : 2)) patternChanged("Escalar eventos");
        else m_status="Los eventos escalados no caben en el ciclo. Amplia su duracion antes.";
    } else if(action==PatternEdit::Mute) {
        for(auto& e:p->events) if(selected.count(e.id)) e.velocity=0;
        patternChanged("Silenciar eventos");
    }
}
void VisualizerEditor::drawPatternEventActions() {
    const bool selected=m_patternSelectionOwner==m_selectedPattern && !m_patternEventSelection.empty(), pattern=m_patterns.pattern(m_selectedPattern)!=nullptr;
    if(ImGui::MenuItem("Seleccionar todos los eventos","Ctrl+A",false,pattern)) editPatternEvents(PatternEdit::All);
    if(ImGui::MenuItem("Copiar eventos","Ctrl+C",false,selected)) editPatternEvents(PatternEdit::Copy);
    if(ImGui::MenuItem("Pegar al cursor del piano roll","Ctrl+V",false,pattern && !m_patternEventClipboard.empty())) editPatternEvents(PatternEdit::Paste);
    if(ImGui::MenuItem("Duplicar eventos despues","Ctrl+D",false,selected)) editPatternEvents(PatternEdit::Duplicate);
    if(ImGui::MenuItem("Borrar eventos","Supr",false,selected)) editPatternEvents(PatternEdit::Delete);
    ImGui::Separator();
    if(ImGui::MenuItem("Ajustar eventos a rejilla","Ctrl+Q",false,selected)) editPatternEvents(PatternEdit::Quantize);
    if(ImGui::MenuItem("Comprimir tiempos a la mitad",nullptr,false,selected)) editPatternEvents(PatternEdit::Half);
    if(ImGui::MenuItem("Expandir tiempos al doble",nullptr,false,selected)) editPatternEvents(PatternEdit::Double);
    if(ImGui::MenuItem("Silenciar eventos (velocity 0)",nullptr,false,selected)) editPatternEvents(PatternEdit::Mute);
}
void VisualizerEditor::requestAdvancedView(bool enabled) {
    // Workspace selection must not wait for a modal that can be occluded by
    // source/recovery dialogs in an existing document. Explain inline instead.
    m_advancedView=enabled;
    // Al entrar, la lista de patterns a la vista: es el pincel de la playlist.
    if(enabled) m_patternsTabRequested=true;
    m_advancedIntroOpen=enabled && !m_advancedIntroSeen;
    m_status=enabled ? "Espacio avanzado: playlist, piano roll y curvas." : "Espacio basico: composicion y clips.";
    // Es una preferencia, no una edicion: no ensucia el documento -antes
    // cambiar de espacio dejaba el asterisco y un paso de deshacer que
    // devolvia el espacio anterior- y se recuerda para la proxima sesion.
    saveWorkspacePreference();
}

void VisualizerEditor::loadWorkspacePreference() {
    const auto path=workspacePreferencePath();
    if(m_storageRoot.empty()) return;
    std::ifstream input(path,std::ios::binary);
    if(!input) return;
    try {
        const auto root=nlohmann::json::parse(input);
        if(root.is_object()) m_advancedView=root.value("advanced",false);
    } catch(const std::exception&) {
        // Un fichero roto vale lo mismo que ninguno: basico.
        m_advancedView=false;
    }
}

void VisualizerEditor::saveWorkspacePreference() const {
    if(m_storageRoot.empty()) return;
    std::error_code ec;
    std::filesystem::create_directories(m_storageRoot,ec);
    std::ofstream output(workspacePreferencePath(),std::ios::binary|std::ios::trunc);
    if(!output) return;
    output<<nlohmann::json{{"advanced",m_advancedView}}.dump()<<'\n';
}
void VisualizerEditor::drawAdvancedIntro() {
    if(!m_advancedView || !m_advancedIntroOpen) return;
    ImGui::TextWrapped("Ya estas en Avanzado: playlist, piano roll y curvas. Tus clips siguen en la pestana Clips. Volver a Basico no borra ni desactiva tu trabajo.");
    if(ImGui::SmallButton("Entendido##advanced-intro")) { m_advancedIntroSeen=true; m_advancedIntroOpen=false; }
    ImGui::SameLine(); if(ImGui::SmallButton("Volver a Basico##advanced-intro")) requestAdvancedView(false);
    ImGui::Separator();
}

void VisualizerEditor::createPatternPreset(int preset, VisualizerHost& host) {
    const double beat=std::clamp(sourceBeatLengthMs(host.positionMs ? host.positionMs() : 0),100.0,4000.0);
    const char* names[]={"Custom","Kick","Pulse","Flash","Shake","Zoom hit","Beat accent"};
    preset=std::clamp(preset,0,6);
    // El nombre nace en el idioma de la interfaz; luego es un dato mas.
    m_selectedPattern=m_patterns.addPattern(uiText(names[preset]),beat*4);
    auto* p=m_patterns.pattern(m_selectedPattern);
    if (!p) { m_status="Limite de patterns alcanzado (1024)."; return; }
    p->group=preset==0 ? "Custom" : "Rhythm";
    const int lane=preset==2 ? 3 : preset==3 ? 4 : preset==4 ? 5 : preset==5 ? 6 : 0;
    m_selectedPatternLane=lane;
    if (preset) for (int step=0;step<4;++step)
        m_patterns.addEvent(p->id,beat*step,step==0 ? 1.0f : preset==6 ? 0.45f : 0.8f,beat*0.2,lane);
    if (m_patterns.tracks.empty()) m_selectedPatternTrack=m_patterns.addTrack();
    m_selectedPatternClip=-1; m_selectedPatternEvent=-1;
    patternChanged("Crear pattern");
}
void VisualizerEditor::placeSelectedPattern(double atMs) {
    if (!m_patterns.pattern(m_selectedPattern)) return;
    if (!m_patterns.track(m_selectedPatternTrack))
        m_selectedPatternTrack=m_patterns.tracks.empty() ? m_patterns.addTrack() : m_patterns.tracks.front().id;
    placePatternOnTrack(m_selectedPattern,m_selectedPatternTrack,atMs);
}

int VisualizerEditor::placePatternOnTrack(int patternId, int trackId, double atMs) {
    if (!m_patterns.pattern(patternId)) return -1;
    if (!m_patterns.track(trackId)) trackId=m_patterns.tracks.empty() ? m_patterns.addTrack() : m_patterns.tracks.front().id;
    if (trackId<0) return -1;
    const int clip=m_patterns.place(patternId,trackId,std::max(0.0,atMs));
    if (clip<0) { m_status=uiText("Could not place the pattern: instance limit reached."); return -1; }
    m_selectedPattern=patternId; m_selectedPatternTrack=trackId; m_selectedPatternClip=clip;
    m_playlistSelection={clip};
    patternChanged("Colocar instancia de pattern");
    return clip;
}

int VisualizerEditor::patternListeners(int patternId) const {
    int count=0;
    const auto scan=[&](const std::vector<Effect>& effects) {
        for (const auto& effect:effects) {
            if (effect.patternId==patternId) ++count;
            for (const auto& link:effect.patternLinks) if (link.patternId==patternId) ++count;
        }
    };
    scan(m_masterEffects);
    for (const auto& layer:m_layers) {
        scan(layer.effects);
        for (const auto& link:layer.patternLinks) if (link.patternId==patternId) ++count;
    }
    return count;
}

// LA LISTA DE PATTERNS. Es el pincel: el elegido es el que se coloca al
// hacer clic en la playlist, y arrastrarlo lo lleva a un track concreto.
void VisualizerEditor::drawPatternList(VisualizerHost& host) {
    if (ImGui::Button(uiText("+ New pattern"))) ImGui::OpenPopup("##pattern-presets");
    if (ImGui::BeginPopup("##pattern-presets")) {
        const char* names[]={"Vacio","Kick","Pulse","Flash","Shake","Zoom hit","Beat accent"};
        for (int i=0;i<7;++i) if (ImGui::MenuItem(names[i])) createPatternPreset(i,host);
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("MIDI...")) requestMidiImport(host);
    ImGui::SameLine();
    if (ImGui::SmallButton(uiText("From audio..."))) requestAudioGeneration();
    if (m_patterns.patterns.empty()) {
        ImGui::TextWrapped("%s",uiText("1. Create a pattern.  2. Paint its hits in the piano roll.  3. Click a playlist track to place it.  4. Bind an effect or a property to it."));
        return;
    }
    ImGui::TextDisabled("%s",uiText("Click: brush | Double-click: piano roll | Drag: onto a track"));
    ImGui::BeginChild("##pattern-list",ImVec2(0,std::max(80.0f,ImGui::GetContentRegionAvail().y-4)));
    int removePattern=-1;
    for (auto& p:m_patterns.patterns) {
        ImGui::PushID(p.id);
        float color[3]={p.color[0],p.color[1],p.color[2]};
        if (ImGui::ColorEdit3("##pattern-colour",color,ImGuiColorEditFlags_NoInputs|ImGuiColorEditFlags_NoLabel)) {
            p.color={{color[0],color[1],color[2],1}}; patternChanged("Color de pattern");
        }
        ImGui::SameLine();
        int instances=0;
        for (const auto& c:m_patterns.clips) if (c.patternId==p.id) ++instances;
        const int listeners=patternListeners(p.id);
        const bool chosen=p.id==m_selectedPattern;
        if (ImGui::Selectable(p.name.c_str(),chosen,ImGuiSelectableFlags_AllowDoubleClick)) {
            m_selectedPattern=p.id; m_selectedPatternEvent=-1;
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) m_advancedPane=0;
        }
        if (ImGui::BeginDragDropSource()) {
            const int payload=p.id;
            ImGui::SetDragDropPayload("FML_VIS_PATTERN",&payload,sizeof payload);
            ImGui::TextUnformatted(p.name.c_str());
            ImGui::TextDisabled("%s",uiText("Drop on a playlist track"));
            ImGui::EndDragDropSource();
        }
        if (ImGui::BeginPopupContextItem("##pattern-item-context")) {
            m_selectedPattern=p.id;
            if (ImGui::MenuItem(uiText("Place at playhead"))) placeSelectedPattern(host.positionMs ? host.positionMs() : 0);
            if (ImGui::MenuItem(uiText("Open in the piano roll"))) m_advancedPane=0;
            if (ImGui::MenuItem(uiText("Duplicar pattern en biblioteca"))) {
                const int copy=m_patterns.duplicatePattern(p.id);
                if (copy>=0) { m_selectedPattern=copy; patternChanged("Duplicar pattern"); }
            }
            if (ImGui::MenuItem(uiText("Bind to the selected effect"),nullptr,false,selectedEffect()!=nullptr)) {
                if (Effect* effect=selectedEffect()) { effect->patternId=p.id; effect->patternLane=-1; patternChanged("Vincular efecto a pattern"); }
            }
            ImGui::Separator();
            if (ImGui::MenuItem(uiText("Delete pattern and its instances"))) removePattern=p.id;
            ImGui::EndPopup();
        }
        char detail[160];
        std::snprintf(detail,sizeof detail,"%zu %s | %d %s | %d %s",p.events.size(),uiText("hits"),
                      instances,uiText("placed"),listeners,uiText("listening"));
        if (instances==0) ImGui::TextColored(ImVec4(1.0f,0.72f,0.3f,1.0f),"   %s",uiText("not on any track yet"));
        else ImGui::TextDisabled("   %s",detail);
        ImGui::PopID();
    }
    ImGui::EndChild();
    if (removePattern>=0) {
        m_patterns.clips.erase(std::remove_if(m_patterns.clips.begin(),m_patterns.clips.end(),
            [&](const viz::PatternClip& c){return c.patternId==removePattern;}),m_patterns.clips.end());
        m_patterns.patterns.erase(std::remove_if(m_patterns.patterns.begin(),m_patterns.patterns.end(),
            [&](const viz::Pattern& q){return q.id==removePattern;}),m_patterns.patterns.end());
        // Quien lo escuchaba se queda sin pattern, dicho, no en silencio.
        const auto unbind=[&](std::vector<Effect>& effects) {
            for (auto& effect:effects) {
                if (effect.patternId==removePattern) effect.patternId=-1;
                for (auto& link:effect.patternLinks) if (link.patternId==removePattern) link.patternId=-1;
            }
        };
        unbind(m_masterEffects);
        for (auto& layer:m_layers) { unbind(layer.effects); for (auto& link:layer.patternLinks) if (link.patternId==removePattern) link.patternId=-1; }
        if (m_selectedPattern==removePattern) m_selectedPattern=-1;
        m_playlistSelection.clear(); m_selectedPatternClip=-1;
        patternChanged("Quitar pattern");
    }
}

// Used by the top menu and playlist context menu. No second editing path.
void VisualizerEditor::drawPatternActions(VisualizerHost& host) {
    if(ImGui::BeginMenu("Eventos del piano roll")) { drawPatternEventActions(); ImGui::EndMenu(); }
    if (ImGui::MenuItem("Importar MIDI / Piano roll...")) requestMidiImport(host);
    if (ImGui::MenuItem("Generar patterns desde audio...")) requestAudioGeneration();
    if (ImGui::BeginMenu("Crear pattern")) {
        const char* names[]={"Vacio","Kick","Pulse","Flash","Shake","Zoom hit","Beat accent"};
        for (int i=0;i<7;++i) if (ImGui::MenuItem(names[i])) createPatternPreset(i,host);
        ImGui::EndMenu();
    }
    if (ImGui::MenuItem("Nuevo track")) { m_selectedPatternTrack=m_patterns.addTrack(); patternChanged("Crear track"); }
    if (ImGui::MenuItem("Colocar al cabezal",nullptr,false,m_patterns.pattern(m_selectedPattern)!=nullptr))
        placeSelectedPattern(host.positionMs ? host.positionMs() : 0);
    ImGui::Separator();
    auto* c=m_patterns.clip(m_selectedPatternClip);
    if (ImGui::MenuItem("Duplicar instancia enlazada",nullptr,false,c!=nullptr)) {
        m_selectedPatternClip=m_patterns.duplicateClip(c->id); patternChanged("Duplicar instancia");
    }
    c=m_patterns.clip(m_selectedPatternClip);
    if (ImGui::MenuItem("Hacer unico el pattern de esta instancia",nullptr,false,c!=nullptr)) {
        m_selectedPattern=m_patterns.makeUnique(c->id); m_selectedPatternEvent=-1; patternChanged("Hacer pattern unico");
    }
    if (ImGui::MenuItem("Duplicar pattern en biblioteca",nullptr,false,m_patterns.pattern(m_selectedPattern)!=nullptr)) {
        m_selectedPattern=m_patterns.duplicatePattern(m_selectedPattern); m_selectedPatternEvent=-1; patternChanged("Duplicar pattern");
    }
    if (ImGui::MenuItem("Quitar instancia (conservar pattern)",nullptr,false,m_patterns.clip(m_selectedPatternClip)!=nullptr)) {
        m_patterns.removeClip(m_selectedPatternClip); m_selectedPatternClip=-1; patternChanged("Quitar instancia");
    }
    if (ImGui::MenuItem("Vincular al efecto seleccionado",nullptr,false,
            selectedEffect()!=nullptr && m_patterns.pattern(m_selectedPattern)!=nullptr)) {
        selectedEffect()->patternId=m_selectedPattern; selectedEffect()->patternLane=m_selectedPatternLane; patternChanged("Vincular efecto a pattern");
    }
}

void VisualizerEditor::editPlaylist(PatternEdit action,double atMs) {
    if(action==PatternEdit::All) {m_playlistSelection.clear();for(const auto& c:m_patterns.clips) m_playlistSelection.push_back(c.id);return;}
    std::vector<viz::PatternClip> chosen;
    for(const auto& c:m_patterns.clips) if(std::find(m_playlistSelection.begin(),m_playlistSelection.end(),c.id)!=m_playlistSelection.end()) chosen.push_back(c);
    if(action==PatternEdit::Copy) {m_playlistClipboard=chosen;return;}
    if(action==PatternEdit::Paste || action==PatternEdit::Duplicate) {
        auto source=action==PatternEdit::Paste ? m_playlistClipboard : chosen;
        if(action==PatternEdit::Duplicate) {atMs=0;for(const auto& c:chosen) atMs=std::max(atMs,c.startMs+c.lengthMs);}
        const auto added=viz::pastePatternClips(m_patterns,source,atMs);
        if(added.empty()) {m_status="El bloque no cabe o sus patterns/tracks ya no existen. No se pego parcialmente.";return;}
        m_playlistSelection=added;m_selectedPatternClip=added.front();patternChanged("Pegar bloque de patterns");return;
    }
    if(action==PatternEdit::Delete) {
        for(const auto& c:chosen) m_patterns.removeClip(c.id);
        m_playlistSelection.clear();m_selectedPatternClip=-1;
        if(!chosen.empty()) patternChanged("Quitar bloque de patterns");
    }
    if(action==PatternEdit::Mute) {
        const bool silence=std::any_of(chosen.begin(),chosen.end(),[](const auto& c){return c.velocity>0;});
        for(const auto& c:chosen) m_patterns.clip(c.id)->velocity=silence ? 0.f : 1.f;
        if(!chosen.empty()) patternChanged("Activar / silenciar bloque");
    }
}
void VisualizerEditor::drawPlaylistActions(double atMs) {
    ImGui::TextDisabled("Bloque: %zu instancias",m_playlistSelection.size());
    const bool has=!m_playlistSelection.empty();
    if(ImGui::MenuItem("Seleccionar todas las instancias","Ctrl+A")) editPlaylist(PatternEdit::All,atMs);
    if(ImGui::MenuItem("Copiar bloque","Ctrl+C",false,has)) editPlaylist(PatternEdit::Copy,atMs);
    if(ImGui::MenuItem("Cortar bloque","Ctrl+X",false,has)) {editPlaylist(PatternEdit::Copy,atMs);editPlaylist(PatternEdit::Delete,atMs);}
    if(ImGui::MenuItem("Pegar bloque en cabezal","Ctrl+V",false,!m_playlistClipboard.empty())) editPlaylist(PatternEdit::Paste,atMs);
    if(ImGui::MenuItem("Duplicar bloque despues","Ctrl+D",false,has)) editPlaylist(PatternEdit::Duplicate,atMs);
    if(ImGui::MenuItem("Activar / silenciar bloque",nullptr,false,has)) editPlaylist(PatternEdit::Mute,atMs);
    if(ImGui::MenuItem("Quitar bloque (conservar biblioteca)","Supr",false,has)) editPlaylist(PatternEdit::Delete,atMs);
}

void VisualizerEditor::drawPatternPlaylist(VisualizerHost& host) {
    captureKeyboardArea(viz::VisualKeyArea::Patterns);
    ImGui::TextUnformatted("PLAYLIST");
    ImGui::SameLine();
    if (ImGui::SmallButton("+ Track")) { m_selectedPatternTrack=m_patterns.addTrack(); patternChanged("Crear track"); }
    ImGui::SameLine(); ImGui::Checkbox("Snap##pattern",&m_patternSnap);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(110); ImGui::SliderFloat("Zoom##patterns",&m_patternZoom,0.001f,24.0f,"%.3fx",ImGuiSliderFlags_Logarithmic);
    if(ImGui::IsItemHovered()) ImGui::SetTooltip("Ctrl + ruedita: zoom bajo el cursor. Puedes alejar mas que el largo del documento.");
    // EL PINCEL. El pattern elegido en la lista es el que se coloca con un
    // clic en un track; se dice aqui para que no haya que adivinarlo.
    const auto* selected=m_patterns.pattern(m_selectedPattern);
    ImGui::SetNextItemWidth(std::max(100.0f,std::min(220.0f,ImGui::GetContentRegionAvail().x-190)));
    if (ImGui::BeginCombo("##pattern-picker",selected ? selected->name.c_str() : uiText("Choose a pattern"))) {
        for (const auto& p : m_patterns.patterns) {
            ImGui::PushID(p.id);
            if (ImGui::Selectable(p.name.c_str(),p.id==m_selectedPattern)) { m_selectedPattern=p.id; m_selectedPatternEvent=-1; }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",uiText("The brush: click an empty spot of a track to place this pattern there."));
    ImGui::SameLine();
    ImGui::BeginDisabled(!selected);
    if (ImGui::Button(uiText("Place at playhead"))) placeSelectedPattern(host.positionMs ? host.positionMs() : 0);
    ImGui::EndDisabled();
    if (selected) ImGui::TextDisabled("%s",uiText("Click a track: place the brush | Drag a block: move | Right edge: length | Drag the background: select | Alt: no snap"));
    else ImGui::TextDisabled("%s",uiText("Choose a pattern in the Patterns tab (left) or above: it becomes the brush you paint with."));
    if (m_patterns.tracks.empty()) {
        ImGui::TextWrapped("%s",uiText("No tracks yet. Choose a pattern and click Place at playhead, or press + Track and click on it."));
        if (ImGui::Button(uiText("Start with Kick"))) { createPatternPreset(1,host); placeSelectedPattern(0); }
        return;
    }

    ImGui::BeginChild("##pattern-playlist",ImVec2(0,0),ImGuiChildFlags_Borders,ImGuiWindowFlags_HorizontalScrollbar);
    const ImVec2 origin=ImGui::GetCursorScreenPos();
    constexpr float label=135, row=45, ruler=24;
    const float scale=0.085f*m_patternZoom;
    double endMs=std::max(10000.0,m_durationMs);
    for (const auto& c : m_patterns.clips) endMs=std::max(endMs,c.startMs+c.lengthMs);
    const float width=std::max(ImGui::GetContentRegionAvail().x,label+static_cast<float>(endMs)*scale);
    const float height=ruler+row*static_cast<float>(m_patterns.tracks.size());
    ImGui::InvisibleButton("##pattern-grid",ImVec2(width,height),ImGuiButtonFlags_MouseButtonLeft|ImGuiButtonFlags_MouseButtonRight);
    const bool hovered=ImGui::IsItemHovered(); const auto& io=ImGui::GetIO();
    // Soltar un pattern arrastrado desde la lista: cae en el track y el
    // instante donde se suelta. Va pegado al boton de la rejilla, que es el
    // item al que se engancha el destino del arrastre.
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* dropped=ImGui::AcceptDragDropPayload("FML_VIS_PATTERN")) {
            const int patternId=*static_cast<const int*>(dropped->Data);
            const int dropRow=static_cast<int>(std::floor((io.MousePos.y-origin.y-ruler)/row));
            const int clampedRow=std::clamp(dropRow,0,std::max(0,static_cast<int>(m_patterns.tracks.size())-1));
            const int trackId=m_patterns.tracks.empty() ? -1 : m_patterns.tracks[clampedRow].id;
            double at=std::max(0.0,static_cast<double>((io.MousePos.x-origin.x-label)/scale));
            const double dropBeat=sourceBeatLengthMs(host.positionMs ? host.positionMs() : 0);
            const double dropGrid=std::max(1.0,dropBeat*0.25);
            if (m_patternSnap && !io.KeyAlt) at=std::round(at/dropGrid)*dropGrid;
            placePatternOnTrack(patternId,trackId,at);
        }
        ImGui::EndDragDropTarget();
    }
    if(hovered && io.KeyCtrl && io.MouseWheel!=0) {
        const float before=m_patternZoom;
        m_patternZoom=std::clamp(before*std::exp(io.MouseWheel*.12f),.001f,24.f);
        const float local=io.MousePos.x-ImGui::GetWindowPos().x;
        const float at=std::max(0.f,io.MousePos.x-origin.x-label)/scale;
        ImGui::SetScrollX(std::max(0.f,label+at*.085f*m_patternZoom-local));
    }
    auto* draw=ImGui::GetWindowDrawList();
    draw->AddRectFilled(origin,ImVec2(origin.x+width,origin.y+height),IM_COL32(19,23,30,255));
    const auto xTime=[&](float x){return std::max(0.0,static_cast<double>((x-origin.x-label)/scale));};
    const auto timeX=[&](double t){return origin.x+label+static_cast<float>(t)*scale;};
    const double beat=sourceBeatLengthMs(host.positionMs ? host.positionMs() : 0);
    const double grid=std::max(1.0,beat*0.25);
    const auto snap=[&](double t){return m_patternSnap && !io.KeyAlt ? std::round(t/grid)*grid : t;};
    const float left=ImGui::GetWindowPos().x, right=left+ImGui::GetWindowSize().x;
    const double lineStep=beat*std::max(1.0,std::ceil(22.0/(beat*scale)));
    for (double t=std::max(0.0,std::floor(xTime(left)/lineStep)*lineStep); timeX(t)<right; t+=lineStep) {
        draw->AddLine({timeX(t),origin.y},{timeX(t),origin.y+height},IM_COL32(50,58,69,255));
        char time[32]; std::snprintf(time,sizeof time,"%.1fs",t/1000);
        draw->AddText({timeX(t)+3,origin.y+3},IM_COL32(160,173,187,255),time);
    }
    const int mouseRow=static_cast<int>(std::floor((io.MousePos.y-origin.y-ruler)/row));
    for (int i=0;i<static_cast<int>(m_patterns.tracks.size());++i) {
        auto& track=m_patterns.tracks[i]; const float y=origin.y+ruler+row*i;
        draw->AddRectFilled({origin.x,y},{origin.x+label,y+row},track.id==m_selectedPatternTrack ? IM_COL32(50,73,84,255) : IM_COL32(29,34,43,255));
        patternText(draw,{origin.x+7,y+6},{origin.x+label-30,y+row},track.enabled ? IM_COL32(205,221,229,255) : IM_COL32(126,131,139,255),track.name);
        // La M de un mezclador: un clic silencia el track entero.
        const ImVec2 m0(origin.x+label-24,y+row*0.5f-9), m1(origin.x+label-6,y+row*0.5f+9);
        const bool overMute=hovered && io.MousePos.x>=m0.x && io.MousePos.x<=m1.x && io.MousePos.y>=m0.y && io.MousePos.y<=m1.y;
        draw->AddRectFilled(m0,m1,track.enabled ? IM_COL32(47,58,70,255) : IM_COL32(196,88,74,255),3);
        draw->AddText({m0.x+5,m0.y+2},IM_COL32(230,236,240,255),"M");
        if (overMute) {
            ImGui::SetTooltip("%s",uiText(track.enabled ? "Mute this track" : "Unmute this track"));
            if (ImGui::IsMouseClicked(0)) { track.enabled=!track.enabled; patternChanged("Activar track"); }
        }
        draw->AddLine({origin.x,y+row},{origin.x+width,y+row},IM_COL32(57,64,74,255));
    }
    m_playlistSelection.erase(std::remove_if(m_playlistSelection.begin(),m_playlistSelection.end(),[&](int id){return !m_patterns.clip(id);}),m_playlistSelection.end());
    const auto isSelected=[&](int id){return std::find(m_playlistSelection.begin(),m_playlistSelection.end(),id)!=m_playlistSelection.end();};
    if(m_playlistSelection.empty() && m_patterns.clip(m_selectedPatternClip)) m_playlistSelection={m_selectedPatternClip};
    bool onClip=false;
    for (const auto& c : m_patterns.clips) {
        const auto* p=m_patterns.pattern(c.patternId); if (!p) continue;
        const auto it=std::find_if(m_patterns.tracks.begin(),m_patterns.tracks.end(),[&](const auto& t){return t.id==c.trackId;});
        if (it==m_patterns.tracks.end()) continue;
        const float y=origin.y+ruler+row*static_cast<float>(it-m_patterns.tracks.begin())+4;
        const ImVec2 a(timeX(c.startMs),y), b(timeX(c.startMs+c.lengthMs),y+row-8);
        if (b.x<left || a.x>right) continue;
        ImVec4 color(p->color[0],p->color[1],p->color[2],it->enabled ? 0.6f : 0.17f);
        draw->AddRectFilled(a,b,ImGui::ColorConvertFloat4ToU32(color),4);
        draw->AddRect(a,b,isSelected(c.id) ? IM_COL32(249,208,108,255) : IM_COL32(112,131,149,255),4,0,1.5f);
        draw->PushClipRect(a,b,true);
        patternText(draw,{a.x+5,a.y+2},{b.x-4,b.y},IM_COL32(240,244,246,255),p->name);
        const double cycle=p->lengthMs*c.timeScale;
        const int first=std::max(0,static_cast<int>(std::floor((xTime(left)-c.startMs)/cycle)));
        const int last=c.loop ? std::min(first+2000,static_cast<int>(std::ceil(std::min(c.lengthMs,xTime(right)-c.startMs)/cycle))) : 1;
        int points=0;
        for (int repeat=c.loop ? first : 0;repeat<last && points<4000;++repeat) for (const auto& e : p->events) {
            const double offset=repeat*cycle+e.atMs*c.timeScale;
            if (offset>=c.lengthMs || e.velocity<=0) continue;
            const float x=timeX(c.startMs+offset); if (x<left || x>right) continue;
            draw->AddLine({x,b.y-2},{x,b.y-3-e.velocity*13},IM_COL32(242,251,255,240),1.5f); ++points;
        }
        draw->PopClipRect();
        if (hovered && io.MousePos.x>=a.x && io.MousePos.x<=b.x && io.MousePos.y>=a.y && io.MousePos.y<=b.y) {
            onClip=true;
            ImGui::SetTooltip("%s\n%.3f - %.3f s | %.2fx | %zu eventos\nArrastra para mover; borde derecho para duracion. Doble clic: editar pattern.",p->name.c_str(),c.startMs/1000,(c.startMs+c.lengthMs)/1000,c.timeScale,p->events.size());
            if (ImGui::IsMouseClicked(0) || ImGui::IsMouseClicked(1)) {
                m_selectedPatternClip=c.id; m_selectedPattern=p->id; m_selectedPatternTrack=c.trackId; m_selectedPatternEvent=-1;
                if(io.KeyCtrl && ImGui::IsMouseClicked(0)) {
                    if(isSelected(c.id)) m_playlistSelection.erase(std::remove(m_playlistSelection.begin(),m_playlistSelection.end(),c.id),m_playlistSelection.end());
                    else m_playlistSelection.push_back(c.id);
                } else if(!isSelected(c.id)) m_playlistSelection={c.id};
            }
            if (ImGui::IsMouseClicked(0) && !io.KeyCtrl) {
                m_patternDrag={c.id,io.MousePos.x,c.startMs,c.lengthMs,io.MousePos.x>b.x-8};
                m_playlistBefore.clear();for(const auto& item:m_patterns.clips) if(isSelected(item.id)) m_playlistBefore.push_back(item);
                m_playlistDragRow=mouseRow;
            }
            if (ImGui::IsMouseDoubleClicked(0)) { m_advancedPane=0; m_patternDrag={}; }
        }
    }
    if (hovered && !onClip && mouseRow>=0 && mouseRow<static_cast<int>(m_patterns.tracks.size())) {
        if ((ImGui::IsMouseClicked(0) || ImGui::IsMouseClicked(1)) && io.MousePos.x<origin.x+label-30) m_selectedPatternTrack=m_patterns.tracks[mouseRow].id;
        if (io.MousePos.x>=origin.x+label && ImGui::IsMouseClicked(0)) {
            // Un clic en el hueco COLOCA el pincel (como el lapiz de FL); si el
            // raton se arrastra, es un recuadro de seleccion. Se decide al
            // soltar, mas abajo, por lo que se haya movido.
            m_selectedPatternTrack=m_patterns.tracks[mouseRow].id;
            m_playlistBox=true;m_playlistBoxStart=io.MousePos;m_playlistBoxBefore=(io.KeyCtrl || io.KeyShift) ? m_playlistSelection : std::vector<int>{};
        }
    }

    if (hovered && ImGui::IsMouseClicked(0) && io.MousePos.y<origin.y+ruler && host.seek) host.seek(xTime(io.MousePos.x));
    if (m_patternDrag.id>=0 && ImGui::IsMouseDragging(0)) if (auto* c=m_patterns.clip(m_patternDrag.id)) {
        const double delta=(io.MousePos.x-m_patternDrag.mouseX)/scale;
        if (m_patternDrag.resize) c->lengthMs=std::clamp(snap(m_patternDrag.lengthMs+delta),1.0,viz::PatternProject::maxTimeMs-c->startMs);
        else {
            if(viz::movePatternClips(m_patterns,m_playlistBefore,snap(m_patternDrag.startMs+delta)-m_patternDrag.startMs,mouseRow-m_playlistDragRow))
                patternChanged("Mover bloque de patterns");
        }
        if(m_patternDrag.resize) patternChanged("Duracion de instancia");
    }
    if(m_playlistBox) {
        const ImVec2 a(std::min(m_playlistBoxStart.x,io.MousePos.x),std::min(m_playlistBoxStart.y,io.MousePos.y));
        const ImVec2 b(std::max(m_playlistBoxStart.x,io.MousePos.x),std::max(m_playlistBoxStart.y,io.MousePos.y));
        draw->AddRectFilled(a,b,IM_COL32(95,190,225,35));draw->AddRect(a,b,IM_COL32(100,210,240,220));
        m_playlistSelection=m_playlistBoxBefore;
        if(std::hypot(b.x-a.x,b.y-a.y)>3) for(const auto& c:m_patterns.clips) {
            const int r=viz::patternTrackRow(m_patterns,c.trackId);if(r<0) continue;
            const float y=origin.y+ruler+row*r;
            if(timeX(c.startMs)<=b.x && timeX(c.startMs+c.lengthMs)>=a.x && y<=b.y && y+row>=a.y && !isSelected(c.id)) m_playlistSelection.push_back(c.id);
        }
        if(!ImGui::IsMouseDown(0)) {
            m_playlistBox=false;m_selectedPatternClip=m_playlistSelection.empty() ? -1 : m_playlistSelection.front();
            // Sin arrastre fue un clic: se coloca el pincel donde se pulso.
            if(std::hypot(b.x-a.x,b.y-a.y)<=3) {
                const int pressRow=static_cast<int>(std::floor((m_playlistBoxStart.y-origin.y-ruler)/row));
                if(m_patterns.pattern(m_selectedPattern) && pressRow>=0 && pressRow<static_cast<int>(m_patterns.tracks.size()))
                    placePatternOnTrack(m_selectedPattern,m_patterns.tracks[pressRow].id,snap(xTime(m_playlistBoxStart.x)));
                else if(!m_patterns.pattern(m_selectedPattern))
                    m_status=uiText("Choose a pattern first: it is the brush you place with a click.");
            }
        }
    }
    if (!ImGui::IsMouseDown(0)) m_patternDrag={};
    if (hovered && ImGui::IsMouseClicked(1)) ImGui::OpenPopup("##pattern-context");
    if (ImGui::BeginPopup("##pattern-context")) { drawPlaylistActions(host.positionMs ? host.positionMs() : 0);ImGui::Separator();drawPatternActions(host); ImGui::EndPopup(); }
    if(m_keyboardArea==viz::VisualKeyArea::Patterns && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !io.WantTextInput &&
       !ImGui::IsAnyItemActive() && !ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId)) {
        const double at=host.positionMs ? host.positionMs() : 0;
        if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_A,false)) editPlaylist(PatternEdit::All,at);
        if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C,false)) editPlaylist(PatternEdit::Copy,at);
        if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V,false)) editPlaylist(PatternEdit::Paste,at);
        if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D,false)) editPlaylist(PatternEdit::Duplicate,at);
        if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_X,false)) {editPlaylist(PatternEdit::Copy,at);editPlaylist(PatternEdit::Delete,at);}
        if(ImGui::IsKeyPressed(ImGuiKey_Delete,false)) editPlaylist(PatternEdit::Delete,at);
        if(ImGui::IsKeyPressed(ImGuiKey_Escape,false)) {m_playlistSelection.clear();m_selectedPatternClip=-1;}
    }
    const float playX=timeX(host.positionMs ? host.positionMs() : 0);
    draw->AddLine({playX,origin.y},{playX,origin.y+height},IM_COL32(255,94,114,255),2);
    ImGui::EndChild();
}

void VisualizerEditor::drawPatternEditor(VisualizerHost& host) {
    captureKeyboardArea(viz::VisualKeyArea::PatternRoll);
    if(ImGui::Button("Configuracion...")) ImGui::OpenPopup("##pattern-settings");
    if(ImGui::BeginPopup("##pattern-settings")) {
      ImGui::PushItemWidth(200);
      if (auto* track=m_patterns.track(m_selectedPatternTrack)) {
        if (patternName("Track",track->name)) patternChanged("Renombrar track");
        if (ImGui::Checkbox("Track activo",&track->enabled)) patternChanged("Activar track");
      }
      if (auto* c=m_patterns.clip(m_selectedPatternClip)) {
        if (ImGui::TreeNode("Instancia / tiempo")) {
            double seconds=c->startMs/1000;
            if (ImGui::InputDouble("Inicio (s)",&seconds,0.01,1,"%.3f")) { if (std::isfinite(seconds)) c->startMs=std::clamp(seconds*1000,0.0,viz::PatternProject::maxTimeMs-c->lengthMs); patternChanged("Inicio de instancia"); }
            seconds=c->lengthMs/1000;
            if (ImGui::InputDouble("Duracion (s)",&seconds,0.01,1,"%.3f")) { if (std::isfinite(seconds)) c->lengthMs=std::clamp(seconds*1000,1.0,viz::PatternProject::maxTimeMs-c->startMs); patternChanged("Duracion de instancia"); }
            if (ImGui::InputDouble("Escala de tiempo",&c->timeScale,0.1,1,"%.3fx")) { c->timeScale=std::clamp(std::isfinite(c->timeScale) ? c->timeScale : 1,0.01,100.0); patternChanged("Escalar instancia"); }
            if (ImGui::SliderFloat("Intensidad de instancia",&c->velocity,0,1)) patternChanged("Intensidad de instancia");
            if (ImGui::Checkbox("Repetir pattern",&c->loop)) patternChanged("Repeticion de instancia");
            ImGui::TreePop();
        }
      }
      ImGui::PopItemWidth(); ImGui::EndPopup();
    }
    ImGui::SameLine();
    if(ImGui::Button("Editar eventos...")) ImGui::OpenPopup("##pattern-event-actions");
    if(ImGui::BeginPopup("##pattern-event-actions")) { drawPatternEventActions(); ImGui::EndPopup(); }
    ImGui::SameLine(); ImGui::TextDisabled("(?)");
    if(ImGui::IsItemHovered()) ImGui::SetTooltip("Ctrl+clic suma/quita; Shift+arrastra selecciona una region.\nCtrl+rueda amplifica, Shift+rueda desplaza. Alt omite el snap.\nEventos visuales, no instrumentos de audio.");
    auto* p=m_patterns.pattern(m_selectedPattern);
    if (!p) { ImGui::TextWrapped("Selecciona o crea un pattern en la playlist. Los eventos no producen audio: controlan efectos."); return; }
    if(m_patternSelectionOwner!=p->id) {
        m_patternSelectionOwner=p->id; m_patternEventSelection.clear(); m_patternRollStartMs=0; m_patternRollZoom=1;
        m_patternEventDrag={}; m_patternDragEvents.clear(); m_patternMarquee=false;
    }
    if(m_patternEventSelection.empty() && viz::PatternProject::find(p->events,m_selectedPatternEvent))
        m_patternEventSelection={m_selectedPatternEvent};
    ImGui::SetNextItemWidth(-1);
    if (patternName("##pattern-name",p->name)) patternChanged("Renombrar pattern");
    if(ImGui::Button("Ciclo / propiedades...")) ImGui::OpenPopup("##pattern-properties");
    if(ImGui::BeginPopup("##pattern-properties")) {
        ImGui::PushItemWidth(200);
        if (patternName("Grupo",p->group)) patternChanged("Grupo de pattern");
        if (ImGui::ColorEdit3("Color",p->color.data())) patternChanged("Color de pattern");
        double length=p->lengthMs/1000;
        if (ImGui::InputDouble("Ciclo (s)",&length,0.1,1,"%.3f")) {
            double minimum=1;
            for (const auto& e : p->events) minimum=std::max(minimum,e.atMs+std::max(.001,e.durationMs));
            minimum=std::min(minimum,viz::PatternProject::maxTimeMs);
            if (std::isfinite(length)) p->lengthMs=std::clamp(length*1000,minimum,viz::PatternProject::maxTimeMs);
            patternChanged("Duracion de pattern");
        }
        ImGui::TextWrapped("Editar aqui cambia todas las instancias enlazadas. Usa Hacer unico para variar solo una.");
        ImGui::PopItemWidth(); ImGui::EndPopup();
    }
    ImGui::SameLine();
    if(ImGui::Button("Tiempo exacto...")) ImGui::OpenPopup("##pattern-navigation");
    if(ImGui::BeginPopup("##pattern-navigation")) {
        ImGui::PushItemWidth(160);
        double viewSeconds=m_patternRollStartMs/1000;
        if(ImGui::InputDouble("Inicio visible (s)",&viewSeconds,.1,1,"%.3f") && std::isfinite(viewSeconds)) m_patternRollStartMs=viewSeconds*1000;
        double cursor=m_patternCursorMs/1000;
        if(ImGui::InputDouble("Cursor para pegar (s)",&cursor,.01,.1,"%.3f") && std::isfinite(cursor))
            m_patternCursorMs=std::clamp(cursor*1000,0.0,std::nextafter(p->lengthMs,0.0));
        ImGui::PopItemWidth(); ImGui::EndPopup();
    }
    ImGui::SetNextItemWidth(65);
    if(ImGui::BeginCombo("Rejilla",std::to_string(m_patternGrid).c_str())) {
        for(int division:{8,16,32,64})
            if(ImGui::Selectable(std::to_string(division).c_str(),m_patternGrid==division)) m_patternGrid=division;
        ImGui::EndCombo();
    }
    if(ImGui::GetContentRegionAvail().x>460) ImGui::SameLine();
    ImGui::SetNextItemWidth(110); ImGui::SliderFloat("Zoom",&m_patternRollZoom,1,128,"%.1fx",ImGuiSliderFlags_Logarithmic);
    ImGui::SameLine(); if(ImGui::Button("Ver ciclo")) { m_patternRollZoom=1; m_patternRollStartMs=0; }
    const float rollHeight=std::clamp(ImGui::GetContentRegionAvail().y-32,150.0f,300.0f);
    ImGui::BeginChild("##pattern-roll",ImVec2(0,rollHeight),ImGuiChildFlags_Borders);
    const float width=std::max(180.0f,ImGui::GetContentRegionAvail().x);
    constexpr float namesWidth=72, rowHeight=26;
    const float gridWidth=std::max(1.0f,width-namesWidth);
    const ImVec2 rollAt=ImGui::GetCursorScreenPos(), origin(rollAt.x,rollAt.y+22);
    const ImVec2 size(width,22+rowHeight*static_cast<float>(p->lanes.size()));
    ImGui::InvisibleButton("##pattern-event-grid",size,ImGuiButtonFlags_MouseButtonLeft|ImGuiButtonFlags_MouseButtonRight);
    const bool hovered=ImGui::IsItemHovered(); auto* draw=ImGui::GetWindowDrawList();
    const double step=p->lengthMs/m_patternGrid;
    const auto& io=ImGui::GetIO();
    if(hovered && io.KeyCtrl && io.MouseWheel!=0) {
        ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
        const double ratio=std::clamp((io.MousePos.x-origin.x-namesWidth)/gridWidth,0.0f,1.0f);
        const double anchor=m_patternRollStartMs+p->lengthMs/m_patternRollZoom*ratio;
        m_patternRollZoom=std::clamp(m_patternRollZoom*std::pow(1.25f,io.MouseWheel),1.0f,128.0f);
        m_patternRollStartMs=anchor-p->lengthMs/m_patternRollZoom*ratio;
    }
    const double viewSpan=p->lengthMs/m_patternRollZoom;
    if(hovered && !io.KeyCtrl && (io.KeyShift || io.MouseWheelH!=0)) {
        ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
        m_patternRollStartMs-=(io.MouseWheelH!=0 ? io.MouseWheelH : io.MouseWheel)*viewSpan*.12;
    }
    m_patternRollStartMs=std::clamp(m_patternRollStartMs,0.0,std::max(0.0,p->lengthMs-viewSpan));
    const double pointerMs=std::clamp(m_patternRollStartMs+(io.MousePos.x-origin.x-namesWidth)/gridWidth*viewSpan,
        0.0,std::nextafter(p->lengthMs,0.0));
    const int pickedLane=std::clamp(static_cast<int>((io.MousePos.y-origin.y)/rowHeight),0,static_cast<int>(p->lanes.size())-1);
    const auto eventX=[&](double at){return origin.x+namesWidth+static_cast<float>((at-m_patternRollStartMs)/viewSpan)*gridWidth;};
    const auto snap=[&](double at){return m_patternSnap && !io.KeyAlt ? std::round(at/step)*step : at;};
    std::vector<int> pickedEvents;
    for(int tick=0;tick<=8;++tick) {
        const double ms=m_patternRollStartMs+viewSpan*tick/8;
        char label[48]; std::snprintf(label,sizeof label,"%.3fs",ms/1000);
        patternText(draw,{eventX(ms),rollAt.y+3},{std::min(origin.x+width,eventX(ms)+72),origin.y},IM_COL32(190,200,210,255),label);
    }
    const ImVec2 clipMin=ImGui::GetWindowPos(),clipMax(clipMin.x+ImGui::GetWindowSize().x,clipMin.y+ImGui::GetWindowSize().y);
    for (int lane=0;lane<static_cast<int>(p->lanes.size());++lane) {
        const float y=origin.y+lane*rowHeight;
        if(y+rowHeight<clipMin.y || y>clipMax.y) continue;
        draw->AddRectFilled({origin.x,y},{origin.x+width,y+rowHeight},lane%2 ? IM_COL32(30,37,47,255) : IM_COL32(24,30,39,255));
        draw->AddRectFilled({origin.x,y},{origin.x+namesWidth,y+rowHeight},lane==m_selectedPatternLane ? IM_COL32(54,80,91,255) : IM_COL32(42,49,60,255));
        patternText(draw,{origin.x+4,y+5},{origin.x+namesWidth-3,y+rowHeight},IM_COL32(211,229,236,255),p->lanes[lane]);
        for (int cell=0;cell<=m_patternGrid;++cell) if(cell*step>=m_patternRollStartMs && cell*step<=m_patternRollStartMs+viewSpan)
            draw->AddLine({eventX(cell*step),y},{eventX(cell*step),y+rowHeight},cell%4 ? IM_COL32(49,57,69,255) : IM_COL32(78,86,99,255));
    }
    const std::unordered_set<int> selectedEvents(m_patternEventSelection.begin(),m_patternEventSelection.end());
    std::unordered_set<std::uint64_t> paintedBins;
    int painted=0,aggregated=0;
    draw->PushClipRect({origin.x+namesWidth,origin.y},{origin.x+width,origin.y+size.y},true);
    for (const auto& e : p->events) {
        if(e.atMs>m_patternRollStartMs+viewSpan) break;
        if(e.atMs+e.durationMs<m_patternRollStartMs) continue;
        const float y=origin.y+e.lane*rowHeight;
        if(y+rowHeight<clipMin.y || y>clipMax.y) continue;
        const ImVec2 a(std::max(origin.x+namesWidth,eventX(e.atMs)),y+3), b(std::min(origin.x+width,std::max(eventX(e.atMs+e.durationMs),eventX(e.atMs)+5)),y+rowHeight-3);
        const auto left=static_cast<std::uint64_t>(std::max(0.0f,a.x-origin.x-namesWidth)/2);
        const auto right=static_cast<std::uint64_t>(std::max(0.0f,b.x-origin.x-namesWidth)/2);
        const std::uint64_t bin=(static_cast<std::uint64_t>(e.lane)<<48)|(left<<24)|right;
        if(painted<1000 && (paintedBins.insert(bin).second || selectedEvents.count(e.id))) {
            draw->AddRectFilled(a,b,selectedEvents.count(e.id) ? IM_COL32(255,210,107,245) : IM_COL32(80,175,195,230),2);
            draw->AddRectFilled({a.x,b.y-2},{a.x+(b.x-a.x)*e.velocity,b.y},IM_COL32(237,252,255,255)); ++painted;
        } else ++aggregated;
        if (hovered && io.MousePos.x>=a.x && io.MousePos.x<=b.x && io.MousePos.y>=a.y && io.MousePos.y<=b.y) pickedEvents.push_back(e.id);
    }
    draw->PopClipRect();
    if (hovered && io.MousePos.x<origin.x+namesWidth && ImGui::IsMouseClicked(0)) m_selectedPatternLane=pickedLane;
    if (hovered && io.MousePos.x>=origin.x+namesWidth && io.MousePos.y>=origin.y) {
        ImGui::SetTooltip("%s | %.3f s | %zu eventos coincidentes\nClic repetido recorre coincidencias. La tabla permite editar cada evento.",p->lanes[pickedLane].c_str(),pointerMs/1000,pickedEvents.size());
        if (ImGui::IsMouseClicked(0)) {
            m_selectedPatternLane=pickedLane;
            m_patternCursorMs=std::clamp(snap(pointerMs),0.0,std::nextafter(p->lengthMs,0.0));
            if(io.KeyShift) {
                m_patternMarquee=true; m_patternMarqueeMs=pointerMs; m_patternMarqueeLane=pickedLane;
                if(!io.KeyCtrl) { m_patternEventSelection.clear(); m_selectedPatternEvent=-1; }
                m_patternEventDrag={};
            } else if (pickedEvents.empty()) {
                m_selectedPatternEvent=m_patterns.addEvent(p->id,m_patternCursorMs,1,step*0.8,pickedLane);
                if(m_selectedPatternEvent>=0) { m_patternEventSelection={m_selectedPatternEvent}; patternChanged("Crear evento"); }
            } else {
                auto it=std::find(pickedEvents.begin(),pickedEvents.end(),m_selectedPatternEvent);
                m_selectedPatternEvent=it==pickedEvents.end() || ++it==pickedEvents.end() ? pickedEvents.front() : *it;
                const auto chosen=std::find(m_patternEventSelection.begin(),m_patternEventSelection.end(),m_selectedPatternEvent);
                if(io.KeyCtrl) {
                    if(chosen==m_patternEventSelection.end()) m_patternEventSelection.push_back(m_selectedPatternEvent);
                    else { m_patternEventSelection.erase(chosen); m_selectedPatternEvent=-1; }
                } else if(chosen==m_patternEventSelection.end()) m_patternEventSelection={m_selectedPatternEvent};
            }
            if (!m_patternMarquee) if (const auto* e=viz::PatternProject::find(p->events,m_selectedPatternEvent)) {
                m_patternEventDrag={e->id,io.MousePos.x,e->atMs,e->durationMs,io.MousePos.x>=eventX(e->atMs+e->durationMs)-5 && !pickedEvents.empty()};
                m_patternDragEvents=viz::selectedPatternEvents(*p,m_patternEventSelection); m_patternDragLane=pickedLane;
            }
        }
        if(ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            m_patternCursorMs=std::clamp(snap(pointerMs),0.0,std::nextafter(p->lengthMs,0.0)); m_selectedPatternLane=pickedLane;
            if(!pickedEvents.empty() && !selectedEvents.count(pickedEvents.front())) {
                m_selectedPatternEvent=pickedEvents.front(); m_patternEventSelection={m_selectedPatternEvent};
            }
            ImGui::OpenPopup("##pattern-roll-context");
        }
    }
    if(m_patternMarquee) {
        const double first=std::min(m_patternMarqueeMs,pointerMs),last=std::max(m_patternMarqueeMs,pointerMs);
        const int low=std::min(m_patternMarqueeLane,pickedLane),high=std::max(m_patternMarqueeLane,pickedLane);
        draw->AddRectFilled({eventX(first),origin.y+low*rowHeight},{eventX(last),origin.y+(high+1)*rowHeight},IM_COL32(100,180,245,45));
        draw->AddRect({eventX(first),origin.y+low*rowHeight},{eventX(last),origin.y+(high+1)*rowHeight},IM_COL32(100,180,245,220));
        if(!ImGui::IsMouseDown(0)) {
            std::unordered_set<int> selection(m_patternEventSelection.begin(),m_patternEventSelection.end());
            for(const auto& e:p->events) if(e.lane>=low && e.lane<=high && e.atMs<=last && e.atMs+e.durationMs>=first) selection.insert(e.id);
            m_patternEventSelection.assign(selection.begin(),selection.end());
            std::sort(m_patternEventSelection.begin(),m_patternEventSelection.end());
            m_selectedPatternEvent=m_patternEventSelection.empty() ? -1 : m_patternEventSelection.front(); m_patternMarquee=false;
        }
    }
    if (m_patternEventDrag.id>=0 && ImGui::IsMouseDragging(0)) {
        if (auto* e=viz::PatternProject::find(p->events,m_patternEventDrag.id)) {
            const double delta=(io.MousePos.x-m_patternEventDrag.x)/gridWidth*viewSpan;
            if (m_patternEventDrag.resize) e->durationMs=std::clamp(snap(m_patternEventDrag.durationMs+delta),0.0,p->lengthMs-e->atMs);
            else {
                // Restore only the gesture's selection, then apply the free
                // displacement. Reusing snapped positions would accumulate error.
                std::unordered_map<int,viz::PatternEvent> originals;
                for(const auto& original:m_patternDragEvents) originals.emplace(original.id,original);
                for(auto& current:p->events) { const auto found=originals.find(current.id); if(found!=originals.end()) current=found->second; }
                viz::movePatternEvents(*p,m_patternEventSelection,snap(m_patternEventDrag.atMs+delta)-m_patternEventDrag.atMs,pickedLane-m_patternDragLane);
            }
            patternChanged(m_patternEventDrag.resize ? "Duracion de evento" : "Mover evento");
        }
        viz::PatternProject::sortEvents(*p);
    }
    if (!ImGui::IsMouseDown(0)) { m_patternEventDrag={}; m_patternDragEvents.clear(); }
    // EL CABEZAL DENTRO DEL PATTERN. Cada instancia que contiene el instante
    // actual proyecta su tiempo local sobre el ciclo, y se dibuja ahi; asi el
    // piano roll se mueve al reproducir, como en cualquier secuenciador.
    {
        const double now=host.positionMs ? host.positionMs() : m_playheadMs;
        int inside=0;
        for (const auto& c:m_patterns.clips) {
            if (c.patternId!=p->id || now<c.startMs || now>=c.startMs+c.lengthMs || c.timeScale<=0) continue;
            const auto* track=m_patterns.track(c.trackId);
            if (!track || !track->enabled) continue;
            const double source=(now-c.startMs)/c.timeScale;
            const double local=c.loop ? std::fmod(source,p->lengthMs) : std::min(source,p->lengthMs);
            if (local<m_patternRollStartMs || local>m_patternRollStartMs+viewSpan) continue;
            const float x=eventX(local);
            draw->AddLine({x,origin.y},{x,origin.y+rowHeight*static_cast<float>(p->lanes.size())},IM_COL32(255,94,114,inside==0 ? 255 : 120),2);
            ++inside;
        }
        if (inside==0 && std::none_of(m_patterns.clips.begin(),m_patterns.clips.end(),[&](const viz::PatternClip& c){return c.patternId==p->id;}))
            draw->AddText({origin.x+namesWidth+6,origin.y+2},IM_COL32(255,184,77,220),uiText("Not on any track: place it in the playlist to hear it."));
    }
    if(ImGui::BeginPopup("##pattern-roll-context")) { drawPatternEventActions(); ImGui::EndPopup(); }
    ImGui::EndChild();
    if(aggregated) ImGui::TextWrapped("Vista densa: %d eventos agrupados u omitidos del dibujo. Amplia para separarlos; todos siguen disponibles en la tabla y la reproduccion.",aggregated);
    if(m_keyboardArea==viz::VisualKeyArea::PatternRoll && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
        !io.WantTextInput && !ImGui::IsAnyItemActive() && !ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId)) {
        if(io.KeyCtrl) {
            if(ImGui::IsKeyPressed(ImGuiKey_A,false)) editPatternEvents(PatternEdit::All);
            if(ImGui::IsKeyPressed(ImGuiKey_C,false)) editPatternEvents(PatternEdit::Copy);
            if(ImGui::IsKeyPressed(ImGuiKey_V,false)) editPatternEvents(PatternEdit::Paste);
            if(ImGui::IsKeyPressed(ImGuiKey_D,false)) editPatternEvents(PatternEdit::Duplicate);
            if(ImGui::IsKeyPressed(ImGuiKey_Q,false)) editPatternEvents(PatternEdit::Quantize);
            if(ImGui::IsKeyPressed(ImGuiKey_X,false)) { editPatternEvents(PatternEdit::Copy); editPatternEvents(PatternEdit::Delete); }
        } else if(!io.KeyAlt) {
            if(ImGui::IsKeyPressed(ImGuiKey_Delete,false)) editPatternEvents(PatternEdit::Delete);
            if(ImGui::IsKeyPressed(ImGuiKey_Escape,false)) { m_patternEventSelection.clear(); m_selectedPatternEvent=-1; }
            const double shift=(ImGui::IsKeyPressed(ImGuiKey_RightArrow,true) ? step : 0)-(ImGui::IsKeyPressed(ImGuiKey_LeftArrow,true) ? step : 0);
            const int lane=(ImGui::IsKeyPressed(ImGuiKey_DownArrow,true) ? 1 : 0)-(ImGui::IsKeyPressed(ImGuiKey_UpArrow,true) ? 1 : 0);
            if((shift!=0 || lane!=0) && viz::movePatternEvents(*p,m_patternEventSelection,shift*(io.KeyShift ? 10 : 1),lane)) patternChanged("Mover eventos");
        }
    }
    m_selectedPatternLane=std::clamp(m_selectedPatternLane,0,static_cast<int>(p->lanes.size())-1);
    if (patternName("Nombre de fila",p->lanes[m_selectedPatternLane])) patternChanged("Renombrar fila de pattern");
    if (ImGui::Button("+ Evento")) { m_selectedPatternEvent=m_patterns.addEvent(p->id,m_patternCursorMs,1,0,m_selectedPatternLane); if(m_selectedPatternEvent>=0) { m_patternEventSelection={m_selectedPatternEvent}; patternChanged("Crear evento"); } }
    ImGui::SameLine();
    ImGui::BeginDisabled(m_patternEventSelection.empty());
    if (ImGui::Button("Quitar evento")) {
        editPatternEvents(PatternEdit::Delete);
    }
    ImGui::EndDisabled();
    ImGui::Text("%zu eventos | %zu seleccionados | Cursor %.3fs",p->events.size(),m_patternEventSelection.size(),m_patternCursorMs/1000);
    if (ImGui::BeginTable("##pattern-events",5,ImGuiTableFlags_Borders|ImGuiTableFlags_RowBg|ImGuiTableFlags_ScrollY,ImVec2(0,150))) {
        ImGui::TableSetupColumn("Evento"); ImGui::TableSetupColumn("Fila"); ImGui::TableSetupColumn("Tiempo (s)"); ImGui::TableSetupColumn("Duracion (s)"); ImGui::TableSetupColumn("Velocity"); ImGui::TableHeadersRow();
        ImGuiListClipper clipper; clipper.Begin(static_cast<int>(p->events.size())); bool sort=false;
        while (clipper.Step()) for (int i=clipper.DisplayStart;i<clipper.DisplayEnd;++i) {
            auto& e=p->events[i]; ImGui::PushID(e.id); ImGui::TableNextRow(); ImGui::TableNextColumn();
            if (ImGui::Selectable(std::to_string(e.id).c_str(),std::find(m_patternEventSelection.begin(),m_patternEventSelection.end(),e.id)!=m_patternEventSelection.end())) {
                m_selectedPatternEvent=e.id;
                if(!io.KeyCtrl) m_patternEventSelection={e.id};
                else { const auto found=std::find(m_patternEventSelection.begin(),m_patternEventSelection.end(),e.id);
                    if(found==m_patternEventSelection.end()) m_patternEventSelection.push_back(e.id);
                    else { m_patternEventSelection.erase(found); m_selectedPatternEvent=-1; } }
            }
            ImGui::TableNextColumn(); ImGui::SetNextItemWidth(-1);
            if (ImGui::BeginCombo("##lane",p->lanes[e.lane].c_str())) {
                for (int lane=0;lane<static_cast<int>(p->lanes.size());++lane) {
                    ImGui::PushID(lane);
                    if (ImGui::Selectable(p->lanes[lane].c_str(),e.lane==lane)) { e.lane=lane; patternChanged("Fila de evento"); }
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            ImGui::TableNextColumn(); ImGui::SetNextItemWidth(-1); double sec=e.atMs/1000;
            if (ImGui::InputDouble("##at",&sec,0,0,"%.4f")) { if (std::isfinite(sec)) { e.atMs=std::clamp(sec*1000,0.0,std::nextafter(p->lengthMs,0.0)); e.durationMs=std::min(e.durationMs,p->lengthMs-e.atMs); } sort=true; patternChanged("Mover evento"); }
            ImGui::TableNextColumn(); ImGui::SetNextItemWidth(-1); sec=e.durationMs/1000;
            if (ImGui::InputDouble("##duration",&sec,0,0,"%.3f")) { if (std::isfinite(sec)) e.durationMs=std::clamp(sec*1000,0.0,p->lengthMs-e.atMs); patternChanged("Duracion de evento"); }
            ImGui::TableNextColumn(); ImGui::SetNextItemWidth(-1);
            if (ImGui::SliderFloat("##velocity",&e.velocity,0,1,"%.2f")) patternChanged("Velocity de evento");
            ImGui::PopID();
        }
        ImGui::EndTable(); if (sort) viz::PatternProject::sortEvents(*p);
    }
    ImGui::BeginDisabled(!selectedEffect());
    if (ImGui::Button("Vincular esta fila al efecto seleccionado")) { selectedEffect()->patternId=p->id; selectedEffect()->patternLane=m_selectedPatternLane; patternChanged("Vincular efecto a pattern"); }
    ImGui::EndDisabled();
    (void)host;
}

int VisualizerEditor::patternEditingSelfCheck(std::string& log) {
    int failures=0;
    const auto check=[&](bool ok,const char* name){if(!ok){++failures;log+=std::string("  FALLO piano roll: ")+name+"\n";}};
    resetProject(10000,false);
    m_selectedPattern=m_patterns.addPattern("Editing fixture",2000); m_patternSelectionOwner=m_selectedPattern;
    const int one=m_patterns.addEvent(m_selectedPattern,100,.5f,100,1),two=m_patterns.addEvent(m_selectedPattern,300,.7f,50,3);
    m_patternEventSelection={one,two}; editPatternEvents(PatternEdit::Copy);
    m_patternCursorMs=900; m_selectedPatternLane=2; editPatternEvents(PatternEdit::Paste);
    check(m_patterns.pattern(m_selectedPattern)->events.size()==4 && m_patternEventSelection.size()==2,"pegar seleccion");
    resetHistory(); editPatternEvents(PatternEdit::Delete); pushUndoSnapshot("Borrar eventos");
    check(m_patterns.pattern(m_selectedPattern)->events.size()==2,"borrar seleccion conserva originales");
    undo();
    const auto* restored=m_patterns.patterns.empty() ? nullptr : &m_patterns.patterns.front();
    check(restored && restored->events.size()==4,"deshacer pegado/borrado");
    redo(); restored=m_patterns.patterns.empty() ? nullptr : &m_patterns.patterns.front();
    check(restored && restored->events.size()==2,"rehacer borrado");
    if(!ImGui::GetCurrentContext()) {
        ImGui::CreateContext(); auto& io=ImGui::GetIO(); io.IniFilename=nullptr; io.LogFilename=nullptr;
        io.DisplaySize={1280,1400}; io.DeltaTime=1.0f/60;
        unsigned char* pixels=nullptr; int width=0,height=0; io.Fonts->GetTexDataAsRGBA32(&pixels,&width,&height);
        resetProject(10000,false); m_selectedPattern=m_patterns.addPattern("100000 events",10000);
        auto* p=m_patterns.pattern(m_selectedPattern); p->events.reserve(100000);
        for(int i=0;i<100000;++i) p->events.push_back({m_patterns.nextId++,i*.09,1,.8f,i%8});
        VisualizerHost host;
        for(int frame=0;frame<6;++frame) {
            ImGui::NewFrame(); ImGui::SetNextWindowSize({900,1300}); ImGui::SetNextWindowPos({0,0});
            ImGui::Begin("dense piano roll regression");
            if(frame==2) { editPatternEvents(PatternEdit::All); m_patternRollZoom=32; m_patternRollStartMs=4000; }
            drawPatternEditor(host); ImGui::End(); ImGui::Render();
            if(frame>0) check(ImGui::GetDrawData()->TotalVtxCount>0 && ImGui::GetDrawData()->TotalVtxCount<60000,"dibujo denso sin limite de geometria");
        }
        check(p->events.size()==100000,"vista densa elimino eventos");
        ImGui::DestroyContext();
    }
    resetProject(10000,false); return failures;
}

void VisualizerEditor::drawAdvancedWorkspace(VisualizerHost& host) {
    // A different workspace, not an extra strip underneath the basic editor.
    // Scene/mod library and inspector are reused; sequencing owns the center.
    const float height=std::max(120.0f,ImGui::GetContentRegionAvail().y);
    if (ImGui::BeginTable("##viz-advanced-workspace",3,ImGuiTableFlags_Resizable|ImGuiTableFlags_BordersInnerV,ImVec2(0,height))) {
        ImGui::TableSetupColumn("Recursos / escena",ImGuiTableColumnFlags_WidthFixed,220);
        ImGui::TableSetupColumn("Secuencias",ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Monitor / destino",ImGuiTableColumnFlags_WidthFixed,330);
        ImGui::TableNextColumn();
        ImGui::BeginChild("##advanced-sources",ImVec2(0,0)); drawHierarchy(host); ImGui::EndChild();
        ImGui::TableNextColumn();
        const float splitAvailable=std::max(1.0f,height-6-ImGui::GetStyle().ItemSpacing.y*2);
        const float playlistHeight=viz::workspacePaneHeight(splitAvailable,m_advancedWorkspaceSplit,180,260);
        ImGui::BeginChild("##advanced-playlist",ImVec2(0,playlistHeight)); drawPatternPlaylist(host); ImGui::EndChild();
        drawWorkspaceDivider("##advanced-workspace-divider",splitAvailable,playlistHeight,m_advancedWorkspaceSplit);
        ImGui::BeginChild("##advanced-details",ImVec2(0,0));
        if (ImGui::BeginTabBar("##advanced-editors")) {
            const int requestedPane=m_advancedPane;
            m_advancedPane=-1;
            if (ImGui::BeginTabItem("Piano roll",nullptr,requestedPane==0 ? ImGuiTabItemFlags_SetSelected : 0)) { drawPatternEditor(host); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Clips / FX",nullptr,requestedPane==1 ? ImGuiTabItemFlags_SetSelected : 0)) { drawTimeline(host); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Curvas",nullptr,requestedPane==2 ? ImGuiTabItemFlags_SetSelected : 0)) {
                drawAutomationGraph(host);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(uiText("Mixer"),nullptr,requestedPane==3 ? ImGuiTabItemFlags_SetSelected : 0)) {
                drawMixer(host);
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        ImGui::EndChild();
        ImGui::TableNextColumn();
        ImGui::BeginChild("##advanced-monitor",ImVec2(0,height*0.35f));
        if (ImGui::Button(m_detachedMonitor ? "Acoplar monitor" : "Separar monitor")) m_detachedMonitor=!m_detachedMonitor;
        if (!m_detachedMonitor) drawCanvas(host);
        else ImGui::TextWrapped("Monitor separado. Puedes moverlo y cambiar su tamano.");
        ImGui::EndChild();
        ImGui::BeginChild("##advanced-inspector",ImVec2(0,0)); drawInspector(host); ImGui::EndChild();
        ImGui::EndTable();
    }
}
} // namespace fml
