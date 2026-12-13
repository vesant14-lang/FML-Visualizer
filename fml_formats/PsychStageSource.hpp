#pragma once
#include "PsychSource.hpp"
#include "PsychStage.hpp"
#include "PsychHaxeSource.hpp"
#include "PsychEngineStrings.hpp"
#include <cstring>

namespace fml { namespace psych {
// ---------------------------------------------------------------------------
// UN STAGE SIN DEFINICION EN NINGUN ARCHIVO. Psych anterior a los stages en
// JSON, y los forks, llevan el decorado en el codigo del motor: en la carpeta
// del mod solo estan sus PIEZAS, en images/, en una carpeta que se llama como
// el stage (o casi). Sin fuente .hx no hay posiciones ni orden que leer, pero
// si hay piezas hay stage: se reconstruye con cada PNG de esa carpeta como
// una pieza, centrada, ordenada por lo que su nombre dice (cielo detras,
// suelo y frente delante), y se dice que es una reconstruccion para ajustar.
inline std::string normalizedName(const std::string& text) {
    std::string out;
    for (const unsigned char c : text) if (std::isalnum(c)) out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}
inline bool pngSize(const fs::path& path, int& width, int& height) {
    std::ifstream in(path, std::ios::binary);
    unsigned char head[24];
    if (!in.read(reinterpret_cast<char*>(head), sizeof head)) return false;
    static const unsigned char signature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (std::memcmp(head, signature, 8) != 0 || std::memcmp(head + 12, "IHDR", 4) != 0) return false;
    width = (head[16] << 24) | (head[17] << 16) | (head[18] << 8) | head[19];
    height = (head[20] << 24) | (head[21] << 16) | (head[22] << 8) | head[23];
    return width > 0 && height > 0;
}
// La carpeta de images/ que se llama como el stage. Exacta (sin mayusculas ni
// signos) antes que contenida; y solo si es UNA: dos carpetas igual de
// parecidas son una pregunta, no una respuesta.
inline fs::path stageImageFolder(const std::vector<fs::path>& sources, const std::string& id,
                                 fs::path* imagesRoot = nullptr, std::vector<std::string>* ambiguous = nullptr) {
    const std::string wanted = normalizedName(id);
    if (wanted.size() < 3) return {};
    std::error_code ec;
    fs::path best, bestImages;
    int bestScore = 0, ties = 0;
    for (const fs::path& root : sources) {
        const fs::path images = root / "images";
        if (!directory(images)) continue;
        std::vector<fs::path> folders;
        for (const auto& entry : fs::directory_iterator(images, ec)) {
            ec.clear();
            if (!entry.is_directory(ec)) continue;
            folders.push_back(entry.path());
            for (const auto& inner : fs::directory_iterator(entry.path(), ec)) { ec.clear(); if (inner.is_directory(ec)) folders.push_back(inner.path()); }
        }
        for (const fs::path& folder : folders) {
            const std::string name = normalizedName(folder.filename().u8string());
            if (name.size() < 3) continue;
            int score = 0;
            if (name == wanted) score = 3;
            else if (name.size() >= 4 && wanted.size() >= 4 && (wanted.find(name) != std::string::npos || name.find(wanted) != std::string::npos)) score = 2;
            if (score == 0) continue;
            bool hasPng = false;
            for (const auto& entry : fs::directory_iterator(folder, ec)) { ec.clear(); if (entry.is_regular_file(ec) && extensionLower(entry.path()) == ".png") { hasPng = true; break; } }
            if (!hasPng) continue;
            if (score > bestScore) { best = folder; bestImages = images; bestScore = score; ties = 0; if (ambiguous) ambiguous->clear(); }
            else if (score == bestScore) { ++ties; if (ambiguous) { if (ambiguous->empty()) ambiguous->push_back(best.u8string()); ambiguous->push_back(folder.u8string()); } }
        }
    }
    if (best.empty() || ties > 0) return {};
    if (ambiguous) ambiguous->clear();
    if (imagesRoot) *imagesRoot = bestImages;
    return best;
}
// El decorado reconstruido, como el Lua que Psych escribiria: una pieza por
// PNG, centrada en 1280x720, detras o delante segun lo que diga su nombre.
// `ordered`: las piezas vienen en su orden de creacion (el del ejecutable) y
// ese es el orden de capas; si no, se ordenan por lo que dice su nombre.
struct StagePiece { std::string key; fs::path png; };
inline std::string synthesizeStageLua(const std::vector<StagePiece>& sources, bool ordered, int* pieces = nullptr) {
    struct Piece { std::string file, key, animation; int width = 0, height = 0, rank = 1; };
    std::vector<Piece> found;
    for (const StagePiece& source : sources) {
        Piece piece;
        piece.file = source.png.stem().u8string();
        piece.key = source.key;
        if (!pngSize(source.png, piece.width, piece.height)) continue;
        const std::string lower = lowerAscii(piece.file);
        for (const char* back : {"sky", "background", "bg", "back", "far", "cloud", "moon", "sun", "mountain"})
            if (lower.find(back) != std::string::npos) piece.rank = 0;
        for (const char* mid : {"ground", "floor", "stairs", "platform", "base", "ring", "stage"})
            if (lower.find(mid) != std::string::npos) piece.rank = 2;
        for (const char* front : {"front", "fg", "foreground", "curtain", "overlay", "light", "vignette", "shadow"})
            if (lower.find(front) != std::string::npos) piece.rank = 3;
        // Un XML al lado: es un atlas; su primer cuadro da la animacion.
        const fs::path xml = source.png.parent_path() / (piece.file + ".xml");
        if (file(xml)) {
            const std::string text = read(xml);
            const auto at = text.find("name=\"");
            if (at != std::string::npos) {
                const auto end = text.find('"', at + 6);
                std::string prefix = end == std::string::npos ? "" : text.substr(at + 6, end - at - 6);
                while (!prefix.empty() && std::isdigit(static_cast<unsigned char>(prefix.back()))) prefix.pop_back();
                piece.animation = prefix;
            }
        }
        found.push_back(piece);
    }
    if (!ordered) std::sort(found.begin(), found.end(), [](const Piece& a, const Piece& b) { return a.rank != b.rank ? a.rank < b.rank : a.file < b.file; });
    std::string lua = "-- Reconstruido por FML: el motor lleva este stage compilado; estas son sus piezas.\nfunction onCreate()\n";
    int index = 0;
    for (const Piece& piece : found) {
        const std::string tag = "fml_" + std::to_string(index++);
        const int x = 640 - piece.width / 2, y = 360 - piece.height / 2;
        if (piece.animation.empty())
            lua += "    makeLuaSprite('" + tag + "', '" + piece.key + "', " + std::to_string(x) + ", " + std::to_string(y) + ")\n";
        else
            lua += "    makeAnimatedLuaSprite('" + tag + "', '" + piece.key + "', " + std::to_string(x) + ", " + std::to_string(y) + ")\n" +
                   "    addAnimationByPrefix('" + tag + "', 'idle', '" + piece.animation + "', 24, true)\n";
        lua += "    addLuaSprite('" + tag + "', " + (piece.rank >= 3 ? "true" : "false") + ")\n";
    }
    lua += "end\n";
    if (pieces) *pieces = static_cast<int>(found.size());
    return lua;
}
inline std::string synthesizeStageLua(const fs::path& folder, const fs::path& imagesRoot, int* pieces = nullptr) {
    std::error_code ec;
    std::vector<StagePiece> sources;
    for (const auto& entry : fs::directory_iterator(folder, ec)) {
        ec.clear();
        if (!entry.is_regular_file(ec) || extensionLower(entry.path()) != ".png") continue;
        sources.push_back({(folder.lexically_relative(imagesRoot) / entry.path().stem()).generic_u8string(), entry.path()});
    }
    return synthesizeStageLua(sources, false, pieces);
}
inline std::string stageId(const fs::path& path) {
    const auto owner = ownerRoot(path);
    if (owner.empty()) return path.stem().u8string();
    auto relative = path.lexically_relative(owner / "stages");
    relative.replace_extension();
    return relativeKey(relative.generic_u8string()) ? relative.generic_u8string() : path.stem().u8string();
}
// UN STAGE COMPILADO EN EL MOTOR. Tiene JSON (zoom y marcas) o ni eso, y no
// tiene .lua ni .hx: el decorado esta en el codigo del ejecutable. Se recupera
// por orden de evidencia, y cada paso dice lo que es:
//   1) el fuente Haxe asociado (posiciones, escalas, scroll: lo que hay),
//   2) las cadenas del ejecutable (QUE piezas y en QUE orden, centradas),
//   3) la carpeta de images/ que se llama como el (que piezas, sin orden).
// Nunca se instala vacio como si estuviera completo, y lo reconstruido lleva
// RECONSTRUIDO delante para ajustarlo en el editor de stages.
// `stageIds`: todos los stages que el mod conoce (archivos y citas de los
// charts); con ellos el ejecutable se lee mejor. Sin la lista se usan los
// archivos de stages/.
inline Result<PsychStageImport> loadStage(const fs::path& path, const fs::path& engineAssets = {},
        const std::string& songName = {}, const hx::Document* haxeSource = nullptr,
        const std::vector<std::string>* stageIds = nullptr, hx::StageRecoveryData* details = nullptr) {
    const std::string id = stageId(path);
    const auto sources = roots(path, engineAssets);
    const auto jsonFile = resolve(sources, "stages/" + id + ".json");
    const auto lua = resolve(sources, "stages/" + id + ".lua");
    const auto hx = resolve(sources, "stages/" + id + ".hx");
    auto parsed = importPsychStage(jsonFile.empty() ? "{}" : read(jsonFile), id, read(lua), songName);
    if (parsed && haxeSource) hx::recoverStage(*haxeSource, parsed.value(), songName, details);
    else if (parsed && parsed.value().spriteCount == 0 && !hx.empty()) {
        // A standard stage sidecar is discoverable without selecting a whole
        // engine source. Read only the same bounded static creation subset.
        const hx::Document source(read(hx));
        hx::recoverStage(source,parsed.value(),songName,details);
    }
    if (parsed && !hx.empty()) parsed.value().warnings.push_back(
        "HScript de Psych conservado, no ejecutado ni interpretado como Lua: " + hx.filename().u8string());
    // Compilado y sin fuente que lo cuente: sus piezas, por el ejecutable o
    // por su carpeta. Solo si NADA lo define: un .lua/.hx que no se supo leer
    // sigue siendo la definicion, y no se tapa con una reconstruccion.
    if (parsed && parsed.value().spriteCount == 0 && lua.empty() && hx.empty() && !parsed.value().hasObjects) {
        std::vector<std::string> ids = stageIds ? *stageIds : std::vector<std::string>{};
        const auto fromExe = exe::compiledStagePieces(sources, id, songName, ids);
        std::string synthesized, method, note;
        int pieces = 0;
        if (!fromExe.pieces.empty()) {
            std::vector<StagePiece> list;
            for (const auto& piece : fromExe.pieces) list.push_back({piece.key, piece.png});
            synthesized = synthesizeStageLua(list, true, &pieces);
            method = "ejecutable";
            note = "las claves de imagen que " + fromExe.executable + " guarda " + fromExe.evidence +
                   (fromExe.bySong ? " (ese motor elige el decorado por cancion)" : "") +
                   ", en su orden de creacion";
            if (!fromExe.groups.empty()) {
                std::string groups;
                for (const auto& group : fromExe.groups) groups += (groups.empty() ? "" : ", ") + group;
                note += "; las imagenes que siguen son de otro codigo y no se toman: " + groups;
            }
        }
        fs::path folder, imagesRoot;
        std::vector<std::string> ambiguous;
        if (synthesized.empty()) {
            folder = stageImageFolder(sources, id, &imagesRoot, &ambiguous);
            if (!folder.empty()) {
                synthesized = synthesizeStageLua(folder, imagesRoot, &pieces);
                method = "carpeta";
                note = "los PNG de images/" + folder.lexically_relative(imagesRoot).generic_u8string() +
                       ", ordenados por lo que dice su nombre" +
                       (fromExe.why.empty() ? std::string() : " (" + fromExe.why + ")");
            }
        }
        if (!synthesized.empty()) {
            auto rebuilt = importPsychStage(jsonFile.empty() ? "{}" : read(jsonFile), id, synthesized, songName);
            if (rebuilt && rebuilt.value().spriteCount > 0) {
                auto kept = parsed.value().warnings;
                parsed = std::move(rebuilt);
                parsed.value().reconstruction = method;
                parsed.value().reconstructionNote = note;
                parsed.value().warnings.insert(parsed.value().warnings.begin(),
                    "RECONSTRUIDO: este stage no tiene decorado en archivos (el motor lo lleva compilado). Sus " +
                    std::to_string(parsed.value().spriteCount) + " piezas son " + note +
                    "; van centradas, sin las posiciones, escalas ni scroll del original: ajustalo en el editor de stages.");
                for (const auto& warning : kept)
                    if (warning.find("no trae `objects`") == std::string::npos) parsed.value().warnings.push_back(warning);
            }
        } else if (parsed && !fromExe.why.empty()) {
            parsed.value().warnings.push_back("Stage compilado en el motor y sin piezas que atribuirle: " + fromExe.why + ".");
        }
        if (parsed && !ambiguous.empty()) {
            std::string list;
            for (const auto& candidate : ambiguous) list += (list.empty() ? "" : ", ") + candidate;
            parsed.value().warnings.push_back("Varias carpetas de images/ parecen ser este stage y no se elige una: " + list);
        }
    }
    if (parsed && parsed.value().spriteCount == 0) parsed.value().warnings.push_back(
        "No hay decorado recuperable. Puede estar en codigo Haxe compilado, scripts externos o logica dinamica; no se instalara un stage vacio como si estuviera completo.");
    return parsed;
}

struct StageFiles {
    bool ok = false;
    std::vector<std::pair<std::string,std::string>> files;
    std::string report;
};
// Shared by regular import and repair. Pure planning: no project writes.
inline StageFiles planStageFiles(PsychStageImport value, const std::vector<fs::path>& sources,
        const std::string& target, bool allowPartial = false) {
    StageFiles out;
    const auto id = value.stage.id;
    if (!relativeKey(target) || value.spriteCount <= 0) {
        out.report = id + ": no hay decorado recuperable o el destino no es seguro."; return out;
    }
    std::vector<std::pair<fs::path,std::string>> copies;
    for (const auto& key : value.images) {
        if (!relativeKey(key)) { out.report = id + ": ruta de imagen no segura: " + key; return out; }
        const auto png = resolve(sources,"images/" + key + ".png");
        const auto animate = resolve(sources,"images/" + key + "/Animation.json");
        if (png.empty() && animate.empty()) {
            if (!allowPartial) {
                out.report = id + ": falta images/" + key + ".png en el mod y sus bibliotecas. Puedes habilitar stages parciales para traer las piezas disponibles. No se escribio el XML.";
                return out;
            }
            const auto before = value.stage.objects.size();
            value.stage.objects.erase(std::remove_if(value.stage.objects.begin(),value.stage.objects.end(),
                [&](const auto& object) { return object.spritePath == key; }),value.stage.objects.end());
            value.spriteCount -= static_cast<int>(before - value.stage.objects.size());
            value.warnings.push_back("STAGE PARCIAL: pieza omitida por recurso ausente: images/" + key + ".png");
            continue;
        }
        const auto destination = "psych-stages/" + target + "/" + key;
        for (auto& object : value.stage.objects) if (object.spritePath == key) object.spritePath = destination;
        if (!animate.empty()) {
            std::error_code ec;
            for (const auto& entry : fs::directory_iterator(animate.parent_path(),ec)) {
                if (!entry.is_regular_file(ec)) continue;
                const auto ext = extensionLower(entry.path());
                if (ext == ".json" || ext == ".png") copies.emplace_back(entry.path(),"images/" + destination + "/" + entry.path().filename().u8string());
            }
        } else for (const auto* ext : {".png",".xml",".txt",".json"}) {
            const auto source = resolve(sources,"images/" + key + ext);
            if (!source.empty()) copies.emplace_back(source,"images/" + destination + ext);
        }
    }
    if (value.spriteCount <= 0) { out.report = id + ": no quedan piezas disponibles; no se instalara vacio."; return out; }
    for (const auto& copy : copies) {
        auto bytes = read(copy.first);
        if (bytes.empty()) { out.report = "No se pudo leer " + copy.first.u8string(); return out; }
        out.files.emplace_back(copy.second,std::move(bytes));
    }
    value.stage.id = target;
    out.report = "data/stages/" + target + ".xml: " + std::to_string(value.spriteCount) +
        " sprites, " + std::to_string(copies.size()) + " recursos";
    for (const auto& warning : value.warnings) out.report += "\n" + warning;
    if (!value.warnings.empty()) out.files.emplace_back("psych-scripts/stages/" + target + "/import-report.txt",out.report);
    for (const auto* ext : {".json",".lua",".hx"}) {
        const auto source = resolve(sources,"stages/" + id + ext);
        if (!source.empty()) out.files.emplace_back("psych-scripts/stages/" + target + "/original" + ext,read(source));
    }
    // Publish the stage only after all its resources; callers can transact all.
    out.files.emplace_back("data/stages/" + target + ".xml",emitCodenameStage(value));
    out.ok = true;
    return out;
}
} }
