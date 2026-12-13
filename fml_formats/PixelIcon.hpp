// fml_formats — El icono pixelado de Freeplay que exige V-Slice.
//
// V-Slice NO lee un JSON que diga donde estan las animaciones del icono. Lo que
// hay es `funkin/ui/PixelatedIcon.hx`, y ahi el contrato son los NOMBRES DE LOS
// FRAMES dentro del atlas:
//
//   images/freeplay/icons/<personaje>pixel.png   (+ .xml opcional)
//
//   this.animation.addByPrefix('idle',         'idle0',         10, true);
//   this.animation.addByPrefix('confirm',      'confirm0',      10, false);
//   this.animation.addByPrefix('confirm-hold', 'confirm-hold0', 10, true);
//   onFinish: if (name == 'confirm') play('confirm-hold');
//
// De ahi salen tres cosas que no se pueden deducir mirando un icono:
//
//   1. Sin XML el icono NO se anima: `PixelatedIcon` hace `loadGraphic` y ya.
//      Un PNG suelto es legal, pero es un icono quieto.
//   2. Un atlas con los frames correctos y otros nombres carga y no ensena
//      nada. No da error: el prefijo simplemente no encuentra frames.
//   3. `confirm` encadena con `confirm-hold` al terminar. Sin `confirm-hold`,
//      la animacion de entrada se queda sin final. Por eso, cuando falta, se
//      sintetiza repitiendo el ultimo frame de `confirm`: es lo que el juego
//      espera y no inventa dibujo nuevo.
//
// Los 10 FPS los fija el juego, no el atlas: aqui no hay nada que escribir para
// eso, y por eso tampoco hay opcion de cambiarlo.
#pragma once

#include "../fml_core/Diagnostics.hpp"

#include <string>
#include <utility>
#include <vector>

namespace fml {

// Un fotograma ya decodificado. RGBA de arriba abajo, `width * height * 4`.
struct PixelIconFrame {
    std::vector<unsigned char> rgba;
    int width = 0;
    int height = 0;
};

// Lo que produce cualquiera de las fuentes de importacion. Los grupos son lo
// que separa una fuente que sabe lo que trae -Aseprite con sus tags, un Sparrow
// con sus prefijos- de una que solo trae imagenes sueltas y hay que ordenar a
// mano.
struct PixelIconImport {
    std::vector<PixelIconFrame> frames;
    std::vector<std::pair<std::string, std::vector<int>>> groups;
    std::vector<std::string> warnings;
};

// Como se coloca un fotograma dentro de la celda comun cuando los fotogramas no
// miden todos lo mismo. Abajo-centro es lo natural para un personaje: crecer
// hacia arriba deja los pies quietos.
enum class PixelIconAlign { Center, BottomCenter, TopLeft };

struct PixelIconSource {
    std::vector<PixelIconFrame> idle;
    std::vector<PixelIconFrame> confirm;
    // Vacio se sintetiza del ultimo `confirm`. Ver la cabecera.
    std::vector<PixelIconFrame> confirmHold;
    PixelIconAlign align = PixelIconAlign::BottomCenter;
    // Solo `idle`. Lo pide el sprite de dificultad del menu de historia, que
    // usa la MISMA forma de atlas -prefijo `idle0`- pero no tiene confirm ni
    // confirm-hold: `StoryMenuState.hx` solo declara esa animacion, a 24 FPS.
    // Sin esto, el constructor avisaria de que falta un `confirm` que ahi no
    // existe, y sintetizaria un `confirm-hold` que nadie va a pedir.
    bool idleOnly = false;
    // Nombre del PNG que se escribira en `imagePath` del XML.
    std::string imageName = "iconpixel.png";
};

struct PixelIconAtlas {
    std::vector<unsigned char> png;   // PNG ya codificado
    std::string xml;                  // el Sparrow que lo acompana
    int width = 0, height = 0;        // de la hoja
    int frameWidth = 0, frameHeight = 0;
    int idleFrames = 0, confirmFrames = 0, holdFrames = 0;
    bool synthesizedHold = false;
    std::vector<std::string> warnings;
};

// Arma la hoja y su XML. Todos los fotogramas se normalizan a una celda comun
// -la mayor de todas- porque V-Slice lee rectangulos explicitos y un atlas de
// celdas irregulares hace que el icono baile al cambiar de animacion.
Result<PixelIconAtlas> buildPixelIconAtlas(const PixelIconSource& source);

// --- fuentes -----------------------------------------------------------------
// Las cuatro producen lo mismo. Las dos ultimas traen ademas los grupos, que es
// justo el trabajo tedioso que se ahorra: no hay que elegir ni ordenar nada.

// Un PNG por fotograma, en el orden en que se pasan.
Result<PixelIconImport> importPixelIconImages(const std::vector<std::string>& paths);

// Una hoja partida en cuadricula regular. Es el formato de quien dibuja sin
// atlas: se dice cuantas columnas y filas y se recorta en orden de lectura.
Result<PixelIconImport> importPixelIconGrid(const std::string& sheetPath,
                                            int columns, int rows);

// Un atlas Sparrow ya montado. Los grupos salen de los prefijos del XML, con la
// misma semantica de `addByPrefix` que usa el juego.
Result<PixelIconImport> importPixelIconSparrow(const std::string& pngPath,
                                               const std::string& xmlPath,
                                               DiagnosticSink& sink);

// La hoja y el JSON que exporta Aseprite (`File > Export Sprite Sheet`, con
// `JSON Data`). `meta.frameTags` trae los nombres de las animaciones, que es lo
// que convierte «elige y ordena los fotogramas» en «ya esta».
//
// Se aceptan los dos formatos que exporta Aseprite: `json-hash`, donde `frames`
// es un objeto, y `json-array`, donde es una lista. El objeto se lee con orden
// de fichero -no alfabetico- porque los indices de `frameTags` se refieren a la
// posicion, y ordenar alfabeticamente pondria «10» antes que «2».
Result<PixelIconImport> importPixelIconAseprite(const std::string& pngPath,
                                                const std::string& jsonPath);

// Reparte los grupos importados entre los tres papeles que V-Slice conoce. El
// emparejamiento es por nombre y sin distinguir mayusculas, porque un tag de
// Aseprite lo escribe una persona: `Idle`, `idle`, `IDLE` son el mismo.
// Devuelve false si no se reconocio ninguno, que es cuando hay que elegir a
// mano.
bool assignPixelIconRoles(const PixelIconImport& import, PixelIconSource& out);

}  // namespace fml
