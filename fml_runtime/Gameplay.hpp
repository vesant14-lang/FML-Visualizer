// fml_runtime — La capa de gameplay: los receptores.
//
// REGLA DURA (DESIGN §3.2), la misma que Scene: este modulo NO enlaza OpenGL ni
// ImGui, y NO conoce los adaptadores. El noteskin llega ya resuelto en rutas
// virtuales; quien las resuelve es la app con el adaptador de su motor.
//
// Todo lo de aqui sale del fuente de Codename, citado con file:line, y esta
// recogido en DESIGN §24.1. Nada se calibra a ojo contra una captura: la captura
// sirve para COMPROBAR, no para deducir.
//
// La HUD es una camara aparte (camHUD). En el vocabulario de DrawCmd eso se dice
// con scroll = 0 (no la arrastra camFollow) y zoomFactor = 0 (no la escala el
// zoom del juego), que es exactamente lo que significa un FunkinSprite con
// zoomFactor 0. Con `Flags.DEFAULT_HUD_ZOOM = 1.0` (Flags.hx:157) eso reproduce
// camHUD en reposo; el bop de camHUD.zoom (PlayState.hx:1434) todavia no.
#pragma once

#include "../fml_core/Chart.hpp"
#include "../fml_formats/SparrowAtlas.hpp"
#include "../fml_formats/HealthIconFrames.hpp"
#include "Scene.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace fml {

class PreviewGameplayState;
class RuntimeObjectRegistry;

// Devuelve el nombre logico realmente declarado por el personaje para una
// animacion de fallo direccional. Tolera convenios de distintos motores sin
// aceptar coincidencias ambiguas por substring.
std::string resolveDirectionalMissAnimation(const UniversalCharacter& character,
                                            int direction,
                                            const std::string& preferred = {});

// Unidad de TODO el layout de una strumline (Note.hx:110): 160 * 0.7.
constexpr float kSwagWidth = 160.0f * 0.7f;
// Tamano con el que se dibuja un receptor (Flags.hx:139, StrumLine.hx:406).
constexpr float kDefaultNoteScale = 0.7f;
// Y por defecto de la strumline: `strumLine = new FlxObject(0, 50, ...)`
// (PlayState.hx:792). No es un numero del chart, es el del PlayState.
constexpr float kDefaultStrumY = 50.0f;

// Noteskin ya resuelto. Por defecto `game/notes/default`
// (StrumCreationEvent.sprite), que la VFS convierte en
// images/game/notes/default.png + .xml — y que un mod puede sustituir sin que
// aqui haya que saber nada de el.
struct NoteSkin {
    std::string image;   // ruta virtual del .png
    std::string atlas;   // ruta virtual del .xml/.txt
    // Nombres de frame, por direccion, cuando el mod NO usa los del motor.
    //
    // El motor los fija en el codigo: `purple0`/`blue0`/`green0`/`red0` para el
    // cuerpo, `<color> hold piece` y `<color> hold end` para el sostenido
    // (Note.hx:170-190), y `arrow<DIR>` para el receptor (StrumLine.hx:408).
    // Pero un script puede reescribirlos con `addByPrefix`, y hay mods enteros
    // montados asi: Voiid llama a sus frames `left`, `left hold`, `left static`
    // y se los mapea en `data/scripts/multikey.hx:226-228`. Sin esto, su atlas
    // se adopta y no se puede dibujar ni una nota.
    //
    // Vacio = el nombre del motor para esa direccion.
    std::string scrollPrefix[4];
    std::string holdPrefix[4];
    std::string holdEndPrefix[4];
    std::string staticPrefix[4];   // el del receptor
};

// Preferencias del JUGADOR, no del chart. `downscroll` vive en camHUD
// (PlayState.hx:150-153 sobre HudCamera.downscroll) y sale de Options.downscroll:
// ninguna strumline lo declara.
struct GameplayOptions {
    bool downscroll = false;
    // Prefiltro por tiempo antes de calcular nada. El recorte de verdad es el
    // de camHUD (1280x720); esto solo evita recorrer 2810 notas por frame.
    double noteWindowMs = 4000.0;
};

