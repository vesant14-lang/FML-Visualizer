#include "Visualizer.hpp"
#include "FileDialog.hpp"
#include "UiPopup.hpp"
#include "UiText.hpp"
#include "../fml_formats/MidiVisualPatterns.hpp"
#include "../fml_core/AudioPatternAnalysis.hpp"
#include <chrono>
#include <fstream>

namespace fml {
struct VisualizerEditor::AudioGenerationState {
    std::filesystem::path owner; uint64_t revision=0;
    bool show=true,running=false,done=false,place=true; int track=-1,rate=0,channels=0,grid=0;
    double from=0,to=0; size_t frame=0,total=0;
    viz::AudioPatternOptions options; viz::AudioFeatureExtractor extractor;
    std::vector<viz::AudioFeature> features;std::vector<viz::PatternEvent> events;
    std::string error;
};
void VisualizerEditor::requestAudioGeneration() {
    if(m_export.running) return;
    m_audioGeneration=std::make_shared<AudioGenerationState>();
    m_audioGeneration->owner=m_projectPath;m_audioGeneration->from=exportRangeStartMs();m_audioGeneration->to=exportRangeEndMs();
}
void VisualizerEditor::drawAudioGeneration(VisualizerHost& host) {
    if(!m_audioGeneration || !m_audioGeneration->show) return;
    auto& s=*m_audioGeneration;
    if(s.owner!=m_projectPath) {s.show=false;return;}
    ImGui::OpenPopup("Generar patterns desde audio###viz-audio-patterns");
    ImGui::SetNextWindowSize({680,570},ImGuiCond_Appearing);
    centerNextModal();
    if(!ImGui::BeginPopupModal("Generar patterns desde audio###viz-audio-patterns",nullptr,ImGuiWindowFlags_NoSavedSettings)) return;
    ImGui::TextWrapped("Analiza el montaje de este documento: cortes, silencios, desplazamientos y volumen. Los golpes por banda son sugerencias, no separacion de instrumentos ni reconocimiento perfecto de bateria.");
    ImGui::BeginDisabled(s.running);
    const char* source=s.track<0 ? "Master / mezcla editada" : s.track<static_cast<int>(m_audioTrackNames.size()) ? m_audioTrackNames[s.track].c_str() : "Pista ausente";
    if(ImGui::BeginCombo("Fuente",source)) {
        if(ImGui::Selectable("Master / mezcla editada",s.track<0)) {s.track=-1;s.done=false;}
        for(int i=0;i<static_cast<int>(m_audioTrackNames.size());++i) {ImGui::PushID(i);if(ImGui::Selectable(m_audioTrackNames[i].c_str(),s.track==i)) {s.track=i;s.done=false;}ImGui::PopID();}
        ImGui::EndCombo();
    }
    double from=s.from*.001,to=s.to*.001;
    if(ImGui::InputDouble("Desde (s)",&from,.1,1,"%.3f")) {s.from=std::clamp(from*1000,0.,m_durationMs);s.done=false;}
    if(ImGui::InputDouble("Hasta (s)",&to,.1,1,"%.3f")) {s.to=std::clamp(to*1000,0.,m_durationMs);s.done=false;}
    if(ImGui::Button(s.done ? "Volver a analizar" : "Analizar (no modifica el proyecto)")) {
        s.error.clear();s.done=false;s.events.clear();s.features.clear();s.extractor={};s.frame=0;
        s.rate=host.audioSampleRate ? host.audioSampleRate() : 0;s.channels=host.audioChannels ? host.audioChannels() : 0;
        if(!host.renderAudioMix || m_audioTrackNames.empty() || (host.ownAudioReady && !host.ownAudioReady())) s.error="Carga audio en este documento antes de analizar.";
        else if(s.to<=s.from || s.to-s.from>1200000 || s.rate<8000 || s.rate>384000 || s.channels<1 || s.channels>8) s.error="Elige un tramo de hasta 20 minutos y un formato PCM valido.";
        else {publishAudioClips(host);s.total=static_cast<size_t>((s.to-s.from)*s.rate/1000);s.revision=m_effectHistoryRevision;s.running=s.total>0;}
    }
    ImGui::EndDisabled();
    if((s.running || s.done) && s.revision!=m_effectHistoryRevision) {s.running=s.done=false;s.error="El montaje cambio. Analiza de nuevo para no usar resultados desactualizados.";}
    if(s.running) {
        const auto started=std::chrono::steady_clock::now();std::vector<short> pcm;
        std::vector<float> gains(m_audioTrackNames.size()),pans(gains.size());
        for(int block=0;block<64 && s.frame<s.total;++block) {
            const double at=s.from+s.frame*1000.0/s.rate;const size_t count=std::min<size_t>(std::max(1,s.rate/100),s.total-s.frame);
            for(int i=0;i<static_cast<int>(gains.size());++i) {gains[i]=(s.track<0 || s.track==i) ? audioTrackGainAt(i,static_cast<float>(at)) : 0;pans[i]=audioTrackPanAt(i,static_cast<float>(at));}
            pcm.clear();host.renderAudioMix(at,count,gains,pans,pcm);
            if(pcm.size()!=count*static_cast<size_t>(s.channels)) {s.error="El lector no devolvio el bloque de audio completo. No se generaron patterns.";s.running=false;break;}
            s.features.push_back(s.extractor.block(pcm,s.rate,s.channels,at));s.frame+=count;
            if(std::chrono::steady_clock::now()-started>std::chrono::milliseconds(6)) break;
        }
        ImGui::ProgressBar(s.total ? static_cast<float>(double(s.frame)/s.total) : 0,{-1,0});
        if(s.frame==s.total) {s.running=false;s.done=true;}
    }
    ImGui::SliderFloat("Sensibilidad",&s.options.sensitivity,0,1,"%.2f");
    ImGui::SliderFloat("Ignorar por debajo de",&s.options.floorDb,-70,-15,"%.0f dB");
    float gap=static_cast<float>(s.options.minimumGapMs);if(ImGui::SliderFloat("Separacion minima",&gap,30,1000,"%.0f ms")) s.options.minimumGapMs=gap;
    ImGui::Checkbox("Graves / posible kick",&s.options.bands[0]);ImGui::SameLine();ImGui::Checkbox("Medios / ataques",&s.options.bands[1]);ImGui::SameLine();ImGui::Checkbox("Agudos",&s.options.bands[2]);
    ImGui::SliderFloat("Fuerza de eventos",&s.options.velocity,.1f,1,"%.2f");
    const char* grids[]={uiText("Sin cuantizar"),"Beat","1/2 beat","1/4 beat"};ImGui::Combo("Ajuste al BPM del documento",&s.grid,grids,4);
    ImGui::TextDisabled("No cambia el BPM. Verifica el tempo del documento antes de cuantizar.");
    if(s.done) {
        s.events=viz::detectAudioOnsets(s.features,s.options);
        if(s.grid) {
            const double subdivisions=std::pow(2.,s.grid-1);
            for(auto& event:s.events) {
                const double beat=std::round(sourceBeatAtMs(event.atMs)*subdivisions)/subdivisions;
                double lo=0,hi=m_durationMs;for(int i=0;i<40;++i) {const double mid=(lo+hi)*.5;if(sourceBeatAtMs(mid)<beat) lo=mid;else hi=mid;}
                event.atMs=std::clamp((lo+hi)*.5,s.from,std::max(s.from,s.to-.001));
            }
            std::sort(s.events.begin(),s.events.end(),[](const auto& a,const auto& b){return a.atMs==b.atMs ? a.lane<b.lane : a.atMs<b.atMs;});
            std::vector<viz::PatternEvent> merged;
            for(const auto& e:s.events) {if(!merged.empty() && merged.back().lane==e.lane && std::abs(merged.back().atMs-e.atMs)<.01) merged.back().velocity=std::max(merged.back().velocity,e.velocity);else merged.push_back(e);}
            s.events=std::move(merged);
        }
        ImGui::Text("%zu eventos propuestos. Editables en el piano roll.",s.events.size());
        ImGui::BeginChild("##audio-onset-results",{0,90},ImGuiChildFlags_Borders);
        for(size_t i=0;i<std::min<size_t>(100,s.events.size());++i) ImGui::Text("%.3f s / %s / %.2f",s.events[i].atMs*.001,s.events[i].lane==0 ? "Graves" : s.events[i].lane==1 ? "Medios" : "Agudos",s.events[i].velocity);
        if(s.events.size()>100) ImGui::TextDisabled("Vista limitada a los primeros 100; se conservan todos.");ImGui::EndChild();
        ImGui::Checkbox("Colocar en un track nuevo (sin repetir)",&s.place);
        ImGui::TextWrapped("No reemplaza patterns ni vincula efectos automaticamente. Usa el selector Pattern del efecto para conectarlo cuando quieras.");
        ImGui::BeginDisabled(s.events.empty());
        if(ImGui::Button("Crear pattern editable")) {
            if(viz::appendAudioPattern(m_patterns,s.events,s.from,s.to,s.place,m_audioLabel,m_selectedPattern,m_selectedPatternClip)) {
                m_status="Pattern generado desde la mezcla editada; ningun efecto se vinculo solo.";patternChanged("Generar pattern desde audio");s.show=false;ImGui::CloseCurrentPopup();
            } else s.error="No cabe el resultado o contiene datos invalidos. No se modifico ningun pattern.";
        }
        ImGui::EndDisabled();ImGui::SameLine();
    }
    if(!s.error.empty()) ImGui::TextWrapped("%s",uiText(s.error));
    if(ImGui::Button(s.running ? "Cancelar analisis" : "Cerrar")) {s.running=false;s.show=false;ImGui::CloseCurrentPopup();}
    ImGui::EndPopup();
}

struct VisualizerEditor::MidiImportState {
    FileDialog dialog;
    std::filesystem::path owner,path;
    std::vector<unsigned char> bytes,selected;
    MidiVisualData data;
    std::vector<MidiVisualGroup> groups;
    std::string error;
    bool show=false,place=true,splitPitches=true,trimLeading=false,extend=true;
    float defaultBpm=120;
    double atMs=0;
};

void VisualizerEditor::requestMidiImport(VisualizerHost& host) {
    if (m_export.running) return;
    if (!m_midiImport) m_midiImport=std::make_shared<MidiImportState>();
    auto& state=*m_midiImport;
    if (state.dialog.busy() || state.show) return;
    if (!state.dialog.openFiles(nullptr,FileDialog::Filter::MidiFile,false)) return;
    state.owner=m_projectPath;
    state.atMs=host.positionMs ? host.positionMs() : 0;
    state.error.clear(); state.bytes.clear();state.groups.clear();state.selected.clear();
}

void VisualizerEditor::drawMidiImport(VisualizerHost& host) {
    (void)host;
    if (!m_midiImport) return;
    auto& state=*m_midiImport;
    std::vector<std::string> paths;
    if (state.dialog.poll(paths) && !paths.empty()) {
        if (state.owner!=m_projectPath) { m_status="Importacion MIDI cancelada: cambio el documento."; return; }
        state.path=std::filesystem::u8path(paths.front());
        std::error_code ec; const auto size=std::filesystem::file_size(state.path,ec);
        if (ec || size>32u*1024u*1024u) { state.error="No se puede leer el archivo o supera 32 MiB."; }
        else {
            std::ifstream file(state.path,std::ios::binary);
            state.bytes.resize(static_cast<std::size_t>(size));
            if (!file.read(reinterpret_cast<char*>(state.bytes.data()),static_cast<std::streamsize>(size)))
                state.error="No se pudo leer el MIDI completo.";
            else {
                auto parsed=parseMidiVisualEvents(state.bytes,state.defaultBpm);
                if (!parsed) state.error=parsed.error();
                else {
                    state.data=std::move(parsed.value()); state.groups=midiVisualGroups(state.data);
                    state.selected.assign(state.groups.size(),1);
                    if (state.groups.empty()) state.error="Este MIDI no contiene notas. No se crearon patterns vacios.";
                }
            }
        }
        state.show=true;
    }
    if (!state.show) return;
    if (state.owner!=m_projectPath) { state.show=false; return; }
    ImGui::OpenPopup("Importar ritmos MIDI###viz-midi-import");
    ImGui::SetNextWindowSize(ImVec2(650,530),ImGuiCond_Appearing);
    centerNextModal();
    if (!ImGui::BeginPopupModal("Importar ritmos MIDI###viz-midi-import",nullptr,ImGuiWindowFlags_NoSavedSettings)) return;
    ImGui::TextWrapped("%s",state.path.filename().u8string().c_str());
    ImGui::TextWrapped("FL Studio: menu del Piano roll > File > Export as MIDI file. Trae eventos visuales, no instrumentos, plugins ni audio. No lee .flp.");
    if (!state.error.empty()) ImGui::TextWrapped("%s",state.error.c_str());
    if (!state.groups.empty()) {
        ImGui::Text("%.2f s / %d PPQN / %zu canales",state.data.durationMs*.001,state.data.ppqn,state.groups.size());
        if (!state.data.hasTempo) {
            ImGui::SetNextItemWidth(120);
            ImGui::DragFloat("BPM inicial (el archivo no declara tempo)",&state.defaultBpm,.25f,10,1000,"%.2f");
        } else ImGui::TextDisabled("Se conserva el mapa de tempo del archivo.");
        ImGui::BeginChild("##midi-groups",ImVec2(0,160),ImGuiChildFlags_Borders);
        if (ImGui::SmallButton("Todos")) std::fill(state.selected.begin(),state.selected.end(),1);
        ImGui::SameLine();if (ImGui::SmallButton("Ninguno")) std::fill(state.selected.begin(),state.selected.end(),0);
        for (int i=0;i<static_cast<int>(state.groups.size());++i) {
            ImGui::PushID(i); bool selected=state.selected[i]!=0;
            if (ImGui::Checkbox("##selected",&selected)) state.selected[i]=selected ? 1 : 0;
            ImGui::SameLine(); ImGui::TextWrapped("%s (%zu eventos)",state.groups[i].name.c_str(),state.groups[i].notes.size());
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",state.groups[i].source.c_str());
            ImGui::PopID();
        }
        ImGui::EndChild();
        ImGui::Checkbox("Una fila por nota MIDI (editable despues)",&state.splitPitches);
        ImGui::Checkbox("Colocar instancias en la playlist",&state.place);
        if (state.place) {
            double seconds=state.atMs*.001;
            ImGui::SetNextItemWidth(140);
            if (ImGui::InputDouble("Inicio (s)",&seconds,.1,1,"%.3f")) state.atMs=std::max(0.,seconds*1000.);
            ImGui::Checkbox("Extender la duracion del documento",&state.extend);
        }
        ImGui::Checkbox("Quitar silencio inicial comun",&state.trimLeading);
        ImGui::TextWrapped("Los efectos no se vinculan automaticamente. Elige luego el pattern y su fila en el efecto que quieras sincronizar.");
        if (!state.data.warnings.empty() && ImGui::TreeNode("Avisos de conversion")) {
            for (const auto& warning:state.data.warnings) ImGui::TextWrapped("%s",warning.c_str());
            ImGui::TreePop();
        }
        if (ImGui::Button("Importar seleccion")) {
            auto parsed=parseMidiVisualEvents(state.bytes,state.defaultBpm);
            if (!parsed) state.error=parsed.error();
            else {
                MidiPatternOptions options;
                options.atMs=state.atMs;options.place=state.place;options.splitPitches=state.splitPitches;
                options.trimLeading=state.trimLeading;options.source=state.path.u8string();
                auto imported=importMidiVisualPatterns(m_patterns,parsed.value(),state.selected,options);
                if (!imported) state.error=imported.error();
                else {
                    m_patterns=std::move(imported.value().project);
                    m_selectedPattern=imported.value().patterns.front();m_selectedPatternEvent=-1;m_selectedPatternLane=0;
                    if (state.place && state.extend) m_durationMs=std::max(m_durationMs,imported.value().endMs);
                    m_status=std::string(uiText("MIDI importado: "))+std::to_string(imported.value().patterns.size())+uiText(" patterns. Audio y vinculos de efectos sin cambios.");
                    patternChanged("Importar patterns MIDI");state.show=false;ImGui::CloseCurrentPopup();
                }
            }
        }
        ImGui::SameLine();
    }
    if (ImGui::Button("Cancelar")) { state.show=false;ImGui::CloseCurrentPopup(); }
    ImGui::EndPopup();
}

int VisualizerEditor::midiImportSelfCheck(std::string& log) {
    if (ImGui::GetCurrentContext()) return 0;
    int failures=0;
    m_midiImport=std::make_shared<MidiImportState>();
    auto& state=*m_midiImport;
    state.owner=m_projectPath;state.path="Piano-roll-test.mid";state.show=true;
    state.data.ppqn=480;state.data.durationMs=2000;
    MidiVisualTrack track;track.name="Kick / long descriptive channel name for layout regression";
    track.notes={{0,200,1,36,9,0},{1000,250,.5f,38,9,0}};
    state.data.tracks.push_back(track);state.groups=midiVisualGroups(state.data);state.selected={1};
    ImGui::CreateContext();auto& io=ImGui::GetIO();
    io.IniFilename=nullptr;io.LogFilename=nullptr;io.DisplaySize=ImVec2(960,650);io.DeltaTime=1.f/60;
    unsigned char* pixels=nullptr;int w=0,h=0;io.Fonts->GetTexDataAsRGBA32(&pixels,&w,&h);
    VisualizerHost host;
    for (int frame=0;frame<5;++frame) {
        ImGui::NewFrame();ImGui::Begin("MIDI UI regression");drawMidiImport(host);ImGui::End();ImGui::Render();
        // ImGui measures a newly appearing modal during its first hidden frame.
        if (frame>0 && (!ImGui::GetDrawData() || !ImGui::GetDrawData()->TotalVtxCount)) ++failures;
    }
    ImGui::DestroyContext();m_midiImport.reset();
    if (failures) log+="  FALLO: panel MIDI no produjo UI.\n";
    return failures;
}
} // namespace fml
