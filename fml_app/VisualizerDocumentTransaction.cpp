#include "Visualizer.hpp"
#include "UiText.hpp"
#include "../fml_core/VisualContentTimingJson.hpp"
#include "../fml_core/VisualMaskIO.hpp"
#include "../fml_core/VisualClipMotionIO.hpp"
#include "../fml_core/VisualControlIO.hpp"
#include "../fml_core/VisualSceneGraph.hpp"
#include "../fml_core/VisualTextShape.hpp"
#include "../fml_formats/VisualPatternsJson.hpp"
#include "../fml_formats/VisualParticleJson.hpp"
#include <algorithm>
#include <unordered_set>
#include <limits>
namespace fml {
namespace fs=std::filesystem;
namespace {
constexpr int kEasingCount=9;
const char* layerTypeName(int type) {
    const char* names[]={"Image","Video","Text","Gameplay","Audio Spectrum","Character Clip","Note Field","Live Stage Scene","Audio Track","CRT Oscilloscope","Gradient background","Group"};
    return type>=0&&type<12?uiText(names[type]):"?";
}
std::array<float,4> jsonColor(const nlohmann::json& value,std::array<float,4> fallback){
 if(value.is_array() && value.size()==4)for(size_t i=0;i<4;++i)if(value[i].is_number())fallback[i]=value[i].get<float>();
 return fallback;
}
bool boundedDocument(const nlohmann::json& j,size_t& nodes,int depth=0) {
 if(++nodes>2000000 || depth>64)return false;
 if(j.is_number_integer() || j.is_number_unsigned()){const double n=j.get<double>();return std::abs(n)<std::numeric_limits<int>::max();}
 if(j.is_number_float()){const double n=j.get<double>();return std::isfinite(n)&&std::abs(n)<=std::numeric_limits<float>::max();}
 if(j.is_string())return j.get_ref<const std::string&>().size()<=1048576;
 if(j.is_structured())for(const auto& v:j)if(!boundedDocument(v,nodes,depth+1))return false;
 return true;
}
}
bool VisualizerEditor::applyDocumentText(const std::string& text) {
 if(m_export.running){m_status=uiText("Finish or cancel the export before loading a document.");return false;}
 try{
  if(text.size()>64ull*1024*1024)throw std::runtime_error("Document exceeds 64 MiB");
  const auto root=nlohmann::json::parse(text);size_t nodes=0;
  if(!root.is_object() || !boundedDocument(root,nodes))throw std::runtime_error("Invalid document values or structure");
  if(root.contains("layers") && (!root["layers"].is_array() || root["layers"].size()>8192))throw std::runtime_error("Invalid layer list");
  auto staged=std::make_unique<VisualizerEditor>();
  staged->m_projectPath=m_projectPath;staged->m_durationMs=m_durationMs;staged->m_documentName=m_documentName;
  staged->m_export.fps=m_export.fps;staged->m_export.width=m_export.width;staged->m_export.height=m_export.height;staged->m_export.bitrateMbps=m_export.bitrateMbps;
  if(!staged->readDocumentUnchecked(text)){m_status=staged->m_status;return false;}
  const auto validateEffects=[](const auto& effects){
   if(effects.size()>4096)throw std::runtime_error("Too many effects");
   std::unordered_set<int> ids;
   for(const auto& e:effects){
    if(e.id<1 || e.id==std::numeric_limits<int>::max() || !ids.insert(e.id).second || !std::isfinite(e.startMs) || !std::isfinite(e.endMs) || e.endMs<=e.startMs || !e.contentClock.valid())
     throw std::runtime_error("Invalid effect identity or time range");
   }
  };
  validateEffects(staged->m_masterEffects);
  for(const auto& l:staged->m_layers) {
   if(l.id<1 || l.id==std::numeric_limits<int>::max() || !std::isfinite(l.startMs) || !std::isfinite(l.endMs) || l.endMs<=l.startMs || !l.videoFadeClock.valid() || !l.audioFadeClock.valid())
    throw std::runtime_error("Invalid clip identity or time range: "+l.name);
   validateEffects(l.effects);
  }
  if(staged->m_canvasWidth>8192 || staged->m_canvasHeight>8192 || !std::isfinite(staged->m_durationMs))throw std::runtime_error("Invalid canvas or duration");
  adoptDocument(*staged);
  // The content is now valid. Resource migration is a separate optional step.
  if(root.contains("fontFolders") && root["fontFolders"].is_array())for(const auto& f:root["fontFolders"])if(f.is_string())try{addFontFolder(f.get<std::string>());}catch(...){}
  return true;
 }catch(const std::exception& error){m_status=std::string(uiText("Could not load visualizer project"))+": "+error.what();return false;}
}
void VisualizerEditor::adoptDocument(VisualizerEditor& d) {
 m_editorialGesture={};m_preciseDialogOpen=false;m_preciseDialogOwner=-1;m_editorSourceBounds.clear();
 m_mediaPreviewSource.clear();m_mediaPreviewAudio=-1;
 const bool audioChanged=m_audioImported!=d.m_audioImported || m_audioSongId!=d.m_audioSongId || m_audioDifficulty!=d.m_audioDifficulty;
 using std::swap;
 swap(m_layers,d.m_layers);
 swap(m_masterEffects,d.m_masterEffects);
 swap(m_markers,d.m_markers);
 swap(m_triggerLanes,d.m_triggerLanes);
 swap(m_automationClips,d.m_automationClips);
 swap(m_patterns,d.m_patterns);
 swap(m_mediaLibrary,d.m_mediaLibrary);
 swap(m_looseSheets,d.m_looseSheets);
 swap(m_channels,d.m_channels);
 swap(m_nextId,d.m_nextId);
 swap(m_documentName,d.m_documentName);
 swap(m_canvasWidth,d.m_canvasWidth);
 swap(m_canvasHeight,d.m_canvasHeight);
 swap(m_background,d.m_background);
 swap(m_masterOpacity,d.m_masterOpacity);
 swap(m_cameraDistance,d.m_cameraDistance);
 swap(m_orderedEffects,d.m_orderedEffects);
 swap(m_tempoManual,d.m_tempoManual);
 swap(m_tempoManualBpm,d.m_tempoManualBpm);
 swap(m_tempoManualOffsetMs,d.m_tempoManualOffsetMs);
 swap(m_fitDurationToContent,d.m_fitDurationToContent);
 swap(m_durationMs,d.m_durationMs);
 swap(m_exportRangeSet,d.m_exportRangeSet);
 swap(m_exportInMs,d.m_exportInMs);
 swap(m_exportOutMs,d.m_exportOutMs);
 swap(m_audioSongId,d.m_audioSongId);
 swap(m_audioDifficulty,d.m_audioDifficulty);
 swap(m_audioLabel,d.m_audioLabel);
 swap(m_audioImported,d.m_audioImported);
 swap(m_audioWantsInstrumental,d.m_audioWantsInstrumental);
 swap(m_audioWantsVocals,d.m_audioWantsVocals);
 swap(m_export.fps,d.m_export.fps);swap(m_export.width,d.m_export.width);swap(m_export.height,d.m_export.height);swap(m_export.bitrateMbps,d.m_export.bitrateMbps);
 ++m_effectHistoryRevision;
 m_selected=m_layers.empty()?-1:0;m_selectedEffectId=m_selectedChannel=m_selectedMarker=-1;
 m_compoundScope=-1;m_renderParent=m_renderOnlyLayer=m_maskBypassId=m_maskSourceId=-1;
 m_selectedKeys.clear();m_multiLayers.clear();m_multiEffects.clear();m_layerTreeVisible.clear();m_canvasParentTransforms.clear();m_compositionBounds.clear();
 m_curveHover={};m_curveGraph={};m_curvePreviewRendering=false;m_cutAudition={};m_fadeDragLayer=-1;m_fadeBefore.clear();
 m_layerDrag=TimeEdit::None;m_effectDrag=TimeEdit::None;m_rowDragLayer=-1;m_autoDrag={};
 m_exportCompletion.cancel();m_lastPostAtMs=-1;
 m_masterWaveformDirty=true;m_dirty=false;m_changedSinceSnapshot=false;
 if(audioChanged)m_audioAttempted=false;
 m_status=uiText("Visualizer project loaded");
}
bool VisualizerEditor::readDocumentUnchecked(const std::string& text) {
    try {
        const nlohmann::json root = nlohmann::json::parse(text);
        if (!root.is_object() || (root.value("version", 0) < 2 || root.value("version", 0) > 13) ||
            root.value("documentType", std::string()) !=
                "standalone-music-visualizer") return false;
        // Validate the new event graph before clearing the current document.
        const auto patterns = root.contains("patternProject")
            ? viz::readPatternsJson(root["patternProject"]) : viz::PatternProject{};
        viz::MediaLibrary media;
        if(root.contains("mediaLibrary")) {
            const auto& entries=root["mediaLibrary"];
            if(!entries.is_array() || entries.size()>viz::MediaLibrary::maxEntries) return false;
            for(const auto& entry:entries) {
                std::string source=entry.at("source").get<std::string>();
                const bool video=entry.at("video").get<bool>();
                const auto relative=entry.value("relative",std::string());
                std::error_code ec;
                if(!relative.empty() && !fs::is_regular_file(fs::u8path(source),ec)) {
                    const auto path=(m_projectPath.parent_path()/fs::u8path(relative)).lexically_normal();
                    ec.clear(); if(fs::is_regular_file(path,ec)) source=path.u8string();
                }
                if(!media.remember(source,video)) return false;
            }
        }
        if(root.contains("layers")) {
            std::vector<viz::SceneNode> nodes;
            for(const auto& item:root["layers"]) nodes.push_back({item.value("id",0),item.value("parentGroupId",-1),item.value("type",0)==int(LayerType::Group)});
            const auto problem=viz::validateSceneGraph(nodes);
            if(!problem.empty()) {m_status=problem;return false;}
            std::unordered_map<int,bool> domains;
            for(const auto& item:root["layers"]) domains[item.value("id",0)]=item.value("type",0)==int(LayerType::Audio) ||
                (item.value("type",0)==int(LayerType::Group) && item.value("audioGroup",false));
            for(const auto& item:root["layers"]) {
                const int parent=item.value("parentGroupId",-1);
                if(parent>=0 && domains[parent]!=domains[item.value("id",0)]) {
                    m_status=uiText("Audio and video layers need separate groups.");return false;
                }
            }
        }
        resetProject(m_durationMs, false);
        m_patterns = patterns;
        m_mediaLibrary=std::move(media);
        if (root.contains("looseSheets") && root["looseSheets"].is_array())
            for (const auto& entry : root["looseSheets"])
                if (entry.is_string() && m_looseSheets.size() < 256) m_looseSheets.push_back(entry.get<std::string>());
        const int documentRevision = root.value("revision", 2);
        const nlohmann::json canvas = root.value("canvas", nlohmann::json::object());
        m_canvasWidth = std::max(64, canvas.value("width", 1280));
        m_canvasHeight = std::max(64, canvas.value("height", 720));
        if (canvas.contains("background"))
            m_background = jsonColor(canvas["background"], m_background);
        m_masterOpacity = root.value("masterOpacity", 1.0f);
        m_cameraDistance = std::clamp(root.value("cameraDistance", 0.0f), 0.0f, 20000.0f);
        m_orderedEffects = root.value("orderedEffects",false);
        restoreExportOptions(root.value("exportSettings", nlohmann::json::object()).dump());
        if(root.contains("layers")) for(const auto& item:root["layers"])
            if(item.value("type",0)==int(LayerType::Group)) m_orderedEffects=true;
        if (root.contains("tempo") && root["tempo"].is_object()) {
            const nlohmann::json& tempo = root["tempo"];
            m_tempoManual = tempo.value("manual", false);
            m_tempoManualBpm = std::clamp(tempo.value("bpm", 120.0f), 20.0f, 400.0f);
            m_tempoManualOffsetMs = std::clamp(tempo.value("offsetMs", 0.0f), -60000.0f, 600000.0f);
            if (!std::isfinite(m_tempoManualBpm)) m_tempoManualBpm = 120.0f;
            if (!std::isfinite(m_tempoManualOffsetMs)) m_tempoManualOffsetMs = 0.0f;
        }
        ++m_effectHistoryRevision; m_curveGraph.fit=true;
        m_documentName = root.value("documentName",
            root.value("song", std::string(uiText("Untitled visualizer"))));
        m_fitDurationToContent = root.value("followAudioDuration", true);
        m_exportRangeSet = false;
        m_exportInMs = 0.0f;
        m_exportOutMs = 0.0f;
        if (root.contains("exportRange") && root["exportRange"].is_object()) {
            const nlohmann::json& range = root["exportRange"];
            m_exportRangeSet = range.value("set", false);
            m_exportInMs = std::max(0.0f, range.value("inMs", 0.0f));
            const float savedOut=range.value("outMs",0.0f);
            // An unset range is still document state. Do not turn its 0 into
            // 100 on load/undo, which makes a restored snapshot differ.
            m_exportOutMs=std::max(m_exportRangeSet ? m_exportInMs+100.0f : 0.0f,
                                   std::isfinite(savedOut) ? savedOut : 0.0f);
        }
        m_audioSongId = root.value("audioSongId", std::string());
        m_audioDifficulty = root.value("audioDifficulty", std::string());
        m_audioLabel = root.value("audioLabel", std::string());
        restoreDocumentAudio(root.dump());
        // Un documento de la version de hace un rato guardaba carpetas
        // enlazadas: se traen al almacen y ya no hace falta la carpeta.
        // Legacy font imports run only after the complete document commits.
        m_audioWantsInstrumental = root.value("audioInstrumental", true);
        m_audioWantsVocals = root.value("audioVocals", true);
        if (!m_fitDurationToContent)
            m_durationMs = std::max(1000.0, root.value("durationMs", m_durationMs));
        if (root.contains("markers") && root["markers"].is_array()) {
            for (const auto& raw : root["markers"]) {
                TimelineMarker marker;
                marker.id = raw.value("id", m_nextId++);
                m_nextId = std::max(m_nextId, marker.id + 1);
                marker.atMs = std::clamp(raw.value("atMs", 0.0f), 0.0f,
                                         static_cast<float>(m_durationMs));
                marker.name = raw.value("name", std::string(uiText("Marker")));
                if (raw.contains("color"))
                    marker.color = jsonColor(raw["color"], marker.color);
                m_markers.push_back(std::move(marker));
            }
            std::sort(m_markers.begin(), m_markers.end(),
                      [](const TimelineMarker& a, const TimelineMarker& b) {
                          return a.atMs < b.atMs;
                      });
        }
        if (root.contains("channels") && root["channels"].is_array()) {
            for (std::size_t index = 0;
                 index < m_channels.size() && index < root["channels"].size(); ++index) {
                const auto& item = root["channels"][index];
                m_channels[index].name = item.value("name", m_channels[index].name);
                m_channels[index].enabled = item.value("enabled", true);
                m_channels[index].opacity = item.value("opacity", 1.0f);
            }
        }
        // Un vinculo con datos rotos no entra: una propiedad fuera de rango
        // o un numero que no es numero valdria un golpe en un sitio sin sentido.
        const auto loadLinks = [](const nlohmann::json& owner, int propertyCount) {
            std::vector<PatternLink> links;
            if (!owner.contains("patternLinks") || !owner["patternLinks"].is_array()) return links;
            for (const auto& raw : owner["patternLinks"]) {
                if (!raw.is_object()) continue;
                PatternLink link;
                link.property = raw.value("property", -1);
                link.patternId = raw.value("patternId", -1);
                link.lane = raw.value("lane", -1);
                link.amount = raw.value("amount", 0.0f);
                link.attackMs = std::max(1.0f, raw.value("attackMs", 16.0f));
                link.decayMs = std::max(1.0f, raw.value("decayMs", 240.0f));
                if (link.property < 0 || link.property >= propertyCount) continue;
                if (!std::isfinite(link.amount) || !std::isfinite(link.attackMs) ||
                    !std::isfinite(link.decayMs)) continue;
                links.push_back(link);
            }
            return links;
        };
        const auto loadEffect = [&](const nlohmann::json& raw) {
            Effect effect;
            effect.id = raw.value("id", m_nextId++);
            m_nextId = std::max(m_nextId, effect.id + 1);
            effect.type = static_cast<EffectType>(std::clamp(
                raw.value("type", 0), 0,
                fxLastType()));
            effect.name = raw.value("name", std::string(effectTypeName(
                static_cast<int>(effect.type))));
            effect.enabled = raw.value("enabled", true);
            effect.contentClock=viz::readContentClock(raw.value("contentClock",nlohmann::json::object()));
            effect.regionMask=viz::loadMask(raw.value("regionMask",nlohmann::json::object()));
            if(effect.regionMask.mode && (effect.regionMask.mode<3 || !m_orderedEffects || fxOf(effect.type).kind!=FxKind::Post || effect.type==EffectType::Feedback))
                throw std::runtime_error("Unsupported effect region mask");
            effect.refined=raw.value("refined",false);
            effect.parameterAudio=viz::loadParameterAudio(raw.value("parameterAudio",nlohmann::json::array()));
            effect.animateColor=raw.value("animateColor",false);
            effect.bloomMultipass=raw.value("bloomMultipass",false);
            effect.blurNormalized=raw.value("blurNormalized",false);
            effect.particleEngine=raw.value("particleEngine",false);effect.particleContinuous=raw.value("particleContinuous",true);
            effect.particleLife=std::clamp(raw.value("particleLife",1.5f),.05f,10.f);
            effect.particleDamping=std::clamp(raw.value("particleDamping",.6f),0.f,10.f);
            effect.particleRadius=std::clamp(raw.value("particleRadius",12.f),0.f,2000.f);
            effect.particleSeed=std::clamp(raw.value("particleSeed",1),0,1000000);
            effect.particleDesign=viz::readParticleDesign(raw);
            effect.startMs = raw.value("startMs", 0.0f);
            effect.endMs = raw.value("endMs", static_cast<float>(m_durationMs));
            effect.amount = raw.value("amount", 12.0f);
            effect.speed = raw.value("speed", 8.0f);
            // `params` manda si esta; si no, los dos nombres viejos. Un
            // documento anterior no trae `params` y sale exactamente igual.
            effect.params[0] = raw.value("parameterA", 0.0f);
            effect.params[1] = raw.value("parameterB", 0.0f);
            if (raw.contains("params") && raw["params"].is_array())
                for (std::size_t at = 0;
                     at < raw["params"].size() && at < effect.params.size(); ++at)
                    if (raw["params"][at].is_number())
                        effect.params[at] = raw["params"][at].get<float>();
            if (raw.contains("color"))
                effect.color = jsonColor(raw["color"], effect.color);

            // Ausentes en un proyecto anterior = comportamiento anterior. En
            // especial Pulse conserva su seno libre en vez de convertirse a
            // escondidas en el pulso musical nuevo al abrir un .fmlviz viejo.
            effect.beatSync = raw.value("beatSync", false);
            effect.beatsPerCycle = std::max(0.0625f,
                raw.value("beatsPerCycle", 1.0f));
            effect.phaseBeats = raw.value("phaseBeats", 0.0f);
            // Los .fmlviz anteriores no traen envolvente. Los valores por
            // defecto son los del golpe seco, que es lo que aquellos intentaban
            // hacer con la forma de compas.
            effect.attackMs = std::max(1.0f, raw.value("attackMs", 16.0f));
            effect.triggerLaneId = raw.value("triggerLaneId", -1);
            effect.patternId = raw.value("patternId", -1);
            effect.patternLane = raw.value("patternLane", -1);
            effect.patternLinks = loadLinks(raw, static_cast<int>(EffectProperty::Count));
            effect.decayMs = std::max(1.0f, raw.value("decayMs", 240.0f));
            effect.audioWeight = std::clamp(
                raw.value("audioWeight", 0.55f), 0.0f, 1.0f);
            effect.waveform = static_cast<EffectWaveform>(std::clamp(
                raw.value("waveform", 0), 0,
                static_cast<int>(EffectWaveform::Square)));
            effect.audioBand = static_cast<EffectAudioBand>(std::clamp(
                raw.value("audioBand", 0), 0,
                static_cast<int>(EffectAudioBand::Treble)));
            effect.audioThreshold = std::clamp(
                raw.value("audioThreshold", 0.12f), 0.0f, 1.0f);
            effect.audioGain = std::max(0.0f,
                raw.value("audioGain", 1.0f));
            if (raw.contains("keys") && raw["keys"].is_array())
                for (const auto& entry : raw["keys"]) {
                    EffectKeyframe key;
                    key.property = static_cast<EffectProperty>(std::clamp(
                        entry.value("property", 0), 0,
                        static_cast<int>(EffectProperty::Count) - 1));
                    key.atMs = entry.value("atMs", 0.0f);
                    key.amount = entry.value("value",
                        entry.value("amount",
                            staticEffectProperty(effect, key.property)));
                    key.easing = std::clamp(entry.value("easing", 0),
                                            0, kEasingCount - 1);
                    if (entry.contains("curve") && entry["curve"].is_array() &&
                        entry["curve"].size() >= 4)
                        for (std::size_t handle = 0; handle < 4; ++handle)
                            if (entry["curve"][handle].is_number())
                                key.curve[handle] =
                                    entry["curve"][handle].get<float>();
                    effect.keys.push_back(key);
                }
            // Un documento anterior a la revision 3 guardaba un eje 0/1/2:
            // se convierte a su par X/Y, al mismo dibujo exacto. Va DESPUES de
            // las claves porque ademas las del eje viejo se descartan.
            if (documentRevision < 3) migrateAxisToPair(effect);
            return effect;
        };
        m_triggerLanes.clear();
        if (root.contains("triggerLanes") && root["triggerLanes"].is_array()) {
            for (const auto& raw : root["triggerLanes"]) {
                TriggerLane lane;
                lane.id = raw.value("id", -1);
                lane.name = raw.value("name", std::string());
                if (raw.contains("atMs") && raw["atMs"].is_array())
                    for (const auto& at : raw["atMs"])
                        if (at.is_number()) lane.atMs.push_back(at.get<float>());
                // Se ordenan al abrir aunque vinieran ordenados: la busqueda
                // del ultimo disparo es binaria y da igual quien escribio el
                // documento.
                std::sort(lane.atMs.begin(), lane.atMs.end());
                if (lane.id >= 0) m_triggerLanes.push_back(std::move(lane));
                m_nextId = std::max(m_nextId, lane.id + 1);
            }
        }
        m_automationClips.clear();
        if (root.contains("automationClips") &&
            root["automationClips"].is_array()) {
            for (const auto& raw : root["automationClips"]) {
                AutomationClip clip;
                clip.layerId = raw.value("layerId", -1);
                clip.effectId = raw.value("effectId", -1);
                clip.property = static_cast<EffectProperty>(std::clamp(
                    raw.value("property",0),0,static_cast<int>(EffectProperty::Count)-1));
                // `paramProperty` recorta a la serie de parametros, asi que
                // `Amount` -que es el 0 y NO es de la serie- se recupera a
                // mano. Sin esto, un carril de intensidad se abriria como
                // carril del primer parametro propio.
                if (raw.value("property", 0) == 0)
                    clip.property = EffectProperty::Amount;
                clip.muted = raw.value("muted", false);
                if (clip.effectId >= 0) m_automationClips.push_back(clip);
            }
        }
        // El espacio NO se lee del documento. Se guardo durante un tiempo
        // como propiedad suya, y abrir un proyecto viejo con el interruptor
        // puesto te cambiaba a avanzado aunque estuvieras en basico -y
        // deshacer, que reconstruye el documento, tambien-. Es una
        // preferencia de quien edita y vive en el almacen del visualizador.
        m_advancedIntroOpen=false;
        if (root.contains("masterEffects") && root["masterEffects"].is_array()) {
            for (const auto& raw : root["masterEffects"])
                m_masterEffects.push_back(loadEffect(raw));
        }
        if (root.contains("layers") && root["layers"].is_array()) {
            for (const auto& item : root["layers"]) {
                Layer layer;
                layer.id = item.value("id", m_nextId++);
                layer.parentGroupId=item.value("parentGroupId",-1);
                m_nextId = std::max(m_nextId, layer.id + 1);
                // El tope sale del enum, no de un numero escrito aqui.
                layer.type = static_cast<LayerType>(std::clamp(
                    item.value("type", 0), 0,
                    static_cast<int>(LayerType::Count) - 1));
                layer.audioGroup=layer.type==LayerType::Group && item.value("audioGroup",false);
                layer.compound=layer.type==LayerType::Group && item.value("compound",false);
                layer.mask=viz::loadMask(item.value("mask",nlohmann::json::object()));
                layer.videoTime=viz::loadVideoTime(item.value("videoTime",nlohmann::json::object()));
                layer.clipMotion=viz::loadClipMotion(item.value("clipMotion",nlohmann::json::object()));
                layer.transition=viz::loadClipTransition(item.value("transition",nlohmann::json::object()));
                layer.parameterAudio=viz::loadParameterAudio(item.value("parameterAudio",nlohmann::json::array()));
                layer.maskOnly=item.value("maskOnly",false);
                layer.videoFadeClock=viz::readContentClock(item.value("videoFadeClock",nlohmann::json::object()));
                layer.audioFadeClock=viz::readContentClock(item.value("audioFadeClock",nlohmann::json::object()));
                layer.compoundFixedEnvelope=layer.type==LayerType::Group && item.value("compoundFixedEnvelope",false);
                layer.compoundEnvelopeStartMs=item.value("compoundEnvelopeStartMs",0.f);
                layer.compoundEnvelopeEndMs=item.value("compoundEnvelopeEndMs",0.f);
                if(layer.compoundFixedEnvelope && (!std::isfinite(layer.compoundEnvelopeStartMs) || !std::isfinite(layer.compoundEnvelopeEndMs) || layer.compoundEnvelopeEndMs<=layer.compoundEnvelopeStartMs)) return false;
                layer.name = item.value("name", std::string(layerTypeName(
                    static_cast<int>(layer.type))));
                layer.source = item.value("source", std::string());
                // Prefer the document-relative copy, even if the old absolute
                // copy still exists after duplicating a project folder.
                {
                    const std::string relative = item.value("sourceRelative", std::string());
                    if (!relative.empty() && !m_projectPath.empty() &&
                        std::filesystem::u8path(relative).is_relative()) {
                        const std::filesystem::path resolved =
                            m_projectPath.parent_path() / std::filesystem::u8path(relative);
                        std::error_code ec;
                        if (std::filesystem::is_regular_file(resolved, ec))
                            layer.source = resolved.lexically_normal().u8string();
                    }
                }
                layer.text = item.value("text", std::string());
                layer.fontSource = item.value("font", std::string());
                layer.channel = std::clamp(item.value("channel", 0), 0, 3);
                layer.visible = item.value("visible", true);
                layer.locked = item.value("locked", false);
                layer.autoFit = item.value("autoFit", false);
                layer.canvasAnchor=std::clamp(item.value("canvasAnchor",0),0,9);
                layer.noteScrollSpeed = item.value("noteScrollSpeed", 0.0f);
                layer.textLetterSpacing = item.value("textLetterSpacing", 0.0f);
                layer.textAlign = item.value("textAlign", 0);
                layer.textFieldWidth = item.value("textFieldWidth", 0.0f);
                layer.textWordWrap = item.value("textWordWrap", true);
                layer.textBorderStyle = item.value("textBorderStyle", 2);
                layer.textBorderSize = item.value("textBorderSize", 0.0f);
                layer.textBorderQuality = item.value("textBorderQuality", 1.0f);
                if (item.contains("textBorderColor"))
                    layer.textBorderColor = jsonColor(item["textBorderColor"],
                                                      layer.textBorderColor);
                layer.textLineHeight = item.value("textLineHeight", 1.0f);
                layer.textBold = item.value("textBold", 0.0f);
                layer.textItalic = item.value("textItalic", 0.0f);
                layer.textCase = std::clamp(item.value("textCase", 0), 0, 3);
                layer.textShadow = item.value("textShadow", false);
                layer.textShadowX = item.value("textShadowX", 4.0f);
                layer.textShadowY = item.value("textShadowY", 4.0f);
                layer.textShadowBlur = item.value("textShadowBlur", 3.0f);
                if (item.contains("textShadowColor"))
                    layer.textShadowColor = jsonColor(item["textShadowColor"], layer.textShadowColor);
                layer.textGradientSet = item.value("textGradientSet", false);
                if (item.contains("textGradientColor"))
                    layer.textGradientColor = jsonColor(item["textGradientColor"], layer.textGradientColor);
                layer.textBoxSet = item.value("textBoxSet", false);
                layer.textShapeEnabled=item.value("textShapeEnabled",false);
                if(item.contains("textShape") && item["textShape"].is_array()) for(size_t i=0;i<std::min<size_t>(8,item["textShape"].size());++i) {
                    if(item["textShape"][i].is_number()) {const auto& spec=viz::textShapeParams()[i];const float v=item["textShape"][i].get<float>();layer.textShape[i]=std::isfinite(v) ? std::clamp(v,spec.min,spec.max) : spec.initial;}
                }
                layer.textDepthAngle=item.value("textDepthAngle",45.f);
                if(!std::isfinite(layer.textDepthAngle)) layer.textDepthAngle=45;
                if(item.contains("textDepthColor")) layer.textDepthColor=jsonColor(item["textDepthColor"],layer.textDepthColor);
                if (item.contains("textBoxColor"))
                    layer.textBoxColor = jsonColor(item["textBoxColor"], layer.textBoxColor);
                layer.textBoxPadding = item.value("textBoxPadding", 10.0f);
                if (item.contains("gradientColor"))
                    layer.gradientColor = jsonColor(item["gradientColor"],
                                                        layer.gradientColor);
                layer.gradientAngle = item.value("gradientAngle", 90.0f);
                layer.gradientDriftHz = item.value("gradientDriftHz", 0.0f);
                layer.gradientFog = item.value("gradientFog", 0.0f);
                layer.flipX = item.value("flipX", false);
                layer.flipY = item.value("flipY", false);
                layer.fadeInMs = item.value("fadeInMs", 0.0f);
                layer.fadeInCurve=std::clamp(item.value("fadeInCurve",0),0,3);
                layer.fadeOutCurve=std::clamp(item.value("fadeOutCurve",0),0,3);
                layer.audioFadeInCurve=std::clamp(item.value("audioFadeInCurve",0),0,3);
                layer.audioFadeOutCurve=std::clamp(item.value("audioFadeOutCurve",0),0,3);
                layer.audioMuted = item.value("audioMuted", false);
                layer.audioPan = std::clamp(item.value("audioPan", 0.0f), -1.0f, 1.0f);
                layer.audioFadeInMs = item.value("audioFadeInMs", 0.0f);
                layer.audioFadeOutMs = item.value("audioFadeOutMs", 0.0f);
                layer.patternLinks = loadLinks(item, static_cast<int>(LayerProperty::Count));
                layer.clipColorSet = item.value("clipColorSet", false);
                if (item.contains("clipColor")) layer.clipColor = jsonColor(item["clipColor"], layer.clipColor);
                layer.fadeOutMs = item.value("fadeOutMs", 0.0f);
                layer.startMs = item.value("startMs", 0.0f);
                layer.endMs = item.value("endMs", static_cast<float>(m_durationMs));
                layer.x = item.value("x", 640.0f);
                layer.y = item.value("y", 360.0f);
                layer.scaleX = item.value("scaleX", 1.0f);
                layer.scaleY = item.value("scaleY", 1.0f);
                // Los documentos anteriores no tenian interruptor. Si ya
                // guardaban escalas distintas se conservan y aparecen
                // desbloqueadas; forzarlas iguales al abrir cambiaria un
                // encuadre existente sin permiso. Toda capa nueva nace ligada.
                layer.scaleLinked = item.contains("scaleLinked")
                    ? item.value("scaleLinked", true)
                    : std::abs(layer.scaleX - layer.scaleY) <= 0.0001f;
                layer.rotation = item.value("rotation", 0.0f);
                layer.tiltX = item.value("tiltX", 0.0f);
                layer.tiltY = item.value("tiltY", 0.0f);
                layer.depth = item.value("depth", 0.0f);
                layer.opacity = item.value("opacity", 1.0f);
                layer.fontSize = item.value("fontSize", 64.0f);
                if (item.contains("color")) layer.color = jsonColor(item["color"], layer.color);
                if (item.contains("uv") && item["uv"].is_array() && item["uv"].size() >= 4) {
                    layer.uv0x = item["uv"][0].get<float>();
                    layer.uv0y = item["uv"][1].get<float>();
                    layer.uv1x = item["uv"][2].get<float>();
                    layer.uv1y = item["uv"][3].get<float>();
                }
                if (item.contains("natural") && item["natural"].is_array() &&
                    item["natural"].size() >= 2) {
                    layer.naturalWidth = item["natural"][0].get<float>();
                    layer.naturalHeight = item["natural"][1].get<float>();
                }
                layer.spectrumBandCount = std::clamp(item.value("spectrumBands", 48), 8, 128);
                layer.spectrumSensitivity = item.value("spectrumSensitivity", 1.65f);
                layer.spectrumSmoothing = std::clamp(item.value("spectrumSmoothing", 0.82f),
                                                     0.0f, 0.98f);
                layer.spectrumMirror = item.value("spectrumMirror", false);
                layer.modAssetId = item.value("modAssetId", std::string());
                layer.animation = item.value("animation", std::string("idle"));
                layer.noteLinked = item.value("noteLinked", false);
                layer.boundStrumLine = item.value("boundStrumLine", -1);
                layer.boundCharacter = item.value("boundCharacter", -1);
                layer.noteHoldMs = item.value("noteHoldMs", 180.0f);
                layer.noteLookAheadMs = item.value("noteLookAheadMs", 1600.0f);
                layer.noteDownscroll = item.value("noteDownscroll", false);
                if (item.contains("animationCues") && item["animationCues"].is_array()) {
                    for (const auto& raw : item["animationCues"]) {
                        const std::string animation = raw.value("animation", std::string());
                        if (!animation.empty())
                            layer.animationCues.push_back({raw.value("atMs", 0.0f), animation});
                    }
                    std::sort(layer.animationCues.begin(), layer.animationCues.end(),
                        [](const AnimationCue& a, const AnimationCue& b) {
                            return a.atMs < b.atMs;
                        });
                }
                if (item.contains("keys") && item["keys"].is_array()) {
                    for (const auto& raw : item["keys"]) {
                        Keyframe key;
                        key.atMs = raw.value("atMs", 0.0f);
                        key.x = raw.value("x", layer.x); key.y = raw.value("y", layer.y);
                        key.scaleX = raw.value("scaleX", layer.scaleX);
                        key.scaleY = raw.value("scaleY", layer.scaleY);
                        key.rotation = raw.value("rotation", layer.rotation);
                        key.opacity = raw.value("opacity", layer.opacity);
                        key.fontSize = raw.value("fontSize", layer.fontSize);
                        if (raw.contains("color")) key.color = jsonColor(raw["color"], layer.color);
                        key.easing = std::clamp(raw.value("easing", 0), 0, 3);
                        layer.keys.push_back(key);
                    }
                }
                layer.volume = item.value("volume", 1.0f);
                if (item.contains("tracks") && item["tracks"].is_object())
                    for (auto entry = item["tracks"].begin();
                         entry != item["tracks"].end(); ++entry) {
                        const std::size_t index =
                            static_cast<std::size_t>(std::stoull(entry.key()));
                        if (index >= layer.tracks.size()) continue;
                        for (const auto& rawKey : entry.value()) {
                            PropertyKey key;
                            key.atMs = rawKey.value("atMs", 0.0f);
                            key.value = rawKey.value("value", 0.0f);
                            key.easing = std::clamp(rawKey.value("easing", 0),
                                                    0, kEasingCount - 1);
                            if (rawKey.contains("curve") && rawKey["curve"].is_array() &&
                                rawKey["curve"].size() >= 4)
                                for (std::size_t handle = 0; handle < 4; ++handle)
                                    if (rawKey["curve"][handle].is_number())
                                        key.curve[handle] =
                                            rawKey["curve"][handle].get<float>();
                            layer.tracks[index].keys.push_back(key);
                        }
                        std::sort(layer.tracks[index].keys.begin(),
                                  layer.tracks[index].keys.end(),
                                  [](const PropertyKey& a, const PropertyKey& b) {
                                      return a.atMs < b.atMs;
                                  });
                    }
                // Un proyecto del modelo anterior se reparte al abrirlo.
                migrateLegacyKeys(layer);
                layer.audioTrack = item.value("audioTrack", -1);
                layer.track = item.value("track", -1);
                // Un documento anterior no lo trae: sus clips sonaban lo que
                // habia debajo, y asi se quedan.
                layer.audioSourceMs = item.value("audioSourceMs", layer.startMs);
                layer.blend = static_cast<BlendMode>(
                    std::clamp(item.value("blend", 0), 0, 3));
                layer.spectrumStyle = static_cast<SpectrumStyle>(
                    std::clamp(item.value("spectrumStyle", 0), 0, 9));
                layer.spectrumTimelineResponse=item.value("spectrumTimelineResponse",false);
                layer.spectrumSourceMode=std::clamp(item.value("spectrumSourceMode",0),0,2);
                layer.spectrumSourceIds=item.value("spectrumSourceIds",std::array<int,2>{{-1,-1}});
                layer.spectrumSourceGains=item.value("spectrumSourceGains",std::array<float,2>{{1,1}});
                for(float& gain:layer.spectrumSourceGains) gain=std::isfinite(gain) ? std::clamp(gain,0.f,2.f) : 1.f;
                layer.spectrumNoiseFloor=std::clamp(item.value("spectrumNoiseFloor",0.f),0.f,.5f);
                layer.spectrumLowBand=std::clamp(item.value("spectrumLowBand",0.f),0.f,.99f);
                layer.spectrumHighBand=std::clamp(item.value("spectrumHighBand",1.f),layer.spectrumLowBand+.01f,1.f);
                if (layer.spectrumStyle == SpectrumStyle::OrbitPulseRing &&
                    (layer.name == "Filmora Rotating Ring" ||
                     layer.name == "Aro giratorio Filmora"))
                    layer.name = uiText("Orbit Pulse Ring");
                // Un documento de antes no trae la marca, y de esos NO se
                // sabe si estan ajustados. Se asume que si: equivocarse hacia
                // «ajustado» deja un boton que solo cambia el dibujo -y la
                // casilla al lado devuelve los numeros-, mientras que
                // equivocarse al reves borra trabajo sin preguntar.
                layer.spectrumTuned = item.value("spectrumTuned", true);
                layer.spectrumTilt = item.value("spectrumTilt", 3.0f);
                layer.spectrumPeakHold = item.value("spectrumPeakHold", true);
                layer.spectrumPeakFall = item.value("spectrumPeakFall", 0.55f);
                layer.spectrumGradient = item.value("spectrumGradient", true);
                layer.spectrumRadius = item.value("spectrumRadius", 0.34f);
                layer.spectrumBarWidth = item.value("spectrumBarWidth", 0.68f);
                layer.spectrumLineWidth = item.value("spectrumLineWidth", 3.0f);
                layer.spectrumMinimum = item.value("spectrumMinimum", 0.03f);
                layer.spectrumAngleDeg = item.value("spectrumAngleDeg", -90.0f);
                layer.spectrumAutoRotate = item.value("spectrumAutoRotate", false);
                layer.spectrumRotateSpeed = item.value("spectrumRotateSpeed", 12.0f);
                layer.spectrumArcDegrees = item.value("spectrumArcDegrees", 280.0f);
                layer.spectrumGlow = item.value("spectrumGlow", 0.0f);
                layer.spectrumReverse = item.value("spectrumReverse", false);
                if (item.contains("spectrumPeakColor"))
                    layer.spectrumPeakColor = jsonColor(item["spectrumPeakColor"],
                                                        layer.spectrumPeakColor);
                layer.oscilloscopeSpanMs = std::clamp(
                    item.value("oscilloscopeSpanMs", 42.0f), 2.0f, 500.0f);
                layer.oscilloscopeGain = std::clamp(
                    item.value("oscilloscopeGain", 0.82f), 0.01f, 8.0f);
                layer.oscilloscopePersistence = std::clamp(
                    item.value("oscilloscopePersistence", 0.64f), 0.0f, 1.0f);
                layer.oscilloscopeLineWidth = std::clamp(
                    item.value("oscilloscopeLineWidth", 2.0f), 0.5f, 12.0f);
                layer.oscilloscopeGrid = item.value("oscilloscopeGrid", true);
                layer.timelineExpanded = item.value("timelineExpanded", false);
                layer.groupCollapsed = item.value("groupCollapsed", false);
                layer.danceOnBeat = item.value("danceOnBeat", true);
                layer.danceEvery = std::clamp(item.value("danceEvery", 1), 1, 16);
                layer.characterTimingV2=item.value("characterTimingV2",false);layer.characterFitIdle=item.value("characterFitIdle",false);
                layer.characterBpm=std::clamp(item.value("characterBpm",0.f),0.f,400.f);
                layer.characterAnimationRate=std::clamp(item.value("characterAnimationRate",1.f),.1f,3.f);
                layer.danceBounce = item.value("danceBounce", 0.0f);
                layer.holdMs = item.value("holdMs", 260.0f);
                if (item.contains("effects") && item["effects"].is_array()) {
                    for (const auto& raw : item["effects"])
                        layer.effects.push_back(loadEffect(raw));
                }
                if (layer.type == LayerType::Video) {
                    layer.videoTexture = "fml-visualizer-video://" +
                                         std::to_string(layer.id);
                    layer.videoDurationMs = item.value("videoDurationMs", 0.0);
                }
                if (layer.type == LayerType::Text)
                    layer.textTexture = "fml-visualizer-text://" +
                                        std::to_string(layer.id);
                if(layer.type==LayerType::Image || layer.type==LayerType::Video)
                    m_mediaLibrary.remember(layer.source,layer.type==LayerType::Video);
                m_layers.push_back(std::move(layer));
            }
        }
        if (!m_layers.empty()) selectLayer(0);
        m_masterWaveformDirty = true;
        m_dirty = false;
        m_status = uiText("Visualizer project loaded");
        return true;
    } catch (const std::exception& error) {
        m_status = std::string(uiText("Could not load visualizer project")) + ": " + error.what();
        return false;
    }
}

} // namespace fml
