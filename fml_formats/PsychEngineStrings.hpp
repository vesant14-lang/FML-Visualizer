// LO QUE EL EJECUTABLE DICE. Un stage compilado no tiene archivo, pero el
// motor que lo lleva dentro esta al lado del mod. Es un binario de hxcpp: cada
// cadena de Haxe es un literal C, el compilador la deja UNA sola vez (string
// pooling) en la seccion de datos, y en el orden en que el codigo la usa. Asi,
// tras el nombre del stage -o de la cancion, en los forks que eligen decorado
// por `SONG.song`- vienen, en orden de creacion, las claves de imagen de sus
// piezas: `hatebg`, y detras `mario/IHY/Ladrillos y ventanas`,
// `mario/IHY/Luigi_IHY_Background_Assets_ete_sech_v2`... hasta el siguiente
// stage. No hay posiciones (son numeros en codigo) ni escalas ni scroll: solo
// QUE piezas y en QUE orden. Es lo que se lee, y se dice de donde salio.
//
// Visto en Marios Madness v2.0.1 (Mario.exe: 28 stages, los `case` en orden
// alfabetico y 9 nombres "desplazados" a otra clase, con sus claves en su sitio
// del bloque) y en Wii Funkin' V4 (el `switch` es por cancion, y los nombres de
// stage de los charts no existen en el exe). CORPUS §38.
#pragma once
#include "PsychSource.hpp"
#include <cstdint>
#include <set>