// Metricas que el layout necesita del noteskin. Se separan del AtlasStore para
// poder medir el layout sin cargar una sola textura, que es lo que hace
// verificable este hito.
struct NoteSkinMetrics {
    // Frame 0 del ATLAS, no del receptor. Flixel congela ahi `origin` y
    // `offset`: createStrum llama a setGraphicSize/updateHitbox ANTES de
    // playAnim('static') (StrumLine.hx:406-412 y :424), asi que la escala y la
    // caja salen del primer SubTexture del XML aunque luego se dibuje otro.
    float      anchorW = 0.0f, anchorH = 0.0f;
    // Un frame por direccion: strumAnimPrefix tiene exactamente 4 entradas
    // (StrumLine.hx:84) y el receptor i usa la i % 4.
    AtlasFrame arrow[4];
    bool       have[4] = {false, false, false, false};
    // El cuerpo de la nota es otro prefijo del mismo atlas: createStrum mapea
    // purple/blue/green/red a left/down/up/right (StrumLine.hx:400-403).
    AtlasFrame note[4];
    bool       haveNote[4] = {false, false, false, false};
    // El sostenido son DOS prefijos mas por color: `<color> hold piece` y
    // `<color> hold end`. El atlas por defecto ademas trae una errata que hay
    // que respetar: el final morado se llama `pruple end hold`.
    AtlasFrame hold[4], holdEnd[4];
    bool       haveHold[4] = {false, false, false, false};
    bool       haveHoldEnd[4] = {false, false, false, false};
    bool       ok = false;
};

// `purple`, `blue`, `green`, `red` para left, down, up, right.
const char* noteColorName(int index);

// Duracion minima para que `sLen` cuente como sostenido: el motor exige
// `sLen > Conductor.stepCrochet * 0.75` (StrumLine.hx:140 y :161). Uno mas
// corto que eso NO se dibuja como sostenido.
bool isSustain(double sustainMs, double stepMs);

// Un receptor ya colocado. El editor necesita la caja para medir y enseñar, no
// solo para dibujar.
struct StrumReceptor {
    int   strumLine = -1;   // indice en UniversalChart::strumLines
    int   index     = 0;    // i dentro de la linea
    int   direction = 0;    // i % 4 -> left, down, up, right
    float x = 0.0f, y = 0.0f;   // esquina sup-izq DIBUJADA, en espacio camHUD
    float w = 0.0f, h = 0.0f;   // tamano dibujado
    // Posicion del objeto FlxSprite antes del trim del atlas. Permite aplicar
    // una escritura runtime de x/y como delta sin perder el frameX/frameY.
    float objectX = 0.0f, objectY = 0.0f;
    float alpha = 1.0f;
    float angle = 0.0f;
    bool  visible = true;   // StrumLine.visible: oculta receptores, no personaje
    int   skin    = 0;      // indice en `skins`: el noteskin de SU linea
    std::string runtimeObjectId;
};

// `strumAnimPrefix` (StrumLine.hx:84) y el nombre de la animacion estatica,
// `arrow${animPrefix.toUpperCase()}` (StrumLine.hx:408).
const char* strumAnimPrefix(int index);
std::string strumStaticAnim(int index);

// X de la columna 0 (StrumLine.hx:449). `hudXRatio` es lo que pone al oponente
// a la izquierda y al jugador a la derecha.
float strumStartX(float hudXRatio, float scale, float spacing, int keyCount);

// Lo que el motor decide por defecto cuando la linea no lo dice
// (PlayState.hx:823-826).
float strumLinePosOf(const ChartStrumLine& line);
float strumScaleOf(const ChartStrumLine& line);
float strumSpacingOf(const ChartStrumLine& line);

// Escala real del receptor: Std.int() truncando, como Haxe
// (StrumLine.hx:406). No es 0.7: es Std.int(anchorW * 0.7 * strumScale)/anchorW.
float strumDrawScale(float anchorW, float strumScale);

// Lee del atlas las metricas del noteskin. Sin atlas devuelve ok = false.
NoteSkinMetrics noteSkinMetricsOf(AtlasStore& atlases, const NoteSkin& skin);

