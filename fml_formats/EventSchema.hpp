// fml_formats — Esquema de parametros de los eventos de chart.
//
// CORPUS §17 decia que los eventos custom traen su propio esquema de UI. Al
// leer `backend/chart/EventsData.hx` resulta que la cosa es mejor todavia: los
// **14 eventos integrados** del motor tambien estan declarados como datos, con
// tipo, rango, paso, decimales y valor por defecto. Y los del mod se declaran
// en el mismo lenguaje.
//
// El motor evalua el campo `type` con HScript:
//
//     hscriptInterp.variables.set("Bool", TBool);
//     hscriptInterp.variables.set("Float", function(?min,?max,?step,?precision) ...);
//     hscriptInterp.variables.set("DropDown", ...varargs...);
//
// Pero las formas que aparecen de verdad son literales — `Bool`,
// `Float(0.1, 10, 0.01, 2)`, `DropDown('In','Out','InOut')` — asi que se pueden
// leer con un parser de texto de treinta lineas. **No hace falta ejecutar
// HScript para construir el inspector de un evento**, ni de los del motor ni de
// los del mod. Es el mismo regalo que los stages declarativos.
#pragma once

#include "../fml_core/Model.hpp"

#include <string>
#include <vector>

namespace fml {

enum class EventParamKind {
    Bool,
    Int,
    Float,
    String,
    StrumLine,    // indice de strumline: se ofrece la lista real del chart
    ColorWheel,
    DropDown,
    Character,    // se ofrece la lista real de personajes del mod
    Stage,        // idem con los stages
    Unknown,
};

struct EventParam {
    std::string    name;
    EventParamKind kind = EventParamKind::Unknown;

    bool  hasMin = false, hasMax = false;
    float min = 0.0f, max = 0.0f;
    float step = 1.0f;
    int   precision = 2;

    std::vector<std::string> options;   // DropDown

    // Literal JSON del valor por defecto (`"dad"`, `1`, `true`).
    std::string defaultJson;

    // El motor omite al guardar los parametros marcados asi cuyo valor sea el
    // de por defecto (`saveIfDefault: false`). Se respeta para no engordar los
    // charts con parametros que el motor no habria escrito.
    bool saveIfDefault = true;

    std::string rawType;   // lo que decia el archivo, para poder enseñarlo
};

struct EventSchema {
    std::string             name;
    std::vector<EventParam> params;
    bool                    builtin = false;
    std::string             scriptPath;   // .hx del mod, si lo hay
};

// Lee una declaracion de tipo (`"Float(0.1, 10, 0.01, 2)"`, `" StrumLine"`).
// Tolera espacios sobrantes: el corpus tiene `" StrumLine"` con espacio inicial.
EventParam parseEventParamType(const std::string& rawType);

// Los 14 integrados, copiados de `EventsData.defaultEventsList` y
// `defaultEventsParams`.
const std::vector<EventSchema>& builtinEventSchemas();

// Integrados + los del mod. Los del mod con el mismo nombre SUSTITUYEN al
// integrado, que es lo que hace `eventsParams.set` en reloadEvents.
std::vector<EventSchema> buildEventCatalog(const ProjectIndex& px);

// Valor por defecto de un evento entero, como literales JSON listos para
// escribir en `params`.
std::vector<std::string> defaultEventParams(const EventSchema& schema);

}  // namespace fml
