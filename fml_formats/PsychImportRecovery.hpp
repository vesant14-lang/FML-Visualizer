// Repair older imports from their recorded source, without replacing charts,
// characters or events. Planning is read-only; the UI applies it via SafeWriter.
#pragma once
#include "PsychSongAudio.hpp"
#include "ChartExchange.hpp"
#include "CodenameChart.hpp"
#include "PsychStageSource.hpp"
#include "PsychCharacter.hpp"
#include "PsychXmlModchart.hpp"
#include "PsychBehaviorSource.hpp"
#include "../fml_adapters/CodenameSongAuthor.hpp"
#include "../fml_core/Model.hpp"
#include "../fml_io/Vfs.hpp"
#include <cmath>
#include <map>
#include <set>
#include <tuple>

namespace fml {
inline std::string psychSingerBridge() {
    return R"HX(// Generated Psych singer routing. Original scripts are preserved separately.
function fmlRouteSinger(event) {
    if (event.note == null || !event.note.extra.exists("fmlSingerLine")) return;
    var target = event.note.extra.get("fmlSingerLine");
    if (target >= 0 && target < strumLines.members.length) {
        var line = strumLines.members[target];
        if (line != null && line.characters != null) event.characters = line.characters;
    }
}
function onNoteHit(event) { fmlRouteSinger(event); }
function onPlayerMiss(event) { fmlRouteSinger(event); }
)HX";
}
// Las canciones YA instaladas que piden un escenario que no esta.
//
// Hasta ahora esto solo se descubria jugando: el motor cae al escenario de
// repuesto y el exportador a V-Slice escribe `mainStage`, y ninguna de las dos
// cosas dice de donde viene. Se mira a peticion y no al indexar porque hay que
// leer los charts enteros -10 MB en un proyecto mediano- y la mayoria de las
// veces no hace falta.
struct MissingStage {
    std::string song, difficulty, stage;
    bool recoverable = false;   // hay inventario Psych con el que reconstruirlo
};

inline std::vector<MissingStage> psychMissingStages(const Vfs& vfs,
        const std::vector<SongEntry>& songs) {
    std::vector<MissingStage> out;
    for (const SongEntry& song : songs) {
        const bool recoverable =
            vfs.exists("psych-scripts/songs/" + song.id + "/manifest.json");
        for (const std::string& difficulty : song.difficulties) {
            const std::string path = song.sourcePath + "/charts/" + difficulty + ".json";
            const auto text = vfs.readText(path);
            if (!text) continue;
            DiagnosticSink ignored;
            const auto chart = parseCodenameChart(*text,path,{},ignored);
            if (!chart) continue;
            const std::string stage = chart.value().stage;
            // Un chart sin escenario no es un fallo: el motor pone el suyo.
            if (stage.empty() || vfs.exists("data/stages/" + stage + ".xml")) continue;
            out.push_back(MissingStage{song.id,difficulty,stage,recoverable});
        }
    }
    return out;
}

struct PsychRecoveryPlan {
    struct Audio { std::string difficulty; psych::SongAudio source; };
    std::vector<Audio> audio;
    std::vector<std::pair<std::string,std::string>> textFiles;
    std::vector<std::pair<std::string,std::string>> behaviorFiles;
    std::map<std::string,std::optional<std::string>> behaviorBefore;
    std::vector<std::string> warnings;
    int routedNotes = 0;
    int restoredStages = 0, restoredModcharts = 0, restoredDefaults = 0;
};

