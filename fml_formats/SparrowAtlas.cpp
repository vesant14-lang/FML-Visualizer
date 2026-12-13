#include "SparrowAtlas.hpp"

#include "../../third_party/pugixml.hpp"

#include <algorithm>
#include <set>
#include <cctype>
#include <sstream>

namespace fml {
namespace {

int intAttr(const pugi::xml_node& n, const char* name, int def = 0) {
    if (pugi::xml_attribute a = n.attribute(name)) return a.as_int(def);
    return def;
}

// El numero de frame va al final del nombre. Puede tener 4 digitos (lo habitual)
// o cualquier otra cantidad, asi que se quitan todos los digitos finales.
int trailingNumber(const std::string& name) {
    size_t i = name.size();
    while (i > 0 && std::isdigit(static_cast<unsigned char>(name[i - 1]))) --i;
    if (i == name.size()) return -1;   // sin numero
    try { return std::stoi(name.substr(i)); } catch (...) { return -1; }
}

}  // namespace

std::string SparrowAtlas::stripFrameNumber(const std::string& name) {
    size_t i = name.size();
    while (i > 0 && std::isdigit(static_cast<unsigned char>(name[i - 1]))) --i;
    std::string base = name.substr(0, i);
    // Los exportadores suelen dejar un espacio antes del numero.
    while (!base.empty() && base.back() == ' ') base.pop_back();
    return base;
}

std::vector<size_t> SparrowAtlas::framesFor(const std::string& prefix) const {
    std::vector<size_t> out;
    if (prefix.empty()) return out;
    auto sortFrames = [&](size_t prefixLength) {
        // FlxFrame.sort: XML packing order is not animation order. Keep this
        // in sync with the host's frame UV selection, including padded names.
        std::stable_sort(out.begin(), out.end(), [&](size_t a, size_t b) {
            const auto number = [&](size_t i) {
                try { return std::stoi(frames[i].name.substr(prefixLength)); }
                catch (...) { return 0; } // FlxFrame.sort treats non-numbers as 0.
            };
            return number(a) < number(b);
        });
    };
    for (size_t i = 0; i < frames.size(); ++i) {
        const std::string& n = frames[i].name;
        if (n.size() >= prefix.size() && n.compare(0, prefix.size(), prefix) == 0)
            out.push_back(i);
    }
    if (!out.empty()) { sortFrames(prefix.size()); return out; }

    // Segundo intento sin espacios al final: los XML de mods los traen a menudo.
    std::string p = prefix;
    while (!p.empty() && p.back() == ' ') p.pop_back();
    if (p.empty() || p == prefix) return out;
    for (size_t i = 0; i < frames.size(); ++i) {
        const std::string& n = frames[i].name;
        if (n.size() >= p.size() && n.compare(0, p.size(), p) == 0) out.push_back(i);
    }
    sortFrames(p.size());
    return out;
}

Result<SparrowAtlas> parseSparrowAtlas(const std::string& xmlText,
                                       const std::string& sourcePath,
                                       DiagnosticSink&    sink) {
    pugi::xml_document doc;
    // pugixml se come el BOM UTF-8 solo; estos XML casi siempre lo traen.
    const pugi::xml_parse_result pr = doc.load_buffer(xmlText.data(), xmlText.size());
    if (!pr) {
        sink.error("FML-2201", std::string("atlas XML invalido: ") + pr.description(), sourcePath);
        return Result<SparrowAtlas>::fail(pr.description());
    }

    pugi::xml_node root = doc.child("TextureAtlas");
    if (!root) {
        sink.error("FML-2202", "no se encontro <TextureAtlas>", sourcePath);
        return Result<SparrowAtlas>::fail("sin <TextureAtlas>");
    }

    SparrowAtlas atlas;
    if (pugi::xml_attribute ip = root.attribute("imagePath")) atlas.imagePath = ip.value();

    // prefijo -> (numero de frame, indice) para poder ordenar por numero y no
    // por orden de aparicion, que en algunos exportadores no coincide.
    std::map<std::string, std::vector<std::pair<int, size_t>>> ordering;

    for (pugi::xml_node n = root.child("SubTexture"); n; n = n.next_sibling("SubTexture")) {
        AtlasFrame f;
        f.name   = n.attribute("name").value();
        f.x      = intAttr(n, "x");
        f.y      = intAttr(n, "y");
        f.w      = intAttr(n, "width");
        f.h      = intAttr(n, "height");
        f.frameX = intAttr(n, "frameX");
        f.frameY = intAttr(n, "frameY");
        f.frameW = intAttr(n, "frameWidth",  f.w);
        f.frameH = intAttr(n, "frameHeight", f.h);
        if (pugi::xml_attribute r = n.attribute("rotated"))
            f.rotated = (std::string(r.value()) == "true");
        f.trimmed = (f.frameX != 0 || f.frameY != 0 || f.frameW != f.w || f.frameH != f.h);
        // FlxAtlasFrames.hx:281-282 — sin recorte, el tamano de origen de un
        // frame rotado va CAMBIADO respecto al rect del atlas: lo que el XML
        // guarda como ancho es el alto de lo que se ve. Con recorte no se toca:
        // ahi `frameWidth`/`frameHeight` ya vienen en el espacio de la imagen.
        if (f.rotated && !f.trimmed) {
            f.frameW = f.h;
            f.frameH = f.w;
        }

        if (f.w <= 0 || f.h <= 0) {
            sink.warn("FML-2203", "frame con tamano invalido: " + f.name, sourcePath);
            continue;
        }

        const std::string prefix = SparrowAtlas::stripFrameNumber(f.name);
        const int num = trailingNumber(f.name);

        const size_t idx = atlas.frames.size();
        atlas.frames.push_back(std::move(f));
        ordering[prefix].push_back({num, idx});
    }

    if (atlas.frames.empty()) {
        sink.warn("FML-2205", "atlas sin frames", sourcePath);
    }

    for (auto& kv : ordering) {
        std::sort(kv.second.begin(), kv.second.end(),
                  [](const std::pair<int, size_t>& a, const std::pair<int, size_t>& b) {
                      if (a.first != b.first) return a.first < b.first;
                      return a.second < b.second;
                  });
        std::vector<size_t> idxs;
        idxs.reserve(kv.second.size());
        for (const auto& p : kv.second) idxs.push_back(p.second);
        atlas.byPrefix.emplace(kv.first, std::move(idxs));
    }

    return Result<SparrowAtlas>::ok(std::move(atlas));
}

Result<SparrowAtlas> parsePackerAtlas(const std::string& text,
                                      const std::string& sourcePath,
                                      DiagnosticSink&    sink) {
    SparrowAtlas atlas;
    std::map<std::string, std::vector<std::pair<int, size_t>>> ordering;

    size_t pos = 0;
    int lineNo = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        std::string line = text.substr(pos, nl - pos);
        pos = nl + 1;
        ++lineNo;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty()) { if (nl >= text.size()) break; continue; }

