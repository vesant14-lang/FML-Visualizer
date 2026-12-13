// fml_formats — Traductor de Lua a HScript.
//
// POR QUE UN TRADUCTOR Y NO UN INTERPRETE. Codename dice literalmente "Lua is
// not supported in this engine. Use HScript instead." y devuelve un DummyScript
// (`Script.hx:243-245`). Interpretar Lua dentro de FML enseñaria efectos que el
// juego nunca va a ejecutar: lo contrario de una herramienta de fidelidad. Un
// traductor, en cambio, devuelve un `.hx` que es del usuario, corre en un
// Codename de fabrica y se puede leer y corregir a mano.
//
// QUE SE PUEDE Y QUE NO. Medido sobre los 111 `.lua` que hay en disco (40.445
// lineas, de dos mods y dos motores distintos): el lenguaje que usan es un
// subconjunto pequeño y cerrado. Cero metatablas, cero `goto`, cero funciones
// anonimas, cero `pcall`, cero `string.format`, cero tablas con clave. Lo que
// si hay: funciones, locales, if/elseif, for numerico, tablas de array,
// indexado, concatenacion y llamadas.
//
// El reparto de las llamadas dice donde esta el limite honesto:
//
//   23%  funciones que define el propio script   -> se traducen enteras
//    4%  libreria estandar de Lua                -> mecanico
//    5%  API de Psych declarada en `psychlua/`   -> tabla
//   68%  API de Leather Engine                   -> se marca, no se adivina
//
// Ese 68% no es un dialecto vago: es la API de **Leather Engine 0.4.2**
// (`vc-leather-build`, github.com/Leather128/LeatherEngine), de donde vienen
// `setActorX`, `getRenderedNoteWidth`, `initShader` y compania. Su codigo NO
// esta en disco, asi que sus equivalencias no se pueden citar de una fuente y
// no se inventan.
//
// O sea: la estructura, el control de flujo y los tiempos sobreviven; las
// llamadas a APIs que no estan en la tabla quedan marcadas para que una persona
// las mire. Eso sigue siendo un adelanto enorme sobre reescribir 11.000 lineas,
// y sobre todo NO MIENTE.
//
// LA TABLA ES DATO, NO CODIGO. Es lo que hace que esto sea general: cada motor
// con Lua trae su propio dialecto, asi que la correspondencia se carga de
// un archivo de texto que el usuario puede ampliar. La tabla que viene de serie
// se siembra de `psychlua/` del propio Psych y de lo que FML ya sabe dibujar.
#pragma once

#include <map>
#include <string>
#include <vector>

namespace fml {

// Un aviso ubicado en el `.lua` de origen. No son errores: son las decisiones
// que una persona tiene que revisar.
struct LuaPortNote {
    int         line = 0;
    std::string code;      // FML-LUA-###
    std::string message;
};

struct LuaPortResult {
    bool        ok = false;         // se pudo leer el archivo entero
    std::string hscript;            // el .hx generado
    std::string error;              // si ok=false, donde se atasco
    int         errorLine = 0;
    std::vector<LuaPortNote> notes;
    int  functions = 0;
    int  calls = 0;
    int  mappedCalls = 0;
    int  unmappedCalls = 0;
    std::vector<std::string> unmappedNames;  // ordenados, sin repetir
};

// Correspondencia de nombres. Vacia es valida: entonces todo sale marcado.
struct LuaApiMap {
    // nombre en Lua -> expresion en HScript. El valor puede ser un nombre
    // (`cameraShake` -> `camGame.shake`) y se sustituye tal cual antes del
    // parentesis; los argumentos no se tocan.
    std::map<std::string, std::string> functions;
    // Hook de Lua -> hook de Codename (`createPost` -> `postCreate`).
    std::map<std::string, std::string> hooks;
};

// La que viene de serie. Documentada y citada en el .cpp.
LuaApiMap defaultLuaApiMap();

// Formato de archivo, una linea por entrada, `#` para comentarios:
//   funcion: setActorX = actor.x
//   hook:    hook createPost = postCreate
LuaApiMap parseLuaApiMap(const std::string& text, const LuaApiMap& base);

LuaPortResult portLuaToHScript(const std::string& source,
                               const std::string& sourceName,
                               const LuaApiMap& map);

}  // namespace fml
