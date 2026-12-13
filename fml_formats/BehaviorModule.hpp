// fml_formats — Que partes del comportamiento se pueden encender sin romper.
//
// EL PROBLEMA. Un porteo entrega 234 sentencias de HScript con 133 huecos. La
// pregunta util no es "cuanto salio" sino "que puedo activar ya sin que quede
// algo a medias en pantalla". Y esa pregunta no se responde por archivo: en
// Boxing Match WG, `endFly` apaga el decorado del vuelo y `beginFinalPhase`
// enciende el de la fase final, y viven en el mismo archivo pero tocan objetos
// distintos; mientras que el script de la cancion y el escenario son archivos
// distintos y son la MISMA secuencia.
//
// LA REGLA DEL PLAN (seccion G), literal: "no activar una instruccion que
// oculta el stage si el modulo que debe mostrar su reemplazo esta bloqueado".
// Para poder cumplirla hay que saber que fases pertenecen juntas.
//
// COMO SE AGRUPA. Dos fases son del mismo modulo si una llama a la otra o si
// tocan el mismo objeto. No por archivo: el archivo es donde el mod decidio
// escribirlo, no donde estan las dependencias.
//
// LO QUE NO HACE. No instala nada ni decide por el usuario: dice que estado
// tiene cada modulo y por que. Activar es una decision, y una decision necesita
// el motivo delante.
#pragma once

#include "PortProject.hpp"

#include <string>
#include <vector>

namespace fml {

// Los siete estados del plan, en orden de menos a mas hecho. `Blocked` no es
// el peor: es el que tiene arreglo conocido.
enum class ModuleState {
    Detected,     // se vio, no se ha traducido
    Preserved,    // viaja como material de consulta, sin ejecutarse
    Translated,   // hay HScript, pero con huecos
    Verified,     // hay HScript y no le falta nada
    Approximate,  // funciona, pero alguna pieza no es fiel
    Blocked,      // depende de algo que no entro
};

const char* toString(ModuleState state);

struct Module {
    std::string name;              // el de su fase mas visible
    // Fases que lo componen, como (script, fase) del proyecto.
    std::vector<std::pair<std::size_t, std::size_t>> phases;
    std::vector<std::string> objects;    // lo que toca, sin repetir
    std::vector<std::string> calls;      // a que otras fases llama
    std::vector<std::size_t> dependsOn;  // indices de otros modulos

    ModuleState state = ModuleState::Detected;
    // Por que esta bloqueado o es aproximado. Vacio si no lo esta.
    std::string reason;
    int pendings = 0;

    std::size_t touches() const { return objects.size(); }
};

struct ModuleSet {
    std::vector<Module> modules;

    // Cuantos se pueden activar tal cual: verificados y aproximados que el
    // usuario acepte. Los bloqueados no cuentan.
    int activatable() const;
};

// Agrupa el proyecto en modulos y decide el estado de cada uno, propagando el
// bloqueo: si A depende de B y B esta bloqueado, A tambien.
ModuleSet buildModules(const PortProject& project);

// Las lineas de modulos para el informe.
std::string modulesReport(const PortProject& project, const ModuleSet& modules);

}  // namespace fml