        const size_t eq = line.find('=');
        if (eq == std::string::npos) {
            sink.warn("FML-2210", "linea sin '=' en atlas Packer", sourcePath, lineNo);
            if (nl >= text.size()) break;
            continue;
        }

        std::string name = line.substr(0, eq);
        while (!name.empty() && name.back() == ' ') name.pop_back();

        AtlasFrame f;
        f.name = name;
        std::istringstream nums(line.substr(eq + 1));
        if (!(nums >> f.x >> f.y >> f.w >> f.h)) {
            sink.warn("FML-2211", "coordenadas ilegibles en atlas Packer: " + name,
                      sourcePath, lineNo);
            if (nl >= text.size()) break;
            continue;
        }
        f.frameW = f.w;
        f.frameH = f.h;
        if (f.w <= 0 || f.h <= 0) {
            sink.warn("FML-2203", "frame con tamano invalido: " + f.name, sourcePath, lineNo);
            if (nl >= text.size()) break;
            continue;
        }

        const std::string prefix = SparrowAtlas::stripFrameNumber(f.name);
        const int num = trailingNumber(f.name);
        const size_t idx = atlas.frames.size();
        atlas.frames.push_back(std::move(f));
        ordering[prefix].push_back({num, idx});

        if (nl >= text.size()) break;
    }

    if (atlas.frames.empty()) {
        sink.warn("FML-2205", "atlas Packer sin frames", sourcePath);
        return Result<SparrowAtlas>::fail("sin frames");
    }

    for (auto& kv : ordering) {
        std::sort(kv.second.begin(), kv.second.end(),
                  [](const std::pair<int, size_t>& a, const std::pair<int, size_t>& b) {
                      if (a.first != b.first) return a.first < b.first;
                      return a.second < b.second;
                  });
        std::vector<size_t> idxs;
        idxs.reserve(kv.second.size());
        for (const auto& p : kv.second) idxs.push_back(p.second);
        atlas.byPrefix.emplace(kv.first, std::move(idxs));
    }
    return Result<SparrowAtlas>::ok(std::move(atlas));
}