inline std::map<std::string,std::filesystem::path> psychRecordedCharts(
        const std::string& manifestText, const std::vector<std::string>& difficulties,
        std::vector<std::string>& warnings) {
    namespace fs = std::filesystem;
    using json = nlohmann::json;
    std::map<std::string,fs::path> result;
    std::set<std::string> ambiguous;
    const auto manifest = json::parse(manifestText,nullptr,false,true);
    if (!manifest.is_object()) { warnings.push_back("No hay inventario Psych legible con las rutas originales."); return result; }
    auto add = [&](const std::string& diff, const fs::path& source) {
        if (std::find(difficulties.begin(),difficulties.end(),diff) == difficulties.end()) return;
        std::error_code ec;
        if (!fs::is_regular_file(source,ec)) { warnings.push_back("Origen no disponible: " + source.u8string()); return; }
        if (result.count(diff) && result[diff] != source) ambiguous.insert(diff);
        else result[diff] = source;
    };
    if (manifest.contains("charts") && manifest["charts"].is_array()) {
        for (const auto& item : manifest["charts"]) if (item.is_object() &&
                item.contains("difficulty") && item["difficulty"].is_string() &&
                item.contains("source") && item["source"].is_string())
            add(item["difficulty"], fs::u8path(item["source"].get<std::string>()));
    } else if (manifest.contains("files") && manifest["files"].is_array()) {
        // Old manifests only recorded the files. Recognize charts by structure,
        // then use the same difficulty inference as the regular importer.
        for (const auto& item : manifest["files"]) {
            if (!item.is_object() || !item.contains("source") || !item["source"].is_string()) continue;
            const auto source = fs::u8path(item["source"].get<std::string>());
            if (source.extension() != ".json") continue;
            const auto doc = json::parse(psych::read(source),nullptr,false,true);
            if (!doc.is_object() || !doc.contains("song") || !doc["song"].is_object() ||
                !doc["song"].contains("notes") || !doc["song"]["notes"].is_array()) continue;
            DiagnosticSink ignored;
            const auto parsed = importPsychEngineChart({source},ignored);
            if (parsed) for (const auto& chart : parsed.value().candidates) add(chart.difficulty,source);
        }
    }
    for (const auto& diff : ambiguous) { result.erase(diff); warnings.push_back("Origen ambiguo para " + diff + "; no se adivina."); }
    for (const auto& diff : difficulties) if (!result.count(diff) && !ambiguous.count(diff))
        warnings.push_back("No se pudo recuperar el chart original de " + diff + ".");
    return result;
}

