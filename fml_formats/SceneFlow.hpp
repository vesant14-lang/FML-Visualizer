// fml_formats — El flujo de una cancion: sus fases y que hace cada una.
//
// QUE PROBLEMA RESUELVE. El emisor entrega HScript correcto pero PLANO: una
// lista de funciones. Mirandolo no se sabe que la cancion tiene un vuelo que
// acaba en el step 528, ni que en el 2816 cambia de acto y aparecen 104
// objetos. Esa informacion esta en el script -en los `if curStep == N`, en los
// hooks y en las llamadas entre archivos- pero disuelta, y sin ella no hay
// preview por fases ni forma de decir "esto de aqui es lo que falta".
//
// QUE ES UNA FASE. Un disparador y lo que pasa cuando salta. El disparador
// puede ser un instante (`curStep == 528`), un momento del ciclo de vida
// (`onCreate`), un evento del chart, o una llamada que llega desde OTRO script
// -que es como Boxing Match WG monta su secuencia: el script de la cancion
// llama a `endFly`, definida en el escenario-.
//
// QUE NO ES. No es una simulacion: nada se ejecuta. Una fase dice que llamadas
// hay dentro y a que objetos tocan, no que aspecto tendra la pantalla. Y las
// fases con disparador continuo -`onUpdate`- se marcan como tales en vez de
// fingir que ocurren en un instante.
#pragma once

#include "../fml_core/PortDiagnostic.hpp"
#include "LuaAst.hpp"

#include <string>
#include <vector>

namespace fml {
namespace flow {

// De donde sale la fase. No es una escala: son orígenes distintos y cada uno
// se recorre de otra manera.
enum class Trigger {
    Create,      // onCreate / onCreatePost: el estado inicial
    Step,        // `curStep == N` dentro de onStepHit
    Beat,        // `curBeat == N` dentro de onBeatHit
    Section,     // onSectionHit
    SongStart,
    SongEnd,
    Event,       // onEvent(nombre, ...)
    ScriptCall,  // una funcion que llega por `callOnLuas` desde otro archivo
    Continuous,  // onUpdate y familia: NO es un instante
};

const char* toString(Trigger trigger);

// Una llamada dentro de una fase, con a quien toca. `targets` sale del primer
// argumento cuando es una cadena literal, que es como Psych nombra a sus
// objetos; si no se sabe, va vacio y eso tambien es informacion.
struct Action {
    std::string name;
    int         line = 0;
    std::vector<std::string> targets;
};

struct Phase {
    Trigger     trigger = Trigger::Create;
    // Instante del disparador cuando lo hay: step o beat. -1 si no aplica.
    double      at = -1.0;
    std::string name;      // el hook, el evento o la funcion
    int         line = 0;
    std::vector<Action> actions;
    // A que funciones de OTROS scripts llama esta fase. Es lo que convierte
    // una lista de fases en una secuencia.
    std::vector<std::string> calls;

    // Cuantas de sus acciones tocan objetos, personajes o camara. Sirve para
    // ordenar el informe: una fase que solo lee no es la que hay que mirar.
    std::size_t touches() const;
};

struct Scene {
    std::vector<Phase> phases;   // las de instante conocido, en orden
    PortDiagnostics    pending;

    // Las funciones que este script DEFINE y que nadie llama desde aqui: son
    // las candidatas a recibir un `callOnLuas` de otro archivo.
    std::vector<std::string> entryPointsForOthers;
};

struct FlowOptions {
    std::string path;
    int maxDepth = 48;
};

Scene buildScene(const lua::Chunk& chunk, const FlowOptions& options);

}  // namespace flow
}  // namespace fml
