// fml_formats — El manifiesto de un porteo, con huellas.
//
// EL PROBLEMA QUE RESUELVE. Un import mejora, y entonces hay que rehacer lo que
// se trajo antes. Pero entre medias el usuario ha podido tocar los archivos, y
// esos son suyos. Sin una forma de distinguir "esto lo escribi yo y sigue igual"
// de "esto lo ha tocado alguien", solo quedan dos salidas malas: no actualizar
// nunca -y dejar seis escenarios rotos en el proyecto- o actualizar siempre -y
// borrarle el trabajo a alguien sin avisar-.
//
// LA REGLA. Se guarda la huella de lo que FML escribio. Al volver, se compara
// con lo que hay en disco:
//
//   coincide       -> es nuestro y esta intacto: se puede actualizar solo
//   no coincide    -> lo han editado: NO se toca, se propone aparte
//   no hay huella  -> no se puede demostrar nada: se trata como editado
//
// El tercer caso es el que importa de verdad. Los manifiestos viejos no traen
// huella, asi que lo que ya esta importado NO se reescribe solo aunque este
// desfasado: se propone. Frente a la duda, lo del usuario gana.
#pragma once

#include "../fml_core/Diagnostics.hpp"   // Result<T>
#include "../fml_core/PortDiagnostic.hpp"

#include <string>
#include <vector>

namespace fml {

// Que es cada archivo dentro del porteo. Los nombres son los que ya escribia
// el importador; se conservan para que un manifiesto viejo siga leyendose.
enum class PortFileRole {
    PreservedOriginal,   // copia tal cual del mod de origen
    Generated,           // lo escribio FML y se puede rehacer
    Archived,            // va a `psych-scripts/`, donde el motor no lo lee
    Unknown,             // un rol que esta version no conoce: se conserva
};

const char* toString(PortFileRole role);
PortFileRole portFileRoleFromString(const std::string& text);

struct PortFileRecord {
    std::string  path;          // ruta dentro del proyecto
    std::string  source;        // de donde salio, si vino de fuera
    PortFileRole role = PortFileRole::Unknown;
    std::string  rawStatus;     // el texto original, para no perderlo al reescribir
    // Huella de lo que FML dejo escrito. Vacia en los manifiestos anteriores a
    // esta version, y esa ausencia es informacion: significa "no se puede
    // demostrar que siga intacto".
    std::string  generatedSha;
    std::string  sourceSha;     // huella del original, para ver si cambio el mod
};

struct PortManifest {
    // Sube cuando cambia el formato. Un manifiesto sin este campo es de antes
    // de que hubiera huellas, y se lee igual.
    int         version = 0;
    std::string songId;
    std::vector<PortFileRecord> files;
    // Todo lo que el manifiesto traia y esta version no entiende se guarda tal
    // cual y se vuelve a escribir: actualizar FML no puede perder datos que
    // escribio otra version.
    std::string preservedJson;

    const PortFileRecord* find(const std::string& path) const;
};

// Version que escribe esta build.
constexpr int kPortManifestVersion = 1;

// Que hacer con un archivo que el importador quiere volver a escribir.
enum class UpdatePlan {
    Write,            // no existe todavia
    Update,           // existe, es nuestro y esta intacto
    KeepAndPropose,   // existe y no se puede demostrar que sea nuestro e intacto
    Identical,        // existe y ya es exactamente lo que ibamos a escribir
};

const char* toString(UpdatePlan plan);

// `currentBytes` es lo que hay AHORA en disco (vacio si no existe el archivo).
// `nextBytes` es lo que el importador quiere escribir.
//
// `reason` recibe, cuando el plan es `KeepAndPropose`, el pendiente con el
// motivo: sin el, la interfaz solo puede decir "no se actualizo" y eso no se
// puede accionar.
UpdatePlan planUpdate(const PortManifest& manifest, const std::string& path,
                      const std::string& currentBytes,
                      const std::string& nextBytes,
                      PortDiagnostic* reason = nullptr);

// Lee un manifiesto. Nunca falla por campos desconocidos ni por un manifiesto
// de una version anterior; eso es exactamente lo que tiene que seguir abriendo.
Result<PortManifest> readPortManifest(const std::string& jsonText);

// Lo escribe con la version actual, conservando lo que no entiende.
std::string writePortManifest(const PortManifest& manifest);

}  // namespace fml
