// Optional, data-driven XML shader timelines -> Codename HScript.
// No source script is executed. Unknown instructions prevent activation.
#pragma once
#include "../fml_core/Chart.hpp"
#include "ShaderDefaults.hpp"
#include "../../third_party/pugixml.hpp"
#include "../../third_party/json.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace fml {
enum class XmlDurationUnit { Steps, Beats, Seconds, Milliseconds };
struct XmlModchartPort {
    bool recognized = false, complete = false;
    int instructions = 0, converted = 0;
    std::string hscript;
    // Exact pre-sidecar output, used ONLY to recognize untouched older exports.
    std::string legacyHscript;
    nlohmann::ordered_json initialValues = nlohmann::ordered_json::array();
    std::vector<std::string> issues, shaders;
};

inline XmlModchartPort portXmlModchart(const std::string& source,
        const TimeMap& timing, XmlDurationUnit durationUnit = XmlDurationUnit::Steps,
        const std::map<std::string,std::string>& shaderDefaults = {}) {
    using json = nlohmann::ordered_json;
    XmlModchartPort out;
    pugi::xml_document doc;
    if (!doc.load_buffer(source.data(), source.size())) return out;
    const auto root = doc.document_element();
    if (std::string(root.name()) != "Modchart") return out;
    out.recognized = true;
    auto issue = [&](const std::string& message) { out.issues.push_back(message); };
    if (root.attribute("noteModchart").as_bool())
        issue("Este XML tambien declara modchart de notas: requiere un adaptador de columnas.");
    for (const auto a : root.attributes()) if (std::string(a.name()) != "noteModchart")
        issue("Atributo de Modchart no soportado: " + std::string(a.name()));
    auto numeric = [](const pugi::xml_attribute a, double& v) {
        if (!a || !*a.value()) return false;
        char* end = nullptr; v = std::strtod(a.value(), &end);
        return end != a.value() && *end == 0 && std::isfinite(v);
    };
    auto key = [](const std::string& s) {
        return !s.empty() && s.front() != '/' && s.find("..") == std::string::npos &&
            s.find_first_of("\\:\r\n") == std::string::npos;
    };
    const std::set<std::string> eases = {
        "linear", "quadIn", "quadOut", "quadInOut", "cubeIn", "cubeOut", "cubeInOut",
        "quartIn", "quartOut", "quartInOut", "quintIn", "quintOut", "quintInOut",
        "sineIn", "sineOut", "sineInOut", "expoIn", "expoOut", "expoInOut",
        "circIn", "circOut", "circInOut", "backIn", "backOut", "backInOut",
        "bounceIn", "bounceOut", "bounceInOut", "elasticIn", "elasticOut", "elasticInOut"
    };
    std::map<std::string,int> shaderIds, uniformIds;
    json initial = json::array(), defaults = json::array(), attachments = json::array(), rows = json::array();
    for (const auto container : root.children()) {
        if (container.type() != pugi::node_element) continue;
        const std::string section = container.name();
        if (section != "Init" && section != "Events") {
            issue("Bloque no soportado: " + section); continue;
        }
        for (const auto a : container.attributes())
            issue("Atributo de bloque no soportado: " + std::string(a.name()));
        for (const auto event : container.children()) {
            if (event.type() != pugi::node_element) continue;
            ++out.instructions;
            if (out.instructions > 50000) { issue("El XML supera el limite de 50000 instrucciones."); return out; }
            const std::string type = event.attribute("type").value();
            const auto at = out.issues.size();
            auto fail = [&](const std::string& why) { issue("Instruccion " + std::to_string(out.instructions) + " (" + type + "): " + why); };
            if (std::string(event.name()) != "Event") { fail("nodo no soportado"); continue; }
            for (const auto child : event.children()) if (child.type() == pugi::node_element)
                fail("contiene logica anidada no soportada");
            const std::string name = event.attribute("name").value();
            double t = 0, step = 0, duration = 0;
            if (section != "Init") {
                if (numeric(event.attribute("step"), step)) t = timing.msAtBeat(step / 4.0);
                else if (numeric(event.attribute("beat"), step)) t = timing.msAtBeat(step);
                else if (!numeric(event.attribute("timeMs"), t)) fail("falta step, beat o timeMs explicito");
                if (t < 0) fail("tiempo negativo");
            }
            std::set<std::string> allowed{"type","name"};
            if (section != "Init") allowed.insert({"step","beat","timeMs"});
            if (type == "initShader") allowed.insert("shader");
            else if (type == "setCameraShader") allowed.insert("camera");
            else if (type == "setShaderProperty") allowed.insert({"property","value"});
            else if (type == "tweenShaderProperty") allowed.insert({"property","value","startValue","time","ease"});
            else fail("sin equivalente; el original se conserva");
            for (const auto a : event.attributes()) if (!allowed.count(a.name()))
                fail("atributo no soportado: " + std::string(a.name()));
            if (name.empty()) fail("falta el nombre de instancia del shader");
            if (type == "initShader") {
                const std::string file = event.attribute("shader").value();
                if (section != "Init") fail("creacion tardia de shaders no soportada");
                if (!key(file)) fail("ruta de shader no valida");
                if (shaderIds.count(name)) fail("instancia de shader duplicada");
                if (out.issues.size() == at) {
                    shaderIds[name] = static_cast<int>(out.shaders.size());
                    out.shaders.push_back(file); ++out.converted;
                    const auto sidecar = shaderDefaults.find(file);
                    if (sidecar != shaderDefaults.end()) {
                        const auto parsed = parseShaderDefaults(sidecar->second);
                        for (const auto& problem : parsed.issues) fail(file + ".txt: " + problem);
                        for (auto value = parsed.values.begin(); value != parsed.values.end(); ++value)
                            defaults.push_back({shaderIds[name],value.key(),value.value()});
                    }
                }
                continue;
            }
            if (!shaderIds.count(name)) fail("shader no declarado previamente en Init");
            if (out.issues.size() != at) continue;
            const int shader = shaderIds[name];
            if (type == "setCameraShader") {
                const std::string camera = event.attribute("camera").value();
                if (section != "Init") fail("cambio tardio de cadena de shaders no soportado");
                if (camera != "game" && camera != "hud") fail("camara sin equivalente: " + camera);
                if (out.issues.size() == at) { attachments.push_back({shader,camera}); ++out.converted; }
                continue;
            }
            double value = 0, from = 0;
            const std::string property = event.attribute("property").value();
            if (property.empty()) fail("falta el parametro del shader");
            if (!numeric(event.attribute("value"), value)) fail("solo se admiten parametros numericos finitos");
            std::string ease = "linear";
            if (type == "tweenShaderProperty") {
                if (section == "Init") fail("tween dentro de Init no soportado");
                if (!numeric(event.attribute("startValue"), from)) fail("falta startValue explicito");
                if (!numeric(event.attribute("time"), duration) || duration < 0) fail("duracion invalida");
                ease = event.attribute("ease").as_string("linear");
                if (!eases.count(ease)) fail("curva sin equivalente: " + ease);
                if (durationUnit == XmlDurationUnit::Steps || durationUnit == XmlDurationUnit::Beats) {
                    const double beats = duration / (durationUnit == XmlDurationUnit::Steps ? 4.0 : 1.0);
                    duration = timing.msAtBeat(timing.beatAt(t) + beats) - t;
                } else if (durationUnit == XmlDurationUnit::Seconds) duration *= 1000.0;
            } else from = value;
            if (out.issues.size() != at) continue;
            const std::string uniform = std::to_string(shader) + ":" + property;
            if (!uniformIds.count(uniform)) uniformIds[uniform] = static_cast<int>(uniformIds.size());
            if (section == "Init") initial.push_back({shader,property,value});
            else rows.push_back({t,duration,shader,property,from,value,ease,uniformIds[uniform]});
            ++out.converted;
        }
    }
    if (out.instructions == 0) issue("El XML no contiene instrucciones de comportamiento.");
    std::stable_sort(rows.begin(),rows.end(),[](const json& a,const json& b) { return a[0].template get<double>() < b[0].template get<double>(); });
    // Sidecar defaults precede explicit Init values. The first future tween's
    // startValue is a fallback only, never an override of an authored default.
    json authored = defaults;
    for (const auto& value : initial) authored.push_back(value);
    std::set<std::string> authoredKeys;
    for (const auto& v : authored) authoredKeys.insert(v[0].dump() + ":" + v[1].get<std::string>());
    for (const auto& row : rows) {
        const auto uniform = row[2].dump() + ":" + row[3].get<std::string>();
        if (authoredKeys.insert(uniform).second) authored.push_back({row[2],row[3],row[4]});
    }
    out.initialValues = authored;
    // Retain the previous deterministic output for safe legacy comparisons.
    // A backwards seek restores declared values, not the previous frame.
    std::set<std::string> initialized;
    for (const auto& v : initial) initialized.insert(v[0].dump() + ":" + v[1].get<std::string>());
    for (const auto& row : rows) {
        const auto uniform = row[2].dump() + ":" + row[3].get<std::string>();
        if (initialized.insert(uniform).second) initial.push_back({row[2],row[3],row[4]});
    }
    out.complete = out.issues.empty() && out.instructions > 0;
    if (!out.complete) return out; // never emit a partial program as executable
    out.hscript = "// FML: XML shader timeline converted to Codename. Original preserved.\n";
    out.hscript += "var __xmlFiles = " + json(out.shaders).dump() + ";\n";
    out.hscript += "var __xmlInit = " + initial.dump() + ";\n";
    out.hscript += "var __xmlAttach = " + attachments.dump() + ";\n";
    out.hscript += "var __xmlRows = " + rows.dump() + ";\n";
    out.hscript += "var __xmlUniformCount = " + std::to_string(uniformIds.size()) + ";\n";
    out.hscript += R"HX(var __xmlShaders = [];
var __xmlEases = [];
var __xmlLive = [];
var __xmlCursor = 0;
var __xmlLast = -1.0e30;
function __xmlCamera(name) { return name == "hud" ? camHUD : camGame; }
// UN UNIFORM NO ES UN CAMPO DEL SHADER. Vive en `shader.data.<nombre>` como
// ShaderParameter, y la puerta que lo escribe es `hset`: la misma que usa el
// interprete de Codename cuando escribes `shader.x = 1`
// (FunkinShader.hx:548).
//
// Antes esto era `Reflect.setProperty`, que escribe un CAMPO del objeto. El
// motor tiene uno con ese nombre -guarda el ShaderParameter,
// FunkinShader.hx:520-, asi que la escritura no fallaba: pisaba el parametro
// con un numero y el uniform se quedaba en su valor por defecto. Silencioso.
//
// En `ColorFillEffect` el valor neutro es `fade = 1`, no 0: con 0 el shader
// devuelve el color de relleno en vez de la escena. Un uniform sin escribir
// vale 0, y ese shader se engancha a camGame Y camHUD. Resultado: la partida
// entera en negro, mientras la vista previa se veia bien.
function __xmlSet(shader, name, value) { shader.hset(name, value); }
function __xmlReset() {
    __xmlLive = [];
    for (i in 0...__xmlUniformCount) __xmlLive.push(-1);
    for (v in __xmlInit) __xmlSet(__xmlShaders[v[0]], v[1], v[2]);
    __xmlCursor = 0;
}
function __xmlApply(now) {
    if (now < __xmlLast) __xmlReset();
    while (__xmlCursor < __xmlRows.length && __xmlRows[__xmlCursor][0] <= now) {
        var row = __xmlRows[__xmlCursor];
        __xmlLive[row[7]] = __xmlCursor;
        __xmlCursor++;
    }
    for (index in __xmlLive) if (index >= 0) {
        var row = __xmlRows[index];
        var ratio = row[1] <= 0 ? 1 : Math.max(0, Math.min(1, (now - row[0]) / row[1]));
        var value = row[4] + (row[5] - row[4]) * __xmlEases[index](ratio);
        __xmlSet(__xmlShaders[row[2]], row[3], value);
    }
    __xmlLast = now;
}
function postCreate() {
    for (file in __xmlFiles) __xmlShaders.push(new CustomShader(file));
    for (row in __xmlRows) __xmlEases.push(CoolUtil.flxeaseFromString(row[6]));
    for (entry in __xmlAttach) __xmlCamera(entry[1]).addShader(__xmlShaders[entry[0]]);
    __xmlReset();
    __xmlApply(Conductor.songPosition);
}
function postUpdate(elapsed) { __xmlApply(Conductor.songPosition); }
function destroy() {
    for (entry in __xmlAttach) if (entry[0] < __xmlShaders.length)
        __xmlCamera(entry[1]).removeShader(__xmlShaders[entry[0]]);
}
)HX";
    out.legacyHscript = out.hscript;
    const std::string oldInit = "var __xmlInit = " + initial.dump() + ";\n";
    const auto initAt = out.hscript.find(oldInit);
    out.hscript.replace(initAt, oldInit.size(), "var __xmlInit = " + authored.dump() + ";\n");
    out.hscript.insert(0, "// FML XML port v2: authored shader defaults preserved.\n");
    return out;
}

inline bool isUntouchedLegacyXmlPort(std::string existing, std::string expected) {
    // SafeWriter preserves text, but editors/platforms can normalize newlines.
    const auto normalize = [](std::string& text) {
        std::string out; out.reserve(text.size());
        for (size_t i = 0; i < text.size(); ++i)
            if (text[i] != '\r' || i + 1 == text.size() || text[i + 1] != '\n') out += text[i];
        text = std::move(out);
    };
    normalize(existing); normalize(expected);
    return !expected.empty() && existing == expected;
}
} // namespace fml