std::string emitSparrowAtlas(const SparrowAtlas& atlas,const std::string& imagePath) {
    pugi::xml_document doc;auto root=doc.append_child("TextureAtlas");root.append_attribute("imagePath")=imagePath.c_str();
    for(const auto& f:atlas.frames) {
        auto n=root.append_child("SubTexture");n.append_attribute("name")=f.name.c_str();
        n.append_attribute("x")=f.x;n.append_attribute("y")=f.y;n.append_attribute("width")=f.w;n.append_attribute("height")=f.h;
        n.append_attribute("frameX")=f.frameX;n.append_attribute("frameY")=f.frameY;
        n.append_attribute("frameWidth")=f.frameW;n.append_attribute("frameHeight")=f.frameH;
        if(f.rotated)n.append_attribute("rotated")=true;
    }
    std::ostringstream out;doc.save(out,"\t");return out.str();
}

void sortAtlasAnimationFrames(SparrowAtlas& atlas) {
    for(auto& prefix:atlas.byPrefix)
        std::stable_sort(prefix.second.begin(),prefix.second.end(),[&](size_t a,size_t b) {
            return trailingNumber(atlas.frames[a].name)<trailingNumber(atlas.frames[b].name);
        });
}

Result<SparrowAtlas> parseSparrowAtlasPages(const std::string& firstText,
    const std::string& firstPath,const std::function<std::string(const std::string&)>& readText,
    DiagnosticSink& s) {
    auto parsed=parseSparrowAtlas(firstText,firstPath,s);
    if(!parsed) return parsed;
    const size_t slash = firstPath.find_last_of("/\\");
    if (slash != std::string::npos && firstPath.substr(slash+1)=="1.xml") {
        const std::string folder=firstPath.substr(0,slash+1);
          if(parsed.value().frames.size()>32768)
              return Result<SparrowAtlas>::fail("Numbered atlas exceeds 32768 frames");
        std::set<std::string> names;
        for (auto& frame:parsed.value().frames) {
            frame.sourceImage=folder+(parsed.value().imagePath.empty()?"1.png":parsed.value().imagePath);
            if (!names.insert(frame.name).second) {
                s.error("FML-ATLAS-041", "Duplicate frame in numbered atlas", firstPath);
                return Result<SparrowAtlas>::fail("Invalid numbered atlas");
            }
        }
        for (int page=2; page<=33; ++page) {
            const std::string path=folder+std::to_string(page)+".xml";
            const std::string pageText=readText(path);
            if (pageText.empty()) break;
            if (page==33) {
                s.error("FML-ATLAS-042", "Numbered atlas exceeds 32 pages", firstPath);
                return Result<SparrowAtlas>::fail("Invalid numbered atlas");
            }
            auto next=parseSparrowAtlas(pageText,path,s);
            if (!next || parsed.value().frames.size()+next.value().frames.size()>32768) {
                return Result<SparrowAtlas>::fail("Invalid numbered atlas");
            }
            for (auto frame:next.value().frames) {
                if (!names.insert(frame.name).second) {
                    s.error("FML-ATLAS-041", "Duplicate frame in numbered atlas", path);
                    return Result<SparrowAtlas>::fail("Invalid numbered atlas");
                }
                frame.sourceImage=folder+(next.value().imagePath.empty()?std::to_string(page)+".png":next.value().imagePath);
                parsed.value().byPrefix[SparrowAtlas::stripFrameNumber(frame.name)].push_back(parsed.value().frames.size());
                parsed.value().frames.push_back(std::move(frame));
            }
        }
    }
    sortAtlasAnimationFrames(parsed.value());
    return parsed;
}

}  // namespace fml