// Coloca los receptores de todas las strumlines del chart. Es una funcion pura:
// mismo chart y mismas metricas, mismas cajas. Sin metricas (`ok == false`)
// coloca igual y deja w/h a 0 — la POSICION no depende del noteskin.
// `skins` va por strumline. Un script puede cambiar el noteskin en
// `onStrumCreation` (StrumLine.hx:392-408) y no tiene por que ser el mismo en
// las dos lineas, asi que uno global mentiria. Si faltan entradas, se usa la
// ultima; si esta vacio, no hay noteskin.
void layoutStrumLines(const UniversalChart&       chart,
                      const std::vector<NoteSkinMetrics>& skins,
                      const GameplayOptions&      opts,
                      std::vector<StrumReceptor>& out);

// Una nota colocada. `distance` es lo que el motor guarda en `Note.y`: NO es
// una coordenada, es la distancia al receptor a lo largo del angulo de la nota
// (Strum.hx:205). Por eso un modchart que gira el receptor tuerce la lluvia
// entera sin tocar ninguna nota.
struct PlacedNote {
    int   strumLine = -1;
    int   index     = 0;      // indice en UniversalChart::notes
    int   lane      = 0;      // columna fisica; NO es la direccion de animacion
    int   direction = 0;
    float distance  = 0.0f;   // (strumTime - songPosition) * 0.45 * scrollSpeed
    float x = 0.0f, y = 0.0f; // esquina sup-izq dibujada, en espacio camHUD
    float w = 0.0f, h = 0.0f;
    bool  sustain   = false;
    bool  sustainEnd = false;  // el ultimo trozo usa `hold end`
    // Un trozo de sostenido se dibuja a 0.6 (Note.hx:200) y, en downscroll, del
    // reves: `flipY = isSustainNote && flipSustain && downscrollCam`
    // (Note.hx:292). La cabeza no se voltea nunca.
    float alpha     = 1.0f;
    float angle     = 0.0f;
    bool  flipY     = false;
    // Fraccion vertical consumida por clipRect cuando una sustain ya esta
    // agarrada. Recorta el atlas en vez de aplastar el frame restante.
    float sourceClipStart = 0.0f;
    // Duracion de ESTE trozo, no del sostenido entero: el motor lo trocea en
    // uno por `stepCrochet` (StrumLine.hx:161-168).
    float sustainMs = 0.0f;
    int   skin      = 0;      // el noteskin con el que se dibuja
    // -1 para la cabeza; 0..N para las Note sustain que genera Codename. Es
    // tambien el sufijo de `note:<index>:sustain:<piece>` en el runtime.
    int   sustainPiece = -1;
};

// Velocidad de scroll efectiva (Strum.hx:123-127): la de la nota, si no la de
// la strumline, si no la del chart.
float scrollSpeedOf(const UniversalChart& chart, const ChartStrumLine& line);

// Coloca las notas visibles en `windowMs` alrededor de `songPositionMs`. El
// motor no recorta por tiempo —crea todas las notas al generar— pero dibujar
// 2810 notas de las que se ven ocho es tirar el frame.
//
// Emite tambien los trozos de sostenido. El paso es el `Conductor.stepCrochet`
// del ARRANQUE, no el del momento: `generate()` corre una sola vez en
// `PlayState.create` (StrumLine.hx:130), con el BPM inicial de la cancion, y
// los trozos ya no se recalculan aunque despues haya cambios de BPM.
//
// `skinByNote` va por indice de nota y es OPCIONAL. El motor resuelve el skin de
// una nota por su TIPO —`game/notes/<noteType>` si existe, si no el de por
// defecto (Note.hx:154-158)—, y despues `onNoteCreation` puede cambiarlo. Eso es
// independiente del skin del RECEPTOR, que sale de `onStrumCreation`: FIND US
// cambia los dos por separado en `songs/NoteLib.hx`. Sin la tabla, una nota usa
// el skin de su linea, que es lo que habia.
void layoutNotes(const UniversalChart&    chart,
                 const std::vector<NoteSkinMetrics>& skins,
                 const GameplayOptions&   opts,
                 double                   songPositionMs,
                 const std::vector<StrumReceptor>& receptors,
                 std::vector<PlacedNote>& out,
                 const std::vector<int>*  skinByNote = nullptr,
                 const PreviewGameplayState* gameplay = nullptr);

