// fml_formats — Personajes de Psych Engine.
//
// POR QUE NO SE DETECTA LA VERSION
//
// El JSON de personaje de Psych NO lleva version. Tampoco la lleva el
// `pack.json` del mod -Psych lo parsea como `Dynamic`, sin esquema-, ni el
// manifiesto de Lime -su `version: 2` es la del formato de manifiesto-, ni el
// ejecutable de un build empaquetado. Lo unico fiable es `gitVersion.txt`, y
// solo cuando el mod distribuye el motor entero, que no siempre pasa.
//
// La buena noticia es que casi no hace falta. Entre 0.6.x y 1.0.4 el
// `CharacterFile` solo ha GANADO campos -`vocals_file` y `_editor_isPlayer`- y
// el `AnimArray` es identico. Asi que no se soporta "una version": se soporta
// la FORMA.
//
//   1. Todo campo es opcional al leer, con el valor por defecto que usa el
//      propio motor, citado abajo. Que falte `vocals_file` no es un error: es
//      lo que significa un fichero anterior a que existiera.
//   2. Lo que no se reconoce SE CONSERVA. Es lo que hace que un Psych futuro
//      funcione sin tocar esto: cuando 1.1 anada un campo, FML lee lo que
//      conoce, deja el resto intacto y lo devuelve al guardar. DESIGN §33
//      prohibe borrar informacion desconocida.
//   3. Se informa de la FORMA, no de una version adivinada: que campos vinieron,
//      cuales faltaban y con que valor se rellenaron. «Faltan `vocals_file` y
//      `_editor_isPlayer`» es cierto y accionable; «esto es Psych 0.6.3» no se
//      puede saber, y si se dice se cree.
//
// SEMANTICA LEIDA DE `source/objects/Character.hx` (1.0.4), no supuesta:
//
//   flipX = (json.flip_x != isPlayer)      el flip EFECTIVO depende del lado que
//                                          ocupe; `flip_x` es el valor guardado
//   healthbar_colors ausente o < 3         -> [161, 161, 161]
//   vocals_file ausente                    -> ""
//   no_antialiasing                        -> antialiasing = !no_antialiasing
//   json.image                             puede ser una LISTA separada por
//                                          comas: `Paths.getMultiAtlas(split(','))`
//   images/<image>/Animation.json existe   -> es atlas de Animate, no Sparrow
//   anim.offsets ausente o < 2             -> (0, 0)
//   anim.loop                              -> `!!anim.loop`, o sea ausente = false
//
// Y el signo de los offsets NO se toca: Psych hace `offset.set(x, y)` sobre un
// FlxSprite y Flixel dibuja en `(x - offset)`, que es exactamente la convencion
// que ya usa FML (Scene.cpp:1074). Invertirlo aqui descolocaria todos los
// personajes importados sin que nada diera error.
#pragma once

#include "../fml_core/Diagnostics.hpp"
#include "../fml_core/Model.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace fml {

// Que traia el fichero. Es el informe honesto que sustituye a decir una
// version.
struct PsychCharacterShape {
    std::vector<std::string> present;   // campos conocidos que vinieron
    std::vector<std::string> missing;   // conocidos que no, y se pusieron por defecto
    std::vector<std::string> unknown;   // no reconocidos: se conservan tal cual
    // `true` si el fichero declara los campos que 1.0.4 anadio. No es «es
    // 1.0.4»: es «trae lo que 1.0.4 trae», que es lo unico comprobable.
    bool hasVocalsFile = false;
    bool hasEditorFlag = false;
};

struct PsychCharacterImport {
    UniversalCharacter character;
    PsychCharacterShape shape;
    std::vector<std::string> warnings;
    // Lo que Psych sabe y FML no modela. No se pierde: se guarda para poder
    // devolverlo y para poder ensenarlo.
    std::string vocalsFile;
    // Si `image` traia varias rutas separadas por comas. FML resuelve la
    // primera; las demas quedan aqui para poder decirlo.
    std::vector<std::string> extraImages;
    // El JSON original entero, sin tocar. Es lo que permite reescribir el
    // fichero sin perder nada de lo que no entendemos.
    std::string sourceJson;
};

// Lee un personaje de Psych. `id` es el nombre del fichero sin extension, que
// es como Psych lo identifica: el JSON no lleva nombre dentro.
Result<PsychCharacterImport> importPsychCharacter(const std::string& jsonText,
                                                  const std::string& id);

// Donde acabo el atlas del personaje.
//
// Psych busca primero en el mod y despues en los assets del motor
// (`Paths.getPath`), asi que aqui se prueba en ese mismo orden: sin eso, un
// personaje que reutiliza un atlas del juego base pareceria roto.
struct PsychAtlasResolution {
    bool found = false;
    std::filesystem::path image;   // el PNG
    std::filesystem::path atlas;   // el XML de Sparrow, si lo hay
    bool animateAtlas = false;     // hay Animation.json: es de Adobe Animate
    std::string problem;
};

// `modRoot` es la carpeta que contiene `characters/` e `images/`.
// `engineAssets` puede ir vacio; es el `assets/` del motor, donde Psych mira
// cuando el mod no lo tiene.
PsychAtlasResolution resolvePsychAtlas(const std::filesystem::path& modRoot,
                                       const std::filesystem::path& engineAssets,
                                       const std::string& image);

// Cuenta cuantos fotogramas encuentra cada animacion en el atlas y lo deja en
// `resolvedFrames`. Es lo que separa las animaciones que se pueden traer de las
// que no: un prefijo que el atlas no tiene produce una animacion que el motor
// registra igual y que no dibuja NADA, sin dar error en ninguna parte.
//
// `atlasXml` es el texto del Sparrow. Devuelve cuantas animaciones quedaron
// resueltas con al menos un fotograma.
int countPsychAnimationFrames(UniversalCharacter& character,
                              const std::string& atlasXml,
                              const std::string& atlasPath,
                              DiagnosticSink& sink);

// Emite el `<character>` de Codename equivalente.
//
// OJO al cruce, que es la trampa mas facil de este puente: en Psych `anim` es el
// nombre LOGICO y `name` el prefijo del atlas; en Codename es al reves -`name`
// es el logico y `anim` el prefijo-. Copiarlos con el mismo nombre produce un
// personaje que carga y no dibuja nada.
//
// `take` dice, por indice de animacion, cual viaja. Vacio = todas. Sirve para
// dejar fuera las que el atlas no resuelve, que en el motor se registran igual
// y salen sin fotogramas.
std::string emitCodenameCharacter(const UniversalCharacter& character,
                                  const std::vector<char>& take);

}  // namespace fml