namespace fml { namespace psych { namespace exe {

// Un nombre como el motor lo compara: sin mayusculas ni separadores.
inline std::string normalizedLabel(const std::string& text) {
    std::string out;
    for (const unsigned char c : text) if (std::isalnum(c)) out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

// Las cadenas de un ejecutable, en orden de archivo.
struct Pool {
    bool ok = false;
    std::string file;                      // nombre del ejecutable
    std::vector<std::string> strings;
    // indices ordenados para buscar: por texto en minusculas (claves) y por
    // nombre normalizado (stages y canciones; solo cadenas sin '/')
    std::vector<std::pair<std::string, std::uint32_t>> byLower, byLabel;
    // Todas las posiciones de un texto: la misma clave con y sin `.png`, o
    // un nombre escrito de varias maneras, son varias referencias.
    std::vector<std::uint32_t> positions(const std::vector<std::pair<std::string, std::uint32_t>>& index, const std::string& text) const {
        std::vector<std::uint32_t> out;
        const auto range = std::equal_range(index.begin(), index.end(), std::make_pair(text, std::uint32_t(0)),
                                            [](const auto& a, const auto& b) { return a.first < b.first; });
        for (auto at = range.first; at != range.second; ++at) out.push_back(at->second);
        return out;
    }
    bool has(const std::vector<std::pair<std::string, std::uint32_t>>& index, const std::string& text) const {
        return std::binary_search(index.begin(), index.end(), std::make_pair(text, std::uint32_t(0)),
                                  [](const auto& a, const auto& b) { return a.first < b.first; });
    }
};
inline const Pool& pool(const fs::path& executable) {
    static std::map<std::string, Pool> cache;
    std::error_code ec;
    const auto size = fs::file_size(executable, ec);
    const auto stamp = fs::last_write_time(executable, ec).time_since_epoch().count();
    Pool& out = cache[executable.lexically_normal().u8string() + "|" + std::to_string(size) + "|" + std::to_string(stamp)];
    if (out.ok || !out.strings.empty()) return out;
    out.file = executable.filename().u8string();
    if (ec || size == 0 || size > 512u * 1024u * 1024u) return out;
    const std::string bytes = read(executable);
    std::string current;
    const auto flush = [&]() {
        if (current.size() >= 3 && current.size() <= 255 && out.strings.size() < 3000000) out.strings.push_back(current);
        current.clear();
    };
    for (std::size_t p = 0; p < bytes.size();) {
        const unsigned char c = static_cast<unsigned char>(bytes[p]);
        if (c >= 0x20 && c <= 0x7E) { current.push_back(static_cast<char>(c)); ++p; continue; }
        // UTF-8 de dos a cuatro bytes: se conserva entero o se corta la cadena.
        std::size_t length = c >= 0xC2 && c <= 0xDF ? 2 : c >= 0xE0 && c <= 0xEF ? 3 : c >= 0xF0 && c <= 0xF4 ? 4 : 0;
        bool valid = length > 0 && p + length <= bytes.size();
        for (std::size_t i = 1; valid && i < length; ++i) {
            const unsigned char next = static_cast<unsigned char>(bytes[p + i]);
            valid = next >= 0x80 && next <= 0xBF;
        }
        if (valid) { current.append(bytes, p, length); p += length; continue; }
        flush(); ++p;
    }
    flush();
    out.byLower.reserve(out.strings.size());
    for (std::uint32_t i = 0; i < out.strings.size(); ++i) {
        out.byLower.emplace_back(lowerAscii(out.strings[i]), i);
        if (out.strings[i].find('/') == std::string::npos) {
            std::string label = normalizedLabel(out.strings[i]);
            if (!label.empty()) out.byLabel.emplace_back(std::move(label), i);
        }
    }
    const auto byText = [](const auto& a, const auto& b) { return a.first < b.first || (a.first == b.first && a.second < b.second); };
    std::sort(out.byLower.begin(), out.byLower.end(), byText);
    std::sort(out.byLabel.begin(), out.byLabel.end(), byText);
    out.ok = true;
    return out;
}
// El ejecutable del motor: el mayor de la raiz que tiene `assets/` (los
// pequenos son lanzadores o gestores de errores).
inline fs::path engineExecutable(const std::vector<fs::path>& sources) {
    std::error_code ec;
    for (const fs::path& root : sources) {
        const fs::path engine = engineRoot(root);
        if (engine.empty()) continue;
        fs::path best; std::uintmax_t bestSize = 0;
        for (const auto& entry : fs::directory_iterator(engine, ec)) {
            ec.clear();
            if (!entry.is_regular_file(ec) || extensionLower(entry.path()) != ".exe") continue;
            const auto size = fs::file_size(entry.path(), ec);
            if (!ec && size > bestSize) { best = entry.path(); bestSize = size; }
        }
        if (!best.empty()) return best;
    }
    return {};
}

// Las claves de imagen que hay en disco: `images/<clave>.png` de cada raiz.
struct ImageKey { std::string key; fs::path png; fs::path root; };
struct KeyIndex { bool built = false; std::map<std::string, ImageKey> byLower; };
inline const KeyIndex& keyIndex(const fs::path& root) {
    static std::map<std::string, KeyIndex> cache;
    KeyIndex& index = cache[root.lexically_normal().u8string()];
    if (index.built) return index;
    index.built = true;
    const fs::path images = root / "images";
    if (!directory(images)) return index;
    std::error_code ec;
    std::size_t files = 0;
    for (auto it = fs::recursive_directory_iterator(images, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator() && !ec; it.increment(ec)) {
        if (it.depth() > 10 || it->is_symlink(ec)) { it.disable_recursion_pending(); continue; }
        ec.clear();
        if (!it->is_regular_file(ec) || ec || extensionLower(it->path()) != ".png") { ec.clear(); continue; }
        if (++files > 200000) break;
        fs::path relative = it->path().lexically_relative(images);
        relative.replace_extension();
        const std::string key = relative.generic_u8string();
        index.byLower.emplace(lowerAscii(key), ImageKey{key, it->path(), root});
    }
    return index;
}
// Carpetas del propio motor bajo images/: HUD, menus, iconos, creditos,
// logros, dialogos (Paths.image en Psych 0.7/1.0). Sus claves salen en el
// codigo entre las de los stages y no son decorado.
inline bool engineUiFolder(const std::string& key) {
    const auto slash = key.find('/');
    if (slash == std::string::npos) return false;
    const std::string first = lowerAscii(key.substr(0, slash));
    for (const char* known : {"icons", "pixelui", "menucharacters", "menubackgrounds", "storymenu", "credits",
                              "achievements", "dialogue", "mainmenu", "title", "numbers", "notesplashes", "notetypes",
                              "noteskins", "pausemenu", "options", "freeplay"})
        if (first == known) return true;
    return false;
}
// Un sprite de personaje creado desde el stage no abre grupo: acompana al
// decorado que lo rodea.
inline bool attachedFolder(const std::string& key) { return lowerAscii(key).rfind("characters/", 0) == 0; }
// El grupo de una clave: las dos primeras carpetas (`mario/IHY/old/x` y
// `mario/IHY/x` son el mismo decorado; `mario/EXE2/...` es otro).
inline std::string groupOf(const std::string& key) {
    const auto last = key.rfind('/');
    if (last == std::string::npos) return "";
    const std::string dir = key.substr(0, last);
    const auto first = dir.find('/');
    if (first == std::string::npos) return lowerAscii(dir);
    const auto second = dir.find('/', first + 1);
    return lowerAscii(second == std::string::npos ? dir : dir.substr(0, second));
}

struct Attribution {
    std::vector<ImageKey> pieces;      // en orden de creacion
    std::string executable;            // el archivo leido, si hubo
    std::string evidence;              // "tras 'hatebg'", "entre 'a' y 'b', por orden alfabetico"...
    std::string why;                   // por que no hay piezas, si no las hay
    bool bySong = false;               // el motor elige por cancion, no por stage
    bool byOrder = false;              // sin ancla propia: situado por orden alfabetico
    std::vector<std::string> groups;   // grupos de imagenes que siguen a las piezas y no son de este stage
};

// Lo que Psych escribe justo DESPUES del `switch (curStage)` de
// `PlayState.create()`: en 0.5.x la GF por stage (`gf-car`, `gf-christmas`,
// `gf-pixel`), en 0.6.3+ `introSoundsSuffix = '-pixel'` y la carga de
// `scripts/` (PlayState.hx:392-434 en 1.0). Si uno de estos literales sale
// tras las piezas de un stage, ahi acaba el decorado y empieza el HUD.
inline bool afterStageSwitch(const std::string& lower) {
    for (const char* known : {"-pixel", "scripts/", "/scripts/", "gf-car", "gf-christmas", "gf-pixel"})
        if (lower == known) return true;
    return false;
}

namespace detail {
struct Entry { std::uint32_t at; int kind; std::string label; const ImageKey* image; }; // kind: 0 clave, 1 stage, 2 cancion, 3 fin del switch
struct Block {
    std::vector<std::string> labels; std::vector<const ImageKey*> keys; std::uint32_t first = 0, last = 0;
    bool terminated = false;   // lo cerro lo que Psych escribe tras el switch: es la zona buena
};
constexpr std::uint32_t kGap = 24;    // cadenas ajenas seguidas que caben dentro de un bloque
constexpr std::uint32_t kFar = 3000;  // distancia que separa dos zonas del binario

// Los bloques: cada nombre (o corrida de nombres, `case 'a' | 'b':`) y las
// claves que le siguen hasta el siguiente nombre, sin huecos largos.
inline std::vector<Block> blocks(const std::vector<Entry>& entries, int anchorKind) {
    std::vector<Block> out;
    Block current; bool open = false; std::uint32_t previous = 0;
    const auto close = [&]() { if (open && !current.keys.empty()) out.push_back(current); current = {}; open = false; };
    for (const Entry& e : entries) {
        if (e.kind == anchorKind) {
            if (open && (!current.keys.empty() || e.at - previous - 1 > kGap)) close();
            if (!open) { current = {}; current.first = e.at; open = true; }
            current.labels.push_back(e.label); current.last = e.at; previous = e.at; continue;
        }
        if (e.kind == 3) {                               // lo que Psych escribe tras el switch: aqui acaba el decorado
            // `-pixel` lo usa medio motor; los otros solo create(), y son
            // la prueba de que este bloque es del switch de stages.
            if (open && !current.keys.empty() && e.label != "-pixel") current.terminated = true;
            close(); continue;
        }
        if (e.kind != 0) continue;                       // el otro tipo de nombre: una cadena mas
        if (!open) continue;
        if (e.at - previous - 1 > kGap) { close(); continue; }
        previous = e.at; current.last = e.at;
        if (engineUiFolder(e.image->key)) continue;      // del motor: ni pieza ni corte
        current.keys.push_back(e.image);
    }
    close();
    return out;
}
// La zona del binario donde esta el decorado: el grupo de bloques cercanos
// entre si que acaba donde sigue create() de Psych; si ninguno lo prueba, el
// que mas claves reune. Un nombre suelto en otra clase, seguido por
// casualidad de una imagen, queda fuera.
inline std::vector<Block> mainRegion(std::vector<Block> all) {
    std::vector<std::vector<Block>> groups;
    for (Block& b : all) {
        if (groups.empty() || b.first - groups.back().back().last > kFar) groups.emplace_back();
        groups.back().push_back(std::move(b));
    }
    std::size_t best = 0, bestKeys = 0;
    bool bestTerminated = false;
    for (std::size_t i = 0; i < groups.size(); ++i) {
        std::size_t keys = 0; bool terminated = false;
        for (const Block& b : groups[i]) { keys += b.keys.size(); terminated = terminated || b.terminated; }
        if ((terminated && !bestTerminated) || (terminated == bestTerminated && keys > bestKeys)) { best = i; bestKeys = keys; bestTerminated = terminated; }
    }
    return groups.empty() ? std::vector<Block>{} : groups[best];
}
// Los grupos de imagenes de un bloque, en orden de aparicion: cada carpeta
// distinta es uno; volver a una carpeta ya vista es volver a su grupo.
inline std::vector<std::vector<const ImageKey*>> clusters(const std::vector<const ImageKey*>& keys) {
    std::vector<std::vector<const ImageKey*>> out;
    std::vector<std::string> folders;
    std::vector<const ImageKey*> pending;
    for (const ImageKey* key : keys) {
        if (attachedFolder(key->key)) { (out.empty() ? pending : out.back()).push_back(key); continue; }
        const std::string group = groupOf(key->key);
        const auto seen = std::find(folders.begin(), folders.end(), group);
        if (seen != folders.end()) { out[static_cast<std::size_t>(seen - folders.begin())].push_back(key); continue; }
        folders.push_back(group);
        out.emplace_back(pending); pending.clear();
        out.back().push_back(key);
    }
    if (!pending.empty()) out.emplace_back(pending);
    return out;
}
inline std::string groupName(const std::vector<const ImageKey*>& cluster) {
    for (const ImageKey* key : cluster) if (!attachedFolder(key->key)) { const auto g = groupOf(key->key); return g.empty() ? "images/" : g + "/"; }
    return cluster.empty() ? "" : groupOf(cluster.front()->key) + "/";
}
} // namespace detail

// Las piezas de un stage compilado, segun el ejecutable del motor. `stageIds`
// son todos los stages que el mod conoce (archivos y citas de los charts):
// hacen de anclas y de lista para situar los desplazados.
inline Attribution compiledStagePieces(const std::vector<fs::path>& sources, const std::string& stageId,
                                       const std::string& song, const std::vector<std::string>& stageIds) {
    using namespace detail;
    Attribution out;
    const fs::path executable = engineExecutable(sources);
    if (executable.empty()) { out.why = "no hay ejecutable del motor junto a la carpeta"; return out; }
    const Pool& strings = pool(executable);
    out.executable = strings.file;
    if (!strings.ok) { out.why = "no se pudo leer " + strings.file; return out; }
    const std::string wanted = normalizedLabel(stageId);
    if (wanted.empty()) { out.why = "nombre de stage vacio"; return out; }

    // 1. Las entradas que importan, en orden de archivo: claves que existen
    //    en disco, nombres de stage y nombres de cancion.
    std::vector<Entry> entries;
    std::set<std::uint32_t> taken;
    for (const fs::path& root : sources) {
        for (const auto& item : keyIndex(root).byLower) {
            // Una clave suelta en images/ de menos de cinco letras (`lol`,
            // `bars`) coincide con cualquier palabra del binario: no vale.
            if (item.first.find('/') == std::string::npos && item.first.size() < 5) continue;
            for (const std::string& spelling : {item.first, item.first + ".png"})
                for (const std::uint32_t at : strings.positions(strings.byLower, spelling))
                    if (taken.insert(at).second) entries.push_back({at, 0, "", &item.second});
        }
    }
    std::set<std::string> stageLabels;
    for (const std::string& id : stageIds) { const auto n = normalizedLabel(id); if (!n.empty()) stageLabels.insert(n); }
    stageLabels.insert(wanted);
    std::error_code ec;
    for (const fs::path& root : sources)
        for (const auto& entry : fs::directory_iterator(root / "stages", ec)) {
            ec.clear();
            if (!entry.is_regular_file(ec)) continue;
            const auto ext = extensionLower(entry.path());
            if (ext == ".json" || ext == ".lua" || ext == ".hx") stageLabels.insert(normalizedLabel(entry.path().stem().u8string()));
        }
    ec.clear();
    std::set<std::string> songLabels;
    const std::string wantedSong = normalizedLabel(song);
    if (!wantedSong.empty()) songLabels.insert(wantedSong);
    // Las canciones del mod: las carpetas de data/ (o de data/<x>/) con un
    // chart dentro. Una carpeta cualquiera de data/ no es un nombre.
    const auto hasChart = [&ec](const fs::path& folder) {
        for (const auto& entry : fs::directory_iterator(folder, ec)) { ec.clear(); if (entry.is_regular_file(ec) && extensionLower(entry.path()) == ".json") return true; }
        ec.clear();
        return false;
    };
    for (const fs::path& root : sources)
        for (const auto& entry : fs::directory_iterator(root / "data", ec)) {
            ec.clear();
            if (!entry.is_directory(ec)) continue;
            if (hasChart(entry.path())) songLabels.insert(normalizedLabel(entry.path().filename().u8string()));
            for (const auto& inner : fs::directory_iterator(entry.path(), ec)) {
                ec.clear();
                if (inner.is_directory(ec) && hasChart(inner.path())) songLabels.insert(normalizedLabel(inner.path().filename().u8string()));
            }
        }
    ec.clear();
    for (const std::string& label : stageLabels)
        for (const std::uint32_t at : strings.positions(strings.byLabel, label))
            if (taken.insert(at).second) entries.push_back({at, 1, label, nullptr});
    for (const std::string& label : songLabels) {
        if (label.empty() || stageLabels.count(label)) continue;
        for (const std::uint32_t at : strings.positions(strings.byLabel, label))
            if (taken.insert(at).second) entries.push_back({at, 2, label, nullptr});
    }
    for (const char* mark : {"-pixel", "scripts/", "/scripts/", "gf-car", "gf-christmas", "gf-pixel"})
        for (const std::uint32_t at : strings.positions(strings.byLower, mark))
            if (taken.insert(at).second) entries.push_back({at, 3, mark, nullptr});
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.at < b.at; });
    const bool wantedInPool = strings.has(strings.byLabel, wanted);

    // 2. Los bloques por stage; si ningun stage ancla nada, el motor elige
    //    por cancion y se anclan las canciones.
    std::vector<Block> region = mainRegion(blocks(entries, 1));
    if (region.empty()) {
        region = mainRegion(blocks(entries, 2));
        out.bySong = true;
        if (region.empty()) {
            out.why = wantedInPool ? "'" + stageId + "' aparece en " + strings.file + " pero ninguna clave de imagen lo sigue"
                                   : "ni el stage ni las canciones del mod aparecen en " + strings.file + " seguidos de imagenes";
            return out;
        }
        if (wantedSong.empty()) { out.why = strings.file + " elige el decorado por cancion y este stage no tiene cancion de contexto"; return out; }
        for (std::size_t b = 0; b < region.size(); ++b) {
            const Block& block = region[b];
            if (std::find(block.labels.begin(), block.labels.end(), wantedSong) == block.labels.end()) continue;
            const auto parts = clusters(block.keys);
            // El ultimo bloque no acaba en un nombre: solo su primer grupo.
            const std::size_t take = b + 1 == region.size() ? std::min<std::size_t>(1, parts.size()) : parts.size();
            for (std::size_t i = 0; i < take; ++i) for (const ImageKey* key : parts[i]) out.pieces.push_back(*key);
            for (std::size_t i = take; i < parts.size(); ++i) out.groups.push_back(groupName(parts[i]));
            out.evidence = "tras la cancion '" + song + "'";
            return out;
        }
        out.why = "la cancion '" + song + "' no aparece en " + strings.file + " seguida de imagenes";
        return out;
    }

    // 3. Con ancla propia, o situado por orden alfabetico entre dos anclas si
    //    los `case` van ordenados: un nombre desplazado a otra clase deja sus
    //    claves en su sitio del bloque.
    std::vector<std::string> anchored;
    for (const Block& block : region) anchored.insert(anchored.end(), block.labels.begin(), block.labels.end());
    bool ordered = true;
    for (std::size_t b = 1; b < region.size() && ordered; ++b) ordered = region[b - 1].labels.front() < region[b].labels.front();
    // Los desplazados: en el binario, pero sin bloque propio. Un stage con
    // .lua/.hx no esta compilado y no compite por los grupos del bloque.
    std::vector<std::string> displaced;
    for (const std::string& label : stageLabels) {
        if (std::count(anchored.begin(), anchored.end(), label) || !strings.has(strings.byLabel, label)) continue;
        bool scripted = false;
        for (const std::string& id : stageIds)
            if (normalizedLabel(id) == label && (!resolve(sources, "stages/" + id + ".lua").empty() || !resolve(sources, "stages/" + id + ".hx").empty())) scripted = true;
        if (!scripted) displaced.push_back(label);
    }
    std::sort(displaced.begin(), displaced.end());
    const auto between = [&](std::size_t b) {
        // Los desplazados que van, por orden, entre el bloque b y el siguiente.
        std::vector<std::string> out;
        if (!ordered) return out;
        const std::string& low = region[b].labels.back();
        const std::string high = b + 1 < region.size() ? region[b + 1].labels.front() : std::string();
        for (const std::string& d : displaced) if (d > low && (high.empty() || d < high)) out.push_back(d);
        return out;
    };
    const auto describe = [&](const std::vector<std::vector<const ImageKey*>>& parts) {
        std::string text;
        for (const auto& part : parts) text += (text.empty() ? "" : ", ") + groupName(part) + " (" + std::to_string(part.size()) + ")";
        return text;
    };
    for (std::size_t b = 0; b < region.size(); ++b) {
        const Block& block = region[b];
        const bool own = std::find(block.labels.begin(), block.labels.end(), wanted) != block.labels.end();
        const auto later = between(b);
        const bool placed = std::find(later.begin(), later.end(), wanted) != later.end();
        if (!own && !placed) continue;
        const auto parts = clusters(block.keys);
        const bool last = b + 1 == region.size();
        if (own) {
            // Lo suyo: el primer grupo y los intermedios; los ultimos son de
            // los desplazados que caben detras. El ultimo bloque del binario
            // no acaba en un nombre, y sin desplazados solo vale su primer grupo.
            std::size_t take = parts.size();
            if (!later.empty() && parts.size() >= later.size() + 1) take = parts.size() - later.size();
            else if (last && later.empty()) take = std::min<std::size_t>(1, parts.size());
            for (std::size_t i = 0; i < take; ++i) for (const ImageKey* key : parts[i]) out.pieces.push_back(*key);
            out.evidence = "tras '" + stageId + "'";
            if (!later.empty() && parts.size() >= later.size() + 1) {
                // Los grupos que siguen son de los stages sin nombre en el bloque.
                std::string owners;
                for (const std::string& d : later) owners += (owners.empty() ? "" : ", ") + d;
                out.evidence += " (detras siguen las de " + owners + ")";
            } else if (!later.empty()) {
                out.evidence += "; detras van tambien " + std::to_string(later.size()) + " stages sin nombre propio en el bloque y no se separan (" + describe(parts) + ")";
            } else for (std::size_t i = take; i < parts.size(); ++i) out.groups.push_back(groupName(parts[i]));
            return out;
        }
        // Desplazado: su grupo, contando desde el final del bloque.
        const std::string& low = block.labels.back();
        const std::string high = last ? std::string() : region[b + 1].labels.front();
        if (parts.size() < later.size() + 1) {
            out.why = "'" + stageId + "' aparece en " + strings.file + " fuera del bloque de stages; entre '" + low + "' y " +
                      (high.empty() ? std::string("el final") : "'" + high + "'") + " hay " + std::to_string(parts.size()) +
                      " grupos de imagenes para " + std::to_string(later.size() + 1) + " stages y no se elige: " + describe(parts);
            for (const auto& part : parts) out.groups.push_back(groupName(part));
            return out;
        }
        const std::size_t rank = static_cast<std::size_t>(std::find(later.begin(), later.end(), wanted) - later.begin());
        const auto& part = parts[parts.size() - later.size() + rank];
        for (const ImageKey* key : part) out.pieces.push_back(*key);
        out.byOrder = true;
        out.evidence = "entre '" + low + "' y " + (high.empty() ? std::string("el final") : "'" + high + "'") +
                       ", por orden alfabetico (el nombre '" + stageId + "' esta en otra parte del binario)";
        return out;
    }
    // Antes del primer bloque: lo que hay delante del primer nombre.
    if (ordered && !region.empty() && wanted < region.front().labels.front() && std::count(displaced.begin(), displaced.end(), wanted)) {
        std::vector<const ImageKey*> before;
        std::uint32_t previous = region.front().first;
        for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
            if (it->at >= region.front().first) continue;
            if (it->kind != 0) continue;
            if (previous - it->at - 1 > kGap) break;
            previous = it->at;
            if (!engineUiFolder(it->image->key)) before.insert(before.begin(), it->image);
        }
        std::vector<std::string> earlier;
        for (const std::string& d : displaced) if (d < region.front().labels.front()) earlier.push_back(d);
        const auto parts = clusters(before);
        if (parts.size() >= earlier.size() && !earlier.empty()) {
            const std::size_t rank = static_cast<std::size_t>(std::find(earlier.begin(), earlier.end(), wanted) - earlier.begin());
            for (const ImageKey* key : parts[parts.size() - earlier.size() + rank]) out.pieces.push_back(*key);
            out.byOrder = true;
            out.evidence = "antes de '" + region.front().labels.front() + "', por orden alfabetico";
            return out;
        }
        out.why = "'" + stageId + "' va antes del primer stage del bloque de " + strings.file + " y delante hay " +
                  std::to_string(parts.size()) + " grupos de imagenes para " + std::to_string(earlier.size()) + " stages: " + describe(parts);
        return out;
    }
    if (!wantedInPool) out.why = "'" + stageId + "' no aparece en " + strings.file + ": ninguna rama del motor lo nombra";
    else if (!ordered) out.why = "'" + stageId + "' aparece en " + strings.file + " fuera del bloque de stages, y los stages del bloque no van en orden alfabetico para situarlo";
    else out.why = "'" + stageId + "' aparece en " + strings.file + " pero ninguna clave de imagen lo sigue";
    return out;
}
} } } // namespace fml::psych::exe