// AÑADE a `out` los comandos de los receptores. No limpia la lista: el stage ya
// esta dentro y la HUD va encima. Si `receptors` no es nulo, devuelve ademas las
// cajas colocadas (incluidas las de las lineas invisibles).
void appendReceptorRenderList(const UniversalChart&       chart,
                              const std::vector<NoteSkin>& skins,
                              AtlasStore&                 atlases,
                              const GameplayOptions&      opts,
                              RenderList&                 out,
                              std::vector<StrumReceptor>* receptors = nullptr,
                              const RuntimeObjectRegistry* runtimeObjects = nullptr);

// AÑADE las notas visibles. Va DESPUES de los receptores: en el motor las
// notas se dibujan encima (se ve en cualquier captura con una nota encima de su
// receptor). `receptors` es la salida de appendReceptorRenderList: una nota se
// coloca respecto a SU receptor, no respecto a la pantalla.
void appendNoteRenderList(const UniversalChart&    chart,
                          const std::vector<NoteSkin>& skins,
                          AtlasStore&              atlases,
                          const GameplayOptions&   opts,
                          double                   songPositionMs,
                          const std::vector<StrumReceptor>& receptors,
                          RenderList&              out,
                          std::vector<PlacedNote>* notes = nullptr,
                          const std::vector<int>*  skinByNote = nullptr,
                          const PreviewGameplayState* gameplay = nullptr,
                          const RuntimeObjectRegistry* runtimeObjects = nullptr);

// -----------------------------------------------------------------------------
// La HUD de vida.
//
// Todo sale de `PlayState.hx:882-903` (construccion) y de `updateIconPositions`
// (`PlayState.hx:1369-1380`). Aqui llega ya resuelto lo que depende del disco
// —rutas y tamanos en pixeles—, porque este modulo no conoce ni la VFS ni el
// adaptador; lo demas es geometria y se puede comprobar sin abrir un PNG.
struct HealthHud {
    HealthIconFrames playerFrames, opponentFrames;
    double animationTimeSeconds = 0;
    // `game/healthBar`, ya resuelto a ruta virtual, con su tamano real.
    std::string image;
    float       imageW = 0.0f, imageH = 0.0f;
    // Los dos iconos. Una hoja de iconos lleva 1, 2 o 3 sub-iconos en fila:
    // `iconAmt = round(ancho / alto)` (HealthIcon.hx:171).
    std::string playerIcon,   opponentIcon;
    float       playerIconW = 0.0f,   playerIconH = 0.0f;
    float       opponentIconW = 0.0f, opponentIconH = 0.0f;
    // Cada pieza base puede ser retirada por HScript de forma independiente.
    // Los reemplazos custom se dibujan desde el registro de runtime; estas
    // banderas evitan conservar debajo una copia sintetica del HUD original.
    bool frameVisible = true;
    bool fillVisible = true;
    bool playerIconVisible = true;
    bool opponentIconVisible = true;
    bool scoreVisible = true;
    bool missesVisible = true;
    bool accuracyVisible = true;
    // Stable runtime identities selected by semantic HUD discovery. They let
    // the same render commands receive visibility, camera and shader changes
    // without knowing a mod, song or asset name.
    std::string frameRuntimeId = "ui:health-bar-bg";
    std::string fillRuntimeId = "ui:health-bar";
    std::string playerIconRuntimeId = "ui:icon-p1";
    std::string opponentIconRuntimeId = "ui:icon-p2";
    std::string scoreRuntimeId = "ui:score";
    std::string missesRuntimeId = "ui:misses";
    std::string accuracyRuntimeId = "ui:accuracy";
    // Salud del JUGADOR, de 0 a 1. El motor arranca a la mitad
    // (`health = maxHealth / 2`, PlayState.hx:895-896).
    float       health = 0.5f;
    // `Options.colorHealthBar` decide si mandan los colores del icono; sin eso
    // son los de siempre (PlayState.hx:890-891).
    std::uint32_t playerColor   = 0xFF66FF33;
    std::uint32_t opponentColor = 0xFFFF0000;

    // La preview mueve el bloque completo arriba con downscroll para que los
    // receptores/notas inferiores no atraviesen la barra ni los iconos. Es una
    // preferencia general de visualizacion, no un dato del chart o del mod.
    bool downscroll = false;