inline PsychRecoveryPlan planPsychRecovery(const Vfs& vfs, const SongEntry& song,
                                           const std::filesystem::path& sourceMod = {},
                                           bool behaviorOnly = false) {
    PsychRecoveryPlan plan;
    std::string manifest = vfs.readText("psych-scripts/songs/" + song.id + "/manifest.json").value_or("");
    if (!sourceMod.empty() && psych::relativeKey(song.id)) {
        nlohmann::json files = nlohmann::json::array(); std::set<std::string> seen;
        for (const auto& root : psych::roots(psych::unwrap(sourceMod))) for (const auto& prefix : {"data/","data/songData/"}) {
            const auto folder = root / std::filesystem::u8path(std::string(prefix) + song.id);
            std::error_code ec;
            for (std::filesystem::directory_iterator it(folder,ec), end; it!=end && !ec; it.increment(ec)) {
                if (!it->is_regular_file(ec) || it->path().extension() != ".json") continue;
                if (!seen.insert(Vfs::toLower(it->path().filename().u8string())).second) continue;
                files.push_back({{"source",it->path().u8string()}});
            }
        }
        manifest = nlohmann::json({{"files",files}}).dump();
    }
    const auto sources = psychRecordedCharts(manifest,song.difficulties,plan.warnings);
    if (behaviorOnly) {
        namespace fs = std::filesystem;
        std::map<std::string,std::string> pending;
        std::map<std::string,std::string> stageDefinitions;
        std::map<std::string,std::vector<std::string>> stageKeys;
        std::set<std::string> blockedStages;
        auto queue = [&](const std::string& key, const std::string& bytes) {
            const auto found = pending.find(key);
            if (found != pending.end()) return found->second == bytes;
            pending[key] = bytes; plan.behaviorBefore[key] = vfs.readText(key); return true;
        };
        for (const auto& entry : sources) {
            const auto target = song.sourcePath + "/charts/" + entry.first + ".json";
            const auto saved = vfs.readText(target);
            if (!saved) continue;
            DiagnosticSink ignored;
            const auto native = parseCodenameChart(*saved,target,{},ignored);
            const auto original = importPsychEngineChart({entry.second},ignored);
            if (!native || !original || original.value().candidates.empty()) continue;
            const auto& chart = original.value().candidates.front().chart;
            auto roots = psych::roots(entry.second);
            const auto stageId = chart.stage.empty() ? psych::vanillaStage(song.id) : chart.stage;
            const auto nativeStage = native.value().stage;
            // Do not undo a stage deliberately chosen in the editor.
            if (nativeStage == stageId && psych::relativeKey(stageId) &&
                    !vfs.exists("data/stages/" + stageId + ".xml")) {
                auto stageSource = psych::resolve(roots,"stages/" + stageId + ".json");
                if (stageSource.empty()) stageSource = psych::resolve(roots,"stages/" + stageId + ".lua");
                auto imported = psych::loadStage(stageSource,{},chart.songId);
                if (!stageSource.empty() && imported) {
                    // El mismo doblado que en una importacion nueva. Sin esto,
                    // reparar un escenario lo devuelve con el personaje del
                    // jugador al doble de su propio offset -que es justo el
                    // fallo que la reparacion viene a quitar-.
                    if (!chart.player1.empty()) {
                        const auto characterJson =
                            psych::resolve(roots,"characters/" + chart.player1 + ".json");
                        if (!characterJson.empty()) {
                            const auto character =
                                importPsychCharacter(psych::read(characterJson),chart.player1);
                            if (character)
                                foldPlayerOffset(imported.value(),
                                                 character.value().character.position);
                        }
                    }
                    const auto files = psych::planStageFiles(imported.value(),
                        psych::roots(stageSource,{},imported.value().directory),stageId);
                    bool compatible = files.ok;
                    for (const auto& file : files.files) {
                        const auto existing = vfs.readText(file.first);
                        // Missing-stage recovery must not overwrite an existing
                        // texture/script, even if its old stage XML disappeared.
                        if ((vfs.exists(file.first) && (!existing || *existing != file.second)) ||
                            (pending.count(file.first) && pending[file.first] != file.second)) compatible = false;
                    }
                    if (compatible && !blockedStages.count(stageId)) {
                        if (!stageDefinitions.count(stageId)) {
                            ++plan.restoredStages;
                            for (const auto& warning : imported.value().warnings)
                                plan.warnings.push_back("Stage " + stageId + ": " + warning);
                        }
                        stageDefinitions[stageId] = files.files.back().second;
                        for (const auto& file : files.files) if (!vfs.exists(file.first) && queue(file.first,file.second)) stageKeys[stageId].push_back(file.first);
                    } else {
                        if (stageDefinitions.erase(stageId)) {
                            --plan.restoredStages;
                            for (const auto& key : stageKeys[stageId]) {
                                pending.erase(key); plan.behaviorBefore.erase(key);
                            }
                        }
                        blockedStages.insert(stageId);
                        plan.warnings.push_back("Stage " + stageId + ": " + (files.ok ? "recursos o variantes en conflicto; no se reemplazan." : files.report));
                    }
                } else plan.warnings.push_back("Stage ausente sin origen recuperable: " + stageId);
            }
            // Use the same engine scopes as new imports, including a variant's
            // song header and explicit per-difficulty manual associations.
            std::vector<fs::path> manual;
            std::set<fs::path> manuallyBound;
            const auto inventory = nlohmann::json::parse(manifest,nullptr,false,true);
            if (inventory.is_object() && inventory.contains("manualBehavior") && inventory["manualBehavior"].is_array())
                for (const auto& binding : inventory["manualBehavior"]) {
                    if (!binding.is_object() || !binding.contains("source") || !binding["source"].is_string() ||
                        !binding.contains("difficulty") || !binding["difficulty"].is_string()) continue;
                    const auto path = fs::u8path(binding["source"].get<std::string>());
                    manuallyBound.insert(path);
                    if (binding["difficulty"] == "" || binding["difficulty"] == entry.first) manual.push_back(path);
                }
            const auto bundle = psych::collectBundle(roots,{entry.second},song.id,manual);
            for (const auto& resource : bundle.files) {
                const auto source = fs::u8path(resource.first);
                if (psych::extensionLower(source) != ".xml") continue;
                const bool explicitMatch = std::find(manual.begin(),manual.end(),source) != manual.end();
                if (!explicitMatch && (manuallyBound.count(source) || !psych::behaviorBelongsToChart(source,entry.second))) continue;
                const auto xml = psych::read(source);
                // The legacy program was built from the source chart, before
                // saving Codename metadata separately. Match that exact clock.
                TimeMap timing; timing.build(chart);
                auto converted = psych::portXml(xml,timing,roots);
                if (!converted.recognized || !converted.complete) continue;
                bool shaderConflict = false;
                for (const auto& shader : converted.shaders) {
                    const auto frag = psych::resolve(roots,"shaders/" + shader + ".frag");
                    const auto installed = vfs.readText("shaders/" + shader + ".frag");
                    if (frag.empty() || !installed || *installed != psych::read(frag)) shaderConflict = true;
                }
                if (shaderConflict) { plan.warnings.push_back("Shaders ausentes o modificados; se conserva " + source.filename().u8string()); continue; }
                for (const auto& script : vfs.listFiles(song.sourcePath + "/scripts/" + entry.first,"hx",false)) {
                    const auto existing = vfs.readText(script.virtualPath);
                    if (!existing) continue;
                    bool recognized = false;
                    for (int unit = 0; unit < 4; ++unit) {
                        converted = psych::portXml(xml,timing,roots,static_cast<XmlDurationUnit>(unit));
                        if (isUntouchedLegacyXmlPort(*existing,converted.hscript)) { recognized = true; break; }
                        if (!isUntouchedLegacyXmlPort(*existing,converted.legacyHscript)) continue;
                        if (queue(script.virtualPath,converted.hscript)) ++plan.restoredModcharts;
                        recognized = true; break;
                    }
                    if (!recognized) {
                        if (existing->find("// FML: XML shader timeline converted to Codename.") != std::string::npos)
                            plan.warnings.push_back("Se conserva " + script.virtualPath + ": su contenido no coincide con una traduccion original sin editar.");
                        continue;
                    }
                    for (const auto& item : psych::xmlShaderDefaults(roots,converted.shaders)) {
                        const auto key = "shaders/" + item.first + ".txt";
                        if (!vfs.exists(key) && !pending.count(key) && queue(key,item.second)) ++plan.restoredDefaults;
                    }
                }
            }
        }
        for (const auto& file : pending) plan.behaviorFiles.push_back(file);
        return plan;
    }
    bool needsBridge = false;
    using Key = std::tuple<long long,int,int,long long,std::string>;
    auto key = [](const ChartNote& n, int side) -> Key {
        return {std::llround(n.timeMs * 1000), side, n.lane,
            std::llround(n.sustainMs * 1000), n.type};
    };
    for (const auto& diff : song.difficulties) {
        const auto source = sources.find(diff);
        std::map<Key,std::set<bool>> routes;
        if (source != sources.end()) {
            const auto& path = source->second;
            const auto audio = psych::resolveSongAudio(psych::roots(path),path,song.id);
            if (audio.instPath.empty()) plan.warnings.push_back(diff + ": falta el instrumental original.");
            else plan.audio.push_back({diff,audio});
            DiagnosticSink ignored;
            const auto imported = importPsychEngineChart({path},ignored);
            if (imported && !imported.value().candidates.empty())
                for (const auto& n : imported.value().candidates.front().chart.notes)
                    routes[key(n,n.isPlayer ? 1 : 0)].insert(n.singerStrumLine >= 0);
        }
        const auto target = song.sourcePath + "/charts/" + diff + ".json";
        const auto original = vfs.readText(target);
        if (!original) continue;
        DiagnosticSink ignored;
        const auto native = parseCodenameChart(*original,target,{},ignored);
        if (!native) continue;
        auto chart = native.value();
        int gfLine = -1;
        for (size_t i = 0; i < chart.strumLines.size(); ++i) {
            const auto& line = chart.strumLines[i];
            if (line.position != "girlfriend" && line.position != "gf") continue;
            if (gfLine >= 0) { gfLine = -2; break; }
            gfLine = static_cast<int>(i);
        }
        int changed = 0, missing = 0;
        for (auto& note : chart.notes) {
            if (note.singerStrumLine >= 0) { needsBridge = true; continue; }
            if (note.strumLine < 0 || note.strumLine >= static_cast<int>(chart.strumLines.size())) continue;
            const int side = chart.strumLines[note.strumLine].type;
            if (side != 0 && side != 1) continue;
            const auto match = routes.find(key(note,side));
            // GF Sing is a built-in Psych instruction, not a song-specific
            // script. It can be recovered even in imports older than manifests.
            if (note.type != "GF Sing" && (match == routes.end() || match->second != std::set<bool>{true})) continue;
            if (gfLine < 0 || chart.strumLines[gfLine].characters.empty()) { ++missing; continue; }
            note.singerStrumLine = gfLine; ++changed; needsBridge = true;
        }
        if (missing) plan.warnings.push_back(diff + ": no hay un puesto GF unico; " + std::to_string(missing) + " notas requieren elegir cantante.");
        if (changed) {
            plan.textFiles.push_back({target,writeCodenameChart(*original,chart)});
            plan.routedNotes += changed;
        }
    }
    if (needsBridge) {
        const auto target = song.sourcePath + "/scripts/fml-psych-singers.hx";
        const auto existing = vfs.readText(target);
        if (!existing) plan.textFiles.push_back({target,psychSingerBridge()});
        else if (*existing != psychSingerBridge()) plan.warnings.push_back("El adaptador de cantantes existente se conserva; revisar: " + target);
    }
    return plan;
}
} // namespace fml
