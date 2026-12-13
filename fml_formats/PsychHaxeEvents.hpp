// Optional Haxe -> HScript draft for literal camera actions in chart-driven
// triggerEventNote dispatchers. Unknown actions NEVER become executable stubs.
// A partial draft stays in psych-scripts/, with per-event source diagnostics.
#pragma once
#include "PsychHaxeSource.hpp"
#include "../fml_core/Chart.hpp"

namespace fml::psych::hx {
struct EventPort {
    int matched = 0, converted = 0;
    bool complete = false;
    std::string hscript;
    Value report = Value::array();
};
inline EventPort portEvents(const Document& d, const UniversalChart& chart,
        const std::string& stageId, const std::string& songName) {
    EventPort out;
    const auto body = d.function("triggerEventNote");
    if (!d.error.empty() || body.empty()) {
        out.report.push_back({{"pending",d.error.empty() ? "No se encontro triggerEventNote en este fuente." : d.error}});
        return out;
    }
    TimeMap timing; timing.build(chart);
    std::string functions;
    bool pending = false;
    std::set<std::string> handlers;
    size_t total = 0;
    for (const auto& event : chart.events) {
        if (++total > 10000) { out.report.push_back({{"pending","Limite de 10000 eventos alcanzado."}}); pending = true; break; }
        Walker w{d}; w.env = context(stageId,songName);
        w.env["Conductor.bpm"] = timing.bpmAt(event.timeMs);
        w.env["eventName"] = event.name;
        w.env["value1"] = event.params.empty() ? "" : event.params[0];
        w.env["value2"] = event.params.size() < 2 ? "" : event.params[1];
        std::set<std::string> locals, dispatch;
        std::string actions;
        int actionCount = 0;
        const auto emit = [&](const std::string& s) { actions += "        " + s + "\n"; ++actionCount; };
        const auto targetProperty = [](const std::string& s) {
            return s == "defaultCamZoom" || s == "camGame.zoom" || s == "camGame.angle" ||
                s == "camGame.alpha" || s == "camHUD.zoom" || s == "camHUD.angle" || s == "camHUD.alpha";
        };
        w.statement = [&](Range r, bool, Walker& state) {
            auto eval = [&](Range x) { return evaluate(d,x,state.env); };
            std::string lhs, op, name; Range rhs; std::vector<Range> args;
            if (assignment(d,r,lhs,rhs,op)) {
                const auto value = eval(rhs);
                const bool local = d.is(r.begin,"var") || d.is(r.begin,"final") || locals.count(lhs);
                if (local) {
                    locals.insert(lhs);
                    if (op == "=" && !value.is_null()) state.env[lhs] = value;
                    else { state.env.erase(lhs); if (op != "=") state.issue(r,"Asignacion local no soportada"); }
                    return;
                }
                if (targetProperty(lhs) && value.is_number() && std::isfinite(value.get<double>())) {
                    emit(lhs + " " + op + " " + value.dump() + ";"); return;
                }
                state.issue(r,"Estado/propiedad requiere adaptar la API del motor"); return;
            }
            if (!call(d,r,name,args)) { state.issue(r,"Instruccion Haxe pendiente"); return; }
            if (name == "triggerEventNote" && args.size() >= 3) {
                const auto next = eval(args[0]), a = eval(args[1]), b = eval(args[2]);
                if (!next.is_string() || a.is_null() || b.is_null()) { state.issue(r,"Despacho de evento dinamico"); return; }
                const auto key = next.dump() + a.dump() + b.dump();
                if (dispatch.size() >= 8 || !dispatch.insert(key).second) { state.issue(r,"Despacho recursivo omitido"); return; }
                const auto saved = state.env;
                state.env["eventName"] = next; state.env["value1"] = stringValue(a); state.env["value2"] = stringValue(b);
                const auto before = state.matchedEvents;
                state.run(body,true,static_cast<int>(dispatch.size()));
                if (state.matchedEvents == before) state.issue(r,"El evento delegado no tiene una rama en este fuente");
                state.env = saved;
                state.halted = false;
                return;
            }
            // Bookkeeping containers hold the tween object. Dropping that
            // ownership changes cancellation semantics, so this remains a
            // draft whenever the original wraps a tween in push/assignment.
            if (name.size() > 5 && name.substr(name.size()-5) == ".push" && args.size() == 1) {
                state.issue(r,"Contenedor de tween: revisar cancelacion y ciclo de vida");
                if (!call(d,args[0],name,args)) return;
            }
            if (name == "FlxTween.tween" && args.size() >= 3 && args.size() <= 4) {
                const auto target = d.text(args[0]);
                const auto duration = eval(args[2]);
                bool ok = (target == "camGame" || target == "camHUD") && duration.is_number() &&
                    duration.get<double>() >= 0 && duration.get<double>() <= 3600;
                std::string props, options;
                if (!d.is(args[1].begin,"{") || d.close(args[1].begin) != args[1].end-1) ok = false;
                else for (const auto part : d.split({args[1].begin+1,args[1].end-1})) {
                    if (part.end-part.begin < 3 || !d.is(part.begin+1,":")) { ok = false; continue; }
                    const auto prop = d.tokens[part.begin].text; const auto value = eval({part.begin+2,part.end});
                    if (d.tokens[part.begin].quoted || !targetProperty(target+"."+prop) || !value.is_number()) { ok = false; continue; }
                    props += (props.empty() ? "" : ", ") + prop + ": " + value.dump();
                }
                if (args.size() == 4) {
                    if (!d.is(args[3].begin,"{") || d.close(args[3].begin) != args[3].end-1) ok = false;
                    else for (const auto part : d.split({args[3].begin+1,args[3].end-1})) {
                        if (part.end-part.begin < 3 || !d.is(part.begin+1,":")) { ok = false; continue; }
                        const auto prop = d.tokens[part.begin].text; std::string literal;
                        if (prop == "ease") {
                            const auto ease = d.text({part.begin+2,part.end});
                            const std::set<std::string> allowed{"linear","quadIn","quadOut","quadInOut","cubeIn","cubeOut","cubeInOut",
                                "sineIn","sineOut","sineInOut","expoIn","expoOut","expoInOut","backIn","backOut","backInOut"};
                            if (ease.rfind("FlxEase.",0) == 0 && allowed.count(ease.substr(8))) literal = ease;
                        } else if (prop == "startDelay") {
                            const auto v = eval({part.begin+2,part.end});
                            if (v.is_number() && v.get<double>() >= 0 && v.get<double>() <= 3600) literal = v.dump();
                        }
                        if (literal.empty()) { ok = false; continue; }
                        options += (options.empty() ? "" : ", ") + prop + ": " + literal;
                    }
                }
                if (ok && !props.empty()) { emit("FlxTween.tween(" + target + ", {" + props + "}, " + duration.dump() +
                    (options.empty() ? "" : ", {" + options + "}") + ");"); return; }
            }
            state.issue(r,"Llamada requiere porteo: " + name);
        };
        w.run(body,true);
        if (w.matchedEvents == 0) {
            pending = true;
            out.report.push_back({{"timeMs",event.timeMs},{"event",event.name},
                {"pending",Value::array({"Sin equivalencia demostrada en este fuente; no se declara compatible."})}});
            continue;
        }
        ++out.matched; out.converted += actionCount;
        if (!w.issues.empty()) pending = true;
        out.report.push_back({{"timeMs",event.timeMs},{"event",event.name},{"params",event.params},
            {"actions",actionCount},{"pending",w.issues},{"status",w.issues.empty() ? "Subconjunto compatible" : "Borrador parcial; no activo"}});
        if (!actions.empty()) {
            std::string match = "e.name == " + Value(event.name).dump() + " && Math.abs(e.time - " + Value(event.timeMs).dump() + ") < 0.001";
            for (size_t i = 0; i < std::min(size_t(2),event.params.size()); ++i) match += " && e.params.length > " + std::to_string(i) +
                " && Std.string(e.params[" + std::to_string(i) + "]) == " + Value(event.params[i]).dump();
            if (handlers.insert(match).second) functions += "    if (" + match + ") {\n" + actions + "    }\n";
        }
    }
    out.complete = out.matched > 0 && out.converted > 0 && !pending;
    out.hscript = "// FML: Haxe source port DRAFT. Read the compatibility report before activation.\n"
        "// Only explicitly recognized camera instructions are present. Original source is preserved.\n"
        "import flixel.tweens.FlxTween;\nimport flixel.tweens.FlxEase;\n"
        "function onEvent(event) {\n    var e = event.event;\n    if (e == null) return;\n" + functions + "}\n";
    return out;
}
} // namespace fml::psych::hx