    // Geometria que los scripts pueden cambiar al reemplazar healthBarBG. Los
    // valores por defecto son los de PlayState.
    float frameOffsetY = 0.0f;
    float fillInsetLeft = 4.0f;
    float fillInsetRight = 4.0f;
    float fillOffsetY = 4.0f;
    float fillHeight = 0.0f;       // <= 0: imageH - 8
    float iconAnchorOffsetY = 4.0f;

    // Si el HScript activo reconstruyo healthBar/healthBarBG, el registro del
    // runtime contiene las cajas finales. Se usan directamente: no hay perfiles
    // por nombre de mod, prefijo de asset ni evento custom.
    bool  explicitGeometry = false;
    float frameX = 0.0f, frameY = 0.0f, frameW = 0.0f, frameH = 0.0f;
    float explicitFillX = 0.0f, explicitFillY = 0.0f;
    float explicitFillW = 0.0f, explicitFillH = 0.0f;
    float explicitIconAnchorY = 0.0f;
};

// Cajas de la HUD, en espacio camHUD. Se devuelven aparte del dibujo para poder
// comprobarlas sin texturas, igual que con los receptores.
struct HealthHudLayout {
    float logicalBarX = 0.0f, logicalBarY = 0.0f;
    float barX = 0.0f, barY = 0.0f, barW = 0.0f, barH = 0.0f;      // el fondo
    float fillX = 0.0f, fillY = 0.0f, fillW = 0.0f, fillH = 0.0f;  // la barra
    float splitX = 0.0f;               // donde se cortan los dos colores
    float playerIconX = 0.0f,   playerIconY = 0.0f;
    float opponentIconX = 0.0f, opponentIconY = 0.0f;
    float iconW = 0.0f, iconH = 0.0f;  // tamano de UN sub-icono
    int   playerIconFrame = 0, opponentIconFrame = 0;
};

// Cuantos sub-iconos trae una hoja: `Math.round(assetW / assetH)`
// (HealthIcon.hx:171). Uno solo significa que no hay ni losing ni winning.
int healthIconCount(float sheetW, float sheetH);

// Frame que toca para esa salud. `healthSteps` por defecto (HealthIcon.hx:286-303):
// 0 -> losing (1) si hay dos o mas, 20 -> neutral (0), 80 -> winning (2) si hay
// tres. Se elige el ultimo escalon cuya clave sea <= health * 100.
int healthIconFrame(float health01, int iconCount);

// Geometria pura de la HUD. Sin imagen no hay HUD: el motor tampoco la dibuja.
HealthHudLayout layoutHealthHud(const HealthHud& hud);

// ANADE la HUD de vida. Va en camHUD como los receptores, y no es pickable.
void appendHealthHudRenderList(const HealthHud& hud, RenderList& out,
                               HealthHudLayout* layout = nullptr,
                               const RuntimeObjectRegistry* runtimeObjects = nullptr);

// Assets ya resueltos para el popup de judgement. La VFS y los eventos custom
// viven en la app; este modulo solo reproduce la geometria de PlayState.
struct HudImage {
    std::string image;
    float width = 0.0f, height = 0.0f;
};

struct RatingPopupHud {
    std::uint64_t eventId = 0;
    double shownAtMs = 0.0;
    double beatMs = 600.0;
    HudImage rating;
    HudImage combo;
    std::array<HudImage, 10> digits;
    std::string ratingName;
    int comboValue = 0;
    bool showRating = true;
    bool showCombo = false;
    bool showNumbers = false;
    // Mientras el HScript decide ratingPrefix/displayRating no se dibuja el
    // fallback. Asi el primer frame visible ya usa el recurso final del mod.
    bool stylePending = false;
    float ratingScale=1.0f,comboScale=1.0f;
};

// El popup usa el reloj de la cancion, no SDL_GetTicks: pausar congela el
// sprite y volver al mismo instante produce el mismo cuadro.
bool ratingPopupVisible(const RatingPopupHud& hud, double songPositionMs);
void appendRatingPopupRenderList(const RatingPopupHud& hud,
                                 double songPositionMs, RenderList& out);

}  // namespace fml
