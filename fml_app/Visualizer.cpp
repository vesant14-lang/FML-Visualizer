#include "Visualizer.hpp"
#include "../fml_core/TextEncoding.hpp"
#include "../fml_core/VisualContentTimingJson.hpp"
#include "VisualizerExportAudioJob.hpp"
#include "../fml_core/VisualMaskIO.hpp"
#include "../fml_core/VisualMaskProperties.hpp"
#include "../fml_core/VisualClipMotionIO.hpp"
#include "../fml_core/VisualControlIO.hpp"
#include "VisualizerVideoRuntime.hpp"
#include "../fml_core/VisualSceneGraph.hpp"
#include "../fml_core/VisualSpectrumResponse.hpp"
#include "../fml_core/VisualCharacterTiming.hpp"
#include "../fml_core/VisualClassicFx.hpp"
#include "../fml_core/VisualTextShape.hpp"

#include "UiText.hpp"
#include "VisualizerWidgets.hpp"
#include "UiPopup.hpp"
#include "FileDialog.hpp"
#include "LooseSheet.hpp"
#include "../fml_core/Diagnostics.hpp"
#include "../fml_render/GlRenderer.hpp"
#include "../fml_render/ImGuiStagedTextures.hpp"
#include "../fml_render/TextRaster.hpp"
#include "../fml_render/VlcVideo.hpp"
#include "../fml_render/TimelineVideo.hpp"
#include "../fml_formats/VisualPatternsJson.hpp"
#include "../fml_formats/VisualParticleJson.hpp"
#include "../fml_core/VisualPlacement.hpp"
#include "../fml_core/VisualSoftFilters.hpp"
#include "../fml_core/VisualEditorOperations.hpp"
#include "../fml_core/VisualImpulse.hpp"
#include "../fml_core/Pcm16WaveStream.hpp"

#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_impl_opengl3.h"
// La implementacion de stb_image_write vive en GlRenderer.cpp; aqui solo hacen
// falta las declaraciones.
#include "../../third_party/stb_image_write.h"
#include "../../third_party/json.hpp"

// `GL/gl.h` de Windows no se sostiene solo: usa WINGDIAPI y APIENTRY, que
// vienen de windows.h. GlRenderer.cpp lo arrastraba via SDL sin darse
// cuenta; aqui hay que pedirlo a proposito.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
#include <GL/gl.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <cstring>
#include <cwctype>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <limits>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace fml {
namespace {

// Identificador del arrastre. Un solo tipo para todos los activos de la
// biblioteca: lo que cambia es donde lo sueltas, no que arrastras.
constexpr const char* kAssetPayload = "FML_VIS_ASSET";
constexpr const char* kEffectPayload = "FML_VIS_EFFECT";

constexpr float kCanvasWidth = 1280.0f;
constexpr float kCanvasHeight = 720.0f;
// Lo que dura un efecto recien puesto. Diez segundos es bastante para verlo y
// poco para que estorbe: alargarlo es un arrastre, y recortar uno que ocupaba
// toda la cancion eran dos.
constexpr float kDefaultEffectMs = 10000.0f;
constexpr float kMinimumClipMs = 1.0f;

float clamp01(float value) {
    return std::clamp(value, 0.0f, 1.0f);
}

// Curvas de interpolacion. Las cuatro primeras estaban; las demas son las que
// se echan en falta al animar de verdad: un remate elastico, un rebote y el
// escalon para cuando NO quieres interpolar nada.
//   0 lineal · 1 suave · 2 entrada · 3 salida · 4 entrada/salida
//   5 elastica · 6 rebote · 7 escalon · 8 Bezier personalizado
float eased(float value, int easing) {
    value = clamp01(value);
    switch (easing) {
        case 1: return value * value * (3.0f - 2.0f * value);
        case 2: return value * value;
        case 3: {
            const float inverse = 1.0f - value;
            return 1.0f - inverse * inverse;
        }
        case 4:
            return value < 0.5f
                ? 2.0f * value * value
                : 1.0f - 2.0f * (1.0f - value) * (1.0f - value);
        case 5: {
            // Se pasa de largo y vuelve. El 1.70158 es la constante clasica de
            // `back`: da el rebasamiento justo para que se note sin marearse.
            const float c = 1.70158f;
            const float p = value - 1.0f;
            return p * p * ((c + 1.0f) * p + c) + 1.0f;
        }
        case 6: {
            // Rebote de tres tiempos, de mas alto a mas bajo.
            float v = value;
            const float n = 7.5625f;
            const float d = 2.75f;
            if (v < 1.0f / d) return n * v * v;
            if (v < 2.0f / d) { v -= 1.5f / d; return n * v * v + 0.75f; }
            if (v < 2.5f / d) { v -= 2.25f / d; return n * v * v + 0.9375f; }
            v -= 2.625f / d;
            return n * v * v + 0.984375f;
        }
        // Sin interpolar: el valor salta al llegar a la clave siguiente. Es lo
        // que hace falta para cortes secos y para encender o apagar algo.
        case 7: return value >= 1.0f ? 1.0f : 0.0f;
        default: return value;
    }
}

float cubicCoordinate(float t, float a, float b) {
    const float inverse = 1.0f - t;
    return 3.0f * inverse * inverse * t * a +
           3.0f * inverse * t * t * b + t * t * t;
}

float easedWithCurve(float value, int easing,
                     const std::array<float, 4>& curve) {
    if (easing != 8) return eased(value, easing);
    value = clamp01(value);
    // La entrada es X, no el parametro de la Bezier. Se invierte la coordenada
    // con biseccion: monotona mientras ambos tiradores X vivan en 0..1.
    float low = 0.0f, high = 1.0f;
    for (int iteration = 0; iteration < 14; ++iteration) {
        const float middle = (low + high) * 0.5f;
        if (cubicCoordinate(middle, curve[0], curve[2]) < value) low = middle;
        else high = middle;
    }
    return cubicCoordinate((low + high) * 0.5f, curve[1], curve[3]);
}

const char* easingName(int easing) {
    switch (easing) {
        case 1:  return uiText("Smooth");
        case 2:  return uiText("Ease in");
        case 3:  return uiText("Ease out");
        case 4:  return uiText("Ease in-out");
        case 5:  return uiText("Elastic");
        case 6:  return uiText("Bounce");
        case 7:  return uiText("Hold");
        case 8:  return uiText("Custom curve");
        default: return uiText("Linear");
    }
}
constexpr int kEasingCount = 9;

float mixFloat(float a, float b, float amount) {
    return a + (b - a) * amount;
}

// ImGui dibuja todo con la misma mezcla. Cambiarla para UNA capa se hace con
// un callback de la lista de dibujo, que es el mecanismo que ImGui ofrece
// justo para esto: no se toca el backend ni se dibuja fuera de su orden. El
// estado se devuelve con `ImDrawCallback_ResetRenderState`, que es la manera
// documentada de que el backend recupere lo suyo.
void blendAdd(const ImDrawList*, const ImDrawCmd*) {
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
}
void blendScreen(const ImDrawList*, const ImDrawCmd*) {
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_COLOR);
}
void blendMultiply(const ImDrawList*, const ImDrawCmd*) {
    glBlendFunc(GL_DST_COLOR, GL_ONE_MINUS_SRC_ALPHA);
}

ImDrawCallback blendCallbackFor(int mode) {
    switch (mode) {
        case 1:  return blendAdd;
        case 2:  return blendScreen;
        case 3:  return blendMultiply;
        default: return nullptr;
    }
}

const char* blendModeName(int mode) {
    switch (mode) {
        case 1:  return uiText("Add");
        case 2:  return uiText("Screen");
        case 3:  return uiText("Multiply");
        default: return uiText("Normal");
    }
}

// --- piel del visualizador -------------------------------------------------
//
// El visualizador es un plugin y se pinta con SU estilo, que empuja al entrar y
// devuelve al salir: no le impone su paleta al resto de FML. El tema por
// defecto de ImGui es correcto y anonimo, y una herramienta de video se
// reconoce por como se ve tanto como por lo que hace.
//
// El acento es el mismo ambar que ya marca la seleccion en el lienzo y las
// claves en el timeline (255,196,74). Reutilizarlo en vez de anadir un color de
// interfaz distinto hace que «lo seleccionado» y «lo activo» sean el mismo
// idioma en las dos mitades del programa.
struct Skin {
    int colors = 0;
    int vars = 0;
};

constexpr ImVec4 kInk{0.059f, 0.066f, 0.086f, 1.00f};   // fondo de ventana
constexpr ImVec4 kPanel{0.090f, 0.101f, 0.129f, 1.00f}; // paneles
constexpr ImVec4 kRaised{0.129f, 0.145f, 0.180f, 1.00f};
constexpr ImVec4 kRaisedHi{0.180f, 0.200f, 0.243f, 1.00f};
constexpr ImVec4 kLine{0.192f, 0.212f, 0.259f, 1.00f};
constexpr ImVec4 kInkText{0.867f, 0.886f, 0.925f, 1.00f};
constexpr ImVec4 kDimText{0.514f, 0.545f, 0.612f, 1.00f};
constexpr ImVec4 kAccent{1.000f, 0.769f, 0.290f, 1.00f};
constexpr ImVec4 kAccentSoft{1.000f, 0.769f, 0.290f, 0.22f};
constexpr ImVec4 kAccentMid{1.000f, 0.769f, 0.290f, 0.40f};
constexpr ImVec4 kOnAccent{0.078f, 0.086f, 0.110f, 1.00f};

Skin pushSkin() {
    Skin skin;
    const auto color = [&](ImGuiCol which, const ImVec4& value) {
        ImGui::PushStyleColor(which, value);
        ++skin.colors;
    };
    const auto scalar = [&](ImGuiStyleVar which, float value) {
        ImGui::PushStyleVar(which, value);
        ++skin.vars;
    };
    const auto pair = [&](ImGuiStyleVar which, const ImVec2& value) {
        ImGui::PushStyleVar(which, value);
        ++skin.vars;
    };

    color(ImGuiCol_Text, kInkText);
    color(ImGuiCol_TextDisabled, kDimText);
    color(ImGuiCol_WindowBg, kInk);
    color(ImGuiCol_ChildBg, kPanel);
    color(ImGuiCol_PopupBg, ImVec4(0.075f, 0.086f, 0.110f, 0.99f));
    color(ImGuiCol_Border, kLine);
    color(ImGuiCol_FrameBg, kRaised);
    color(ImGuiCol_FrameBgHovered, kRaisedHi);
    color(ImGuiCol_FrameBgActive, kRaisedHi);
    color(ImGuiCol_TitleBg, kPanel);
    color(ImGuiCol_TitleBgActive, kPanel);
    color(ImGuiCol_TitleBgCollapsed, kInk);
    color(ImGuiCol_MenuBarBg, kPanel);
    color(ImGuiCol_ScrollbarBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    color(ImGuiCol_ScrollbarGrab, kRaisedHi);
    color(ImGuiCol_ScrollbarGrabHovered, kLine);
    color(ImGuiCol_ScrollbarGrabActive, kAccentMid);
    color(ImGuiCol_CheckMark, kAccent);
    color(ImGuiCol_SliderGrab, kAccentMid);
    color(ImGuiCol_SliderGrabActive, kAccent);
    color(ImGuiCol_Button, kRaised);
    color(ImGuiCol_ButtonHovered, kRaisedHi);
    color(ImGuiCol_ButtonActive, kAccentMid);
    color(ImGuiCol_Header, kAccentSoft);
    color(ImGuiCol_HeaderHovered, kAccentMid);
    color(ImGuiCol_HeaderActive, kAccentMid);
    color(ImGuiCol_Separator, kLine);
    color(ImGuiCol_SeparatorHovered, kAccentMid);
    color(ImGuiCol_SeparatorActive, kAccent);
    color(ImGuiCol_ResizeGrip, kRaisedHi);
    color(ImGuiCol_ResizeGripHovered, kAccentMid);
    color(ImGuiCol_ResizeGripActive, kAccent);
    color(ImGuiCol_Tab, kPanel);
    color(ImGuiCol_TabHovered, kAccentMid);
    color(ImGuiCol_TabSelected, kRaised);
    color(ImGuiCol_TabSelectedOverline, kAccent);
    color(ImGuiCol_TextSelectedBg, kAccentMid);
    color(ImGuiCol_DragDropTarget, kAccent);
    color(ImGuiCol_TableHeaderBg, kRaised);
    color(ImGuiCol_TableBorderStrong, kLine);
    color(ImGuiCol_TableBorderLight, ImVec4(0.145f, 0.161f, 0.196f, 1.0f));
    color(ImGuiCol_NavCursor, kAccentMid);

    // Esquinas suaves y aire. El estilo de fabrica aprieta los controles unos
    // contra otros, y en una barra con doce cosas eso es lo que la vuelve un
    // muro en vez de una barra.
    scalar(ImGuiStyleVar_WindowRounding, 7.0f);
    scalar(ImGuiStyleVar_ChildRounding, 6.0f);
    scalar(ImGuiStyleVar_FrameRounding, 5.0f);
    scalar(ImGuiStyleVar_PopupRounding, 6.0f);
    scalar(ImGuiStyleVar_ScrollbarRounding, 7.0f);
    scalar(ImGuiStyleVar_GrabRounding, 5.0f);
    scalar(ImGuiStyleVar_TabRounding, 5.0f);
    scalar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    scalar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    scalar(ImGuiStyleVar_PopupBorderSize, 1.0f);
    scalar(ImGuiStyleVar_ScrollbarSize, 12.0f);
    scalar(ImGuiStyleVar_GrabMinSize, 11.0f);
    pair(ImGuiStyleVar_WindowPadding, ImVec2(11.0f, 9.0f));
    pair(ImGuiStyleVar_FramePadding, ImVec2(9.0f, 5.0f));
    pair(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f, 7.0f));
    pair(ImGuiStyleVar_ItemInnerSpacing, ImVec2(7.0f, 5.0f));
    return skin;
}

void popSkin(const Skin& skin) {
    ImGui::PopStyleVar(skin.vars);
    ImGui::PopStyleColor(skin.colors);
}

// Un boton que se queda hundido cuando su herramienta esta activa. Sin esto,
// saber que modo tienes puesto obliga a probarlo sobre un clip.
bool toolButton(const char* label, bool active, const char* hint) {
    return vizui::toolButton(label,active,hint);
}

const char* layerTypeName(int type) {
    switch (type) {
        case 0: return uiText("Image");
        case 1: return uiText("Video");
        case 2: return uiText("Text");
        case 3: return uiText("Gameplay");
        case 4: return uiText("Audio Spectrum");
        case 5: return uiText("Character Clip");
        case 6: return uiText("Note Field");
        case 7: return uiText("Live Stage Scene");
        case 8: return uiText("Audio Track");
        case 9: return uiText("CRT Oscilloscope");
        case 10: return uiText("Gradient background");
        case 11: return uiText("Group");
        default: return "?";
    }
}

const char* assetKindName(VisualizerAssetKind kind) {
    switch (kind) {
        case VisualizerAssetKind::Stage:     return uiText("Stages");
        case VisualizerAssetKind::Character: return uiText("Characters");
        case VisualizerAssetKind::Image:     return uiText("Images");
        case VisualizerAssetKind::Font:      return uiText("Fonts");
        case VisualizerAssetKind::Effect:    return uiText("Effects");
    }
    return "?";
}



// Mover sin poder pisar nada. `std::filesystem::rename` se comporta como el
// rename de POSIX: REEMPLAZA el destino si existe -en Windows es un MoveFileEx
// con MOVEFILE_REPLACE_EXISTING-. Comprobar antes que el nombre esta libre no
// basta, porque entre la comprobacion y el movimiento cabe que aparezca algo
// ahi, y entonces se perderia. `MoveFileExW` sin esa bandera falla si el
// destino existe, que es exactamente la garantia que hace falta: la decision
// de no sobrescribir la toma el sistema de ficheros, no una comprobacion
// previa que puede quedarse vieja.
bool moveWithoutReplacing(const std::filesystem::path& from,
                          const std::filesystem::path& to) {
    return MoveFileExW(from.wstring().c_str(), to.wstring().c_str(),
                       MOVEFILE_COPY_ALLOWED) != 0;
}

std::string safeStem(std::string value) {
    if (value.empty()) value = "visualizer";
    for (char& c : value) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (!(std::isalnum(u) || c == '-' || c == '_')) c = '-';
    }
    while (value.find("--") != std::string::npos)
        value.erase(value.find("--"), 1);
    if (value.size() > 72) value.resize(72);
    return value;
}

std::string lowerAscii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

const char* noteDirectionToken(int direction) {
    switch (direction) {
        case 0: return "left";
        case 1: return "down";
        case 2: return "up";
        case 3: return "right";
        default: return "";
    }
}

std::string strumLineLabel(const VisualizerStrumLine& line) {
    std::ostringstream label;
    label << uiText("Strumline") << ' ' << (line.index + 1);
    if (!line.position.empty()) label << " · " << line.position;
    label << " · " << line.keyCount << ' ' << uiText("keys");
    return label.str();
}

std::uint64_t fnv1a(const std::string& value) {
    std::uint64_t hash = 1469598103934665603ull;
    for (unsigned char byte : value) {
        hash ^= byte;
        hash *= 1099511628211ull;
    }
    return hash;
}

std::string inputBuffer(const std::string& value, std::size_t capacity = 1024) {
    std::string out = value;
    out.resize(std::max(capacity, value.size() + 1), '\0');
    return out;
}

ImU32 colorU32(const std::array<float, 4>& color, float alphaMultiplier = 1.0f) {
    return ImGui::ColorConvertFloat4ToU32(ImVec4(
        clamp01(color[0]), clamp01(color[1]), clamp01(color[2]),
        clamp01(color[3] * alphaMultiplier)));
}

std::array<float, 4> jsonColor(const nlohmann::json& value,
                               std::array<float, 4> fallback) {
    if (!value.is_array() || value.size() < 4) return fallback;
    for (std::size_t index = 0; index < 4; ++index)
        if (value[index].is_number()) fallback[index] = value[index].get<float>();
    return fallback;
}

unsigned int argbFromColor(const std::array<float, 4>& value) {
    const auto part = [](float channel) {
        return static_cast<unsigned int>(
            std::lround(std::clamp(channel, 0.0f, 1.0f) * 255.0f));
    };
    return (part(value[3]) << 24) | (part(value[0]) << 16) |
           (part(value[1]) << 8) | part(value[2]);
}

nlohmann::json colorJson(const std::array<float, 4>& value) {
    return nlohmann::json::array({value[0], value[1], value[2], value[3]});
}

std::string formatTime(double milliseconds) {
    milliseconds = std::max(0.0, milliseconds);
    const int total = static_cast<int>(milliseconds);
    const int minutes = total / 60000;
    const int seconds = (total / 1000) % 60;
    const int millis = total % 1000;
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "%02d:%02d.%03d", minutes, seconds, millis);
    return buffer;
}

void drawDiamond(ImDrawList* draw, const ImVec2& center, float radius, ImU32 color) {
    const ImVec2 points[4] = {
        {center.x, center.y - radius}, {center.x + radius, center.y},
        {center.x, center.y + radius}, {center.x - radius, center.y},
    };
    draw->AddConvexPolyFilled(points, 4, color);
}

}  // namespace

VisualizerEditor::VisualizerEditor() : m_video(std::make_unique<VideoRuntime>()) {}

VisualizerEditor::~VisualizerEditor() = default;

VisualizerEditor::Keyframe VisualizerEditor::evaluateLayer(
        const Layer& layer, float atMs) const {
    // Cada propiedad se resuelve por separado: la que tiene claves se
    // interpola, la que no devuelve su valor del clip. Antes se interpolaba
    // todo o nada, que es lo que ataba unas propiedades a otras.
    Keyframe result;
    result.atMs = atMs;
    // Los vinculos a patterns suman encima de las claves. Solo aqui, en lo
    // que se dibuja: el inspector sigue leyendo `sampleProperty`, sin golpe.
    const auto value = [&](LayerProperty property) {
        const float base = sampleProperty(layer, property, atMs);
        const float value=base+(layer.patternLinks.empty()?0:patternModulation(layer.patternLinks,static_cast<int>(property),atMs));
        return modulateParameter(layer.parameterAudio,static_cast<int>(property),value,atMs);
    };
    result.x        = value(LayerProperty::X);
    result.y        = value(LayerProperty::Y);
    result.scaleX   = value(LayerProperty::ScaleX);
    result.scaleY   = value(LayerProperty::ScaleY);
    result.rotation = value(LayerProperty::Rotation);
    // La transicion MULTIPLICA a la opacidad animada. Sustituirla haria que
    // poner una entrada borrase la animacion de opacidad que ya tuvieras.
    result.opacity  = std::clamp(value(LayerProperty::Opacity), 0.0f, 1.0f) *
                      clipFade(layer, atMs);
    result.fontSize = std::max(1.0f, value(LayerProperty::FontSize));
    result.color[0] = std::clamp(value(LayerProperty::ColorR), 0.0f, 1.0f);
    result.color[1] = std::clamp(value(LayerProperty::ColorG), 0.0f, 1.0f);
    result.color[2] = std::clamp(value(LayerProperty::ColorB), 0.0f, 1.0f);
    result.color[3] = std::clamp(value(LayerProperty::ColorA), 0.0f, 1.0f);
    result.tiltX    = std::clamp(value(LayerProperty::TiltX), -89.0f, 89.0f);
    result.tiltY    = std::clamp(value(LayerProperty::TiltY), -89.0f, 89.0f);
    result.depth    = value(LayerProperty::Depth);
    return result;
}

VisualizerEditor::Keyframe VisualizerEditor::evaluateCanvasLayer(const Layer& layer, float atMs) const {
    Keyframe state = evaluateLayer(layer, atMs);
    const auto offset = viz::canvasAnchorOffset(layer.canvasAnchor,
        static_cast<float>(m_canvasWidth), static_cast<float>(m_canvasHeight));
    state.x += offset[0];
    state.y += offset[1];
    return state;
}

float VisualizerEditor::clipFade(const Layer& layer, float atMs) {
    const float begin=layer.videoFadeClock.fixed?layer.videoFadeClock.start:layer.compoundFixedEnvelope ? layer.compoundEnvelopeStartMs : layer.startMs;
    const float end=layer.videoFadeClock.fixed?layer.videoFadeClock.end:layer.compoundFixedEnvelope ? layer.compoundEnvelopeEndMs : layer.endMs;
    const float span = std::max(0.001f, end - begin);
    // Se sujetan al ancho del clip: una entrada mas larga que el propio clip
    // no es una entrada, es un clip que no llega a verse nunca.
    const float in = std::clamp(layer.fadeInMs, 0.0f, span);
    const float out = std::clamp(layer.fadeOutMs, 0.0f, span);
    float fade = 1.0f;
    if (in > 0.0f && atMs < begin + in)
        fade = std::min(fade, viz::editorFadeCurve((atMs - begin) / in,layer.fadeInCurve));
    if (out > 0.0f && atMs > end - out)
        fade = std::min(fade, viz::editorFadeCurve((end - atMs) / out,layer.fadeOutCurve));
    // Si entrada y salida se solapan manda la mas cerrada de las dos, que es
    // lo que hace cualquier editor: el clip se asoma y se va sin dar un salto.
    return fade;
}

const char* VisualizerEditor::propertyLabel(LayerProperty property) {
    const int mask=int(property)-int(LayerProperty::MaskCenterX);
    if(mask>=0 && mask<7)return uiText(viz::maskProperties()[mask].name);
    const int shape=static_cast<int>(property)-static_cast<int>(LayerProperty::TextBend);
    if(shape>=0 && shape<8) return uiText(viz::textShapeParams()[shape].name);
    switch (property) {
        case LayerProperty::X:        return "X";
        case LayerProperty::Y:        return "Y";
        case LayerProperty::ScaleX:   return "Escala X";
        case LayerProperty::ScaleY:   return "Escala Y";
        case LayerProperty::Rotation: return "Rotacion";
        case LayerProperty::Opacity:  return "Opacidad";
        case LayerProperty::FontSize: return "Tamano de fuente";
        case LayerProperty::ColorR:   return "Rojo";
        case LayerProperty::ColorG:   return "Verde";
        case LayerProperty::ColorB:   return "Azul";
        case LayerProperty::ColorA:   return "Alfa";
        case LayerProperty::Volume:   return "Volumen";
        case LayerProperty::TiltX:    return "Inclinacion X";
        case LayerProperty::TiltY:    return "Inclinacion Y";
        case LayerProperty::Depth:    return "Profundidad";
        case LayerProperty::Count:    break;
    }
    return "?";
}

float VisualizerEditor::staticProperty(const Layer& layer,
                                       LayerProperty property) const {
    const int mask=int(property)-int(LayerProperty::MaskCenterX);
    if(mask>=0 && mask<7)return layer.mask.*viz::maskProperties()[mask].member;
    const int shape=static_cast<int>(property)-static_cast<int>(LayerProperty::TextBend);
    if(shape>=0 && shape<8) return layer.textShape[shape];
    switch (property) {
        case LayerProperty::X:        return layer.x;
        case LayerProperty::Y:        return layer.y;
        case LayerProperty::ScaleX:   return layer.scaleX;
        case LayerProperty::ScaleY:   return layer.scaleY;
        case LayerProperty::Rotation: return layer.rotation;
        case LayerProperty::Opacity:  return layer.opacity;
        case LayerProperty::FontSize: return layer.fontSize;
        case LayerProperty::ColorR:   return layer.color[0];
        case LayerProperty::ColorG:   return layer.color[1];
        case LayerProperty::ColorB:   return layer.color[2];
        case LayerProperty::ColorA:   return layer.color[3];
        case LayerProperty::Volume:   return layer.volume;
        case LayerProperty::TiltX:    return layer.tiltX;
        case LayerProperty::TiltY:    return layer.tiltY;
        case LayerProperty::Depth:    return layer.depth;
        case LayerProperty::Count:    break;
    }
    return 0.0f;
}

void VisualizerEditor::setStaticProperty(Layer& layer, LayerProperty property,
                                         float value) {
    const int mask=int(property)-int(LayerProperty::MaskCenterX);
    if(mask>=0 && mask<7) {auto& target=layer.mask.*viz::maskProperties()[mask].member;
        target=viz::boundedMaskProperty(mask,value,target);return;}
    const int shape=static_cast<int>(property)-static_cast<int>(LayerProperty::TextBend);
    if(shape>=0 && shape<8) {layer.textShape[shape]=value;return;}
    switch (property) {
        case LayerProperty::X:        layer.x = value; break;
        case LayerProperty::Y:        layer.y = value; break;
        case LayerProperty::ScaleX:   layer.scaleX = value; break;
        case LayerProperty::ScaleY:   layer.scaleY = value; break;
        case LayerProperty::Rotation: layer.rotation = value; break;
        case LayerProperty::Opacity:  layer.opacity = value; break;
        case LayerProperty::FontSize: layer.fontSize = value; break;
        case LayerProperty::ColorR:   layer.color[0] = value; break;
        case LayerProperty::ColorG:   layer.color[1] = value; break;
        case LayerProperty::ColorB:   layer.color[2] = value; break;
        case LayerProperty::ColorA:   layer.color[3] = value; break;
        case LayerProperty::Volume:   layer.volume = value; break;
        case LayerProperty::TiltX:    layer.tiltX = value; break;
        case LayerProperty::TiltY:    layer.tiltY = value; break;
        case LayerProperty::Depth:    layer.depth = value; break;
        case LayerProperty::Count:    break;
    }
}

// ---------------------------------------------------------------------------
// La seleccion de claves
// ---------------------------------------------------------------------------

bool VisualizerEditor::keySelected(const KeyRef& ref) const {
    for (const KeyRef& other : m_selectedKeys)
        if (other.layerId == ref.layerId && other.effectId == ref.effectId &&
            other.property == ref.property && std::abs(other.atMs - ref.atMs) <= 0.5f)
            return true;
    return false;
}

std::vector<VisualizerEditor::KeyRef> VisualizerEditor::keysAt(int layerId, int effectId,
                                                              float atMs,float radiusMs) const {
    std::vector<KeyRef> out;
    if (effectId < 0) {
        const int at = layerIndexById(layerId);
        if (at < 0) return out;
        const Layer& layer = m_layers[static_cast<std::size_t>(at)];
        for (std::size_t track = 0; track < layer.tracks.size(); ++track)
            for (const PropertyKey& key : layer.tracks[track].keys)
                if (std::abs(key.atMs - atMs) <= radiusMs)
                    out.push_back({layerId, -1, static_cast<int>(track), key.atMs});
        return out;
    }
    const std::vector<Effect>* stack = &m_masterEffects;
    if (layerId >= 0) {
        const int at = layerIndexById(layerId);
        if (at < 0) return out;
        stack = &m_layers[static_cast<std::size_t>(at)].effects;
    }
    const int fx = effectIndexById(*stack, effectId);
    if (fx < 0) return out;
    for (const EffectKeyframe& key : (*stack)[static_cast<std::size_t>(fx)].keys)
        if (std::abs(key.atMs - atMs) <= radiusMs)
            out.push_back({layerId, effectId, static_cast<int>(key.property), key.atMs});
    return out;
}

void VisualizerEditor::selectKeysAt(int layerId, int effectId, float atMs, bool add) {
    const std::vector<KeyRef> here = keysAt(layerId, effectId, atMs);
    if (here.empty()) return;
    // Y el editor se pone en una propiedad que tenga clave ahi: seleccionar
    // un rombo tiene que ensenar su curva sin mas pasos.
    if (effectId < 0) {
        m_keyframeProperty = here.front().property;
        m_keyframeEditorOpen = true;
    } else {
        m_effectKeyframeProperty = here.front().property;
    }
    if (!add) {
        m_selectedKeys = here;
        return;
    }
    // Con Ctrl: si todas las de este rombo ya estaban, salen; si no, entran.
    bool all = true;
    for (const KeyRef& ref : here) all = all && keySelected(ref);
    if (all) {
        m_selectedKeys.erase(std::remove_if(m_selectedKeys.begin(), m_selectedKeys.end(),
            [&](const KeyRef& sel) {
                return sel.layerId == layerId && sel.effectId == effectId &&
                       std::abs(sel.atMs - atMs) <= 0.5f;
            }), m_selectedKeys.end());
    } else {
        for (const KeyRef& ref : here)
            if (!keySelected(ref)) m_selectedKeys.push_back(ref);
    }
}

void VisualizerEditor::deleteKey(const KeyRef& ref) {
    if (ref.effectId < 0) {
        const int at = layerIndexById(ref.layerId);
        if (at < 0) return;
        Layer& layer = m_layers[static_cast<std::size_t>(at)];
        if (ref.property < 0 || ref.property >= static_cast<int>(layer.tracks.size())) return;
        std::vector<PropertyKey>& keys = layer.tracks[static_cast<std::size_t>(ref.property)].keys;
        keys.erase(std::remove_if(keys.begin(), keys.end(), [&](const PropertyKey& key) {
            return std::abs(key.atMs - ref.atMs) <= 0.5f;
        }), keys.end());
        syncLinkedScale(layer, static_cast<LayerProperty>(ref.property));
        markDirty();
        return;
    }
    std::vector<Effect>* stack = &m_masterEffects;
    if (ref.layerId >= 0) {
        const int at = layerIndexById(ref.layerId);
        if (at < 0) return;
        stack = &m_layers[static_cast<std::size_t>(at)].effects;
    }
    const int fx = effectIndexById(*stack, ref.effectId);
    if (fx < 0) return;
    std::vector<EffectKeyframe>& keys = (*stack)[static_cast<std::size_t>(fx)].keys;
    keys.erase(std::remove_if(keys.begin(), keys.end(), [&](const EffectKeyframe& key) {
        return static_cast<int>(key.property) == ref.property &&
               std::abs(key.atMs - ref.atMs) <= 0.5f;
    }), keys.end());
    markDirty();
}

void VisualizerEditor::deleteSelectedKeys() {
    // Copia: borrar no puede recorrer la lista que se esta vaciando.
    const std::vector<KeyRef> doomed = m_selectedKeys;
    for (const KeyRef& ref : doomed) deleteKey(ref);
    m_selectedKeys.clear();
    m_pendingLabel = uiText("Delete keyframes");
}

int VisualizerEditor::keyCountOf(int layerId, int effectId) const {
    int count = 0;
    if (effectId < 0) {
        const int at = layerIndexById(layerId);
        if (at < 0) return 0;
        for (const PropertyTrack& track : m_layers[static_cast<std::size_t>(at)].tracks)
            count += static_cast<int>(track.keys.size());
        return count;
    }
    const std::vector<Effect>* stack = &m_masterEffects;
    if (layerId >= 0) {
        const int at = layerIndexById(layerId);
        if (at < 0) return 0;
        stack = &m_layers[static_cast<std::size_t>(at)].effects;
    }
    const int fx = effectIndexById(*stack, effectId);
    return fx < 0 ? 0 : static_cast<int>((*stack)[static_cast<std::size_t>(fx)].keys.size());
}

void VisualizerEditor::deleteAllKeysOf(int layerId, int effectId) {
    if (effectId < 0) {
        const int at = layerIndexById(layerId);
        if (at < 0) return;
        Layer& layer = m_layers[static_cast<std::size_t>(at)];
        // Lo que valia en el instante actual se queda como valor fijo: quitar
        // la animacion no puede dejar el clip en cero.
        for (std::size_t track = 0; track < layer.tracks.size(); ++track) {
            if (layer.tracks[track].keys.empty()) continue;
            const float frozen = sampleProperty(layer, static_cast<LayerProperty>(track), m_playheadMs);
            layer.tracks[track].keys.clear();
            setStaticProperty(layer, static_cast<LayerProperty>(track), frozen);
        }
    } else {
        std::vector<Effect>* stack = &m_masterEffects;
        if (layerId >= 0) {
            const int at = layerIndexById(layerId);
            if (at < 0) return;
            stack = &m_layers[static_cast<std::size_t>(at)].effects;
        }
        const int fx = effectIndexById(*stack, effectId);
        if (fx < 0) return;
        Effect& effect = (*stack)[static_cast<std::size_t>(fx)];
        // Igual: el valor de ahora se queda como fijo por propiedad.
        std::vector<std::pair<EffectProperty, float>> frozen;
        for (const EffectKeyframe& key : effect.keys) {
            bool seen = false;
            for (const auto& done : frozen) seen = seen || done.first == key.property;
            if (!seen) frozen.emplace_back(key.property,
                                           evaluateEffectPropertyBase(effect, key.property, m_playheadMs));
        }
        effect.keys.clear();
        for (const auto& value : frozen) setStaticEffectProperty(effect, value.first, value.second);
    }
    m_selectedKeys.erase(std::remove_if(m_selectedKeys.begin(), m_selectedKeys.end(),
        [&](const KeyRef& sel) { return sel.layerId == layerId && sel.effectId == effectId; }),
        m_selectedKeys.end());
    m_pendingLabel = uiText("Delete all keyframes");
    markDirty();
}

void VisualizerEditor::applyCurveToSelectedKeys(int easing, const std::array<float, 4>& curve) {
    int touched = 0;
    // A cada clave elegida se le da forma al tramo que ENTRA en ella: la
    // clave anterior de su propiedad es la que lo guarda. La primera clave
    // no tiene entrada y modela su salida.
    for (const KeyRef& ref : m_selectedKeys) {
        if (ref.effectId < 0) {
            const int at = layerIndexById(ref.layerId);
            if (at < 0) continue;
            Layer& layer = m_layers[static_cast<std::size_t>(at)];
            if (ref.property < 0 || ref.property >= static_cast<int>(layer.tracks.size())) continue;
            std::vector<PropertyKey>& keys = layer.tracks[static_cast<std::size_t>(ref.property)].keys;
            for (int index = 0; index < static_cast<int>(keys.size()); ++index)
                if (std::abs(keys[static_cast<std::size_t>(index)].atMs - ref.atMs) <= 0.5f) {
                    const int shaped = shapedKeyIndex(index, keys.size());
                    if (shaped < 0) break;
                    keys[static_cast<std::size_t>(shaped)].easing = easing;
                    keys[static_cast<std::size_t>(shaped)].curve = curve;
                    ++touched;
                    break;
                }
            continue;
        }
        std::vector<Effect>* stack = &m_masterEffects;
        if (ref.layerId >= 0) {
            const int at = layerIndexById(ref.layerId);
            if (at < 0) continue;
            stack = &m_layers[static_cast<std::size_t>(at)].effects;
        }
        const int fx = effectIndexById(*stack, ref.effectId);
        if (fx < 0) continue;
        std::vector<EffectKeyframe>& keys = (*stack)[static_cast<std::size_t>(fx)].keys;
        EffectKeyframe* shaped = shapedEffectKey(keys, ref.property, ref.atMs);
        if (shaped) {
            shaped->easing = easing;
            shaped->curve = curve;
            ++touched;
        }
    }
    if (touched > 0) {
        m_pendingLabel = uiText("Curve on several keyframes");
        markDirty();
    }
}

// La clave que guarda el tramo que ENTRA en la clave `atMs` de esa
// propiedad: la anterior; o ella misma si es la primera y hay otra despues.
VisualizerEditor::EffectKeyframe* VisualizerEditor::shapedEffectKey(
        std::vector<EffectKeyframe>& keys, int property, float atMs) {
    EffectKeyframe* self = nullptr;
    EffectKeyframe* previous = nullptr;
    bool hasNext = false;
    for (EffectKeyframe& key : keys) {
        if (static_cast<int>(key.property) != property) continue;
        if (std::abs(key.atMs - atMs) <= 0.5f) { self = &key; continue; }
        if (key.atMs < atMs && (!previous || key.atMs > previous->atMs)) previous = &key;
        if (key.atMs > atMs) hasNext = true;
    }
    if (previous) return previous;
    return hasNext ? self : nullptr;
}

std::string VisualizerEditor::describeKey(const KeyRef& ref) const {
    char text[128];
    if (ref.effectId < 0) {
        const int at = layerIndexById(ref.layerId);
        if (at < 0) return {};
        const Layer& layer = m_layers[static_cast<std::size_t>(at)];
        if (ref.property < 0 || ref.property >= static_cast<int>(layer.tracks.size())) return {};
        const std::vector<PropertyKey>& keys = layer.tracks[static_cast<std::size_t>(ref.property)].keys;
        for (int index = 0; index < static_cast<int>(keys.size()); ++index)
            if (std::abs(keys[static_cast<std::size_t>(index)].atMs - ref.atMs) <= 0.5f) {
                // La curva que se nombra es la que ENTRA en la clave.
                const int shaped = shapedKeyIndex(index, keys.size());
                std::snprintf(text, sizeof text, "%s  %.3g  (%s%s)",
                              uiText(propertyLabel(static_cast<LayerProperty>(ref.property))),
                              keys[static_cast<std::size_t>(index)].value,
                              index > 0 ? "<- " : "",
                              shaped >= 0 ? easingName(keys[static_cast<std::size_t>(shaped)].easing) : uiText("Linear"));
                return text;
            }
        return {};
    }
    const std::vector<Effect>* stack = &m_masterEffects;
    if (ref.layerId >= 0) {
        const int at = layerIndexById(ref.layerId);
        if (at < 0) return {};
        stack = &m_layers[static_cast<std::size_t>(at)].effects;
    }
    const int fx = effectIndexById(*stack, ref.effectId);
    if (fx < 0) return {};
    const Effect& effect = (*stack)[static_cast<std::size_t>(fx)];
    const FxDescriptor& descriptor = fxOf(effect.type);
    const EffectProperty property = static_cast<EffectProperty>(ref.property);
    const char* label = property == EffectProperty::Amount
        ? (descriptor.amount.label ? descriptor.amount.label : "Intensity")
        : property == EffectProperty::Speed ? "Speed" : nullptr;
    if (!label) {
        const FxParamSpec* spec = fxSpecFor(effect.type, property);
        label = spec && spec->label ? spec->label : "Parameter";
    }
    for (const EffectKeyframe& key : effect.keys)
        if (static_cast<int>(key.property) == ref.property &&
            std::abs(key.atMs - ref.atMs) <= 0.5f) {
            std::snprintf(text, sizeof text, "%s  %.3g  (%s)", uiText(label),
                          key.amount, easingName(key.easing));
            return text;
        }
    return {};
}

void VisualizerEditor::syncLinkedScale(Layer& layer, LayerProperty source) {
    if (!layer.scaleLinked ||
        (source != LayerProperty::ScaleX && source != LayerProperty::ScaleY))
        return;
    const LayerProperty target = source == LayerProperty::ScaleX
        ? LayerProperty::ScaleY : LayerProperty::ScaleX;
    setStaticProperty(layer, target, staticProperty(layer, source));
    layer.tracks[static_cast<std::size_t>(target)] =
        layer.tracks[static_cast<std::size_t>(source)];
}

bool VisualizerEditor::propertyAnimated(const Layer& layer,
                                        LayerProperty property) const {
    const auto index = static_cast<std::size_t>(property);
    return index < layer.tracks.size() && !layer.tracks[index].keys.empty();
}

// Una propiedad sin claves NO se interpola: devuelve su valor estatico. Eso es
// lo que permite mover una capa entera mientras su opacidad sigue animada, en
// vez de que tocar un campo destruya la animacion del vecino.
float VisualizerEditor::sampleProperty(const Layer& layer,
                                       LayerProperty property, float atMs) const {
    float preview=0;
    if(curveHoverValue(layer.id,-1,static_cast<int>(property),preview)) return preview;
    const auto index = static_cast<std::size_t>(property);
    if (index >= layer.tracks.size()) return staticProperty(layer, property);
    const std::vector<PropertyKey>& keys = layer.tracks[index].keys;
    return sampleCurveTrack(keys,atMs,staticProperty(layer,property));
}

float VisualizerEditor::sampleCurveTrack(const std::vector<PropertyKey>& keys,float atMs,float fallback) {
    if(keys.empty()) return fallback;
    const auto next=std::upper_bound(keys.begin(),keys.end(),atMs,[](float t,const PropertyKey& key){return t<key.atMs;});
    if(next==keys.begin()) return keys.front().value;
    if(next==keys.end()) return keys.back().value;
    const auto& a=*(next-1); const auto& b=*next;
    if(atMs==a.atMs) return a.value;
    return mixFloat(a.value,b.value,easedWithCurve((atMs-a.atMs)/std::max(.001f,b.atMs-a.atMs),a.easing,a.curve));
}

bool VisualizerEditor::propertyHasKeyAt(const Layer& layer,
                                        LayerProperty property, float atMs) const {
    const auto index = static_cast<std::size_t>(property);
    if (index >= layer.tracks.size()) return false;
    for (const PropertyKey& key : layer.tracks[index].keys)
        if (std::abs(key.atMs - atMs) <= 0.5f) return true;
    return false;
}

bool VisualizerEditor::toggleProperty(Layer& layer, LayerProperty property,
                                      float atMs) {
    if(layerEditingLocked(layer.id)) return false;
    const auto index = static_cast<std::size_t>(property);
    if (index >= layer.tracks.size()) return false;
    std::vector<PropertyKey>& keys = layer.tracks[index].keys;
    for (std::size_t i = 0; i < keys.size(); ++i) {
        if (std::abs(keys[i].atMs - atMs) > 0.5f) continue;
        // Quitar la ultima clave devuelve la propiedad a estatica conservando el
        // valor que tenia: apagar la animacion no debe mover nada de sitio.
        const float value = keys[i].value;
        keys.erase(keys.begin() + static_cast<std::ptrdiff_t>(i));
        if (keys.empty()) setStaticProperty(layer, property, value);
        syncLinkedScale(layer, property);
        markDirty();
        return false;
    }
    PropertyKey key;
    key.atMs = atMs;
    key.value = sampleProperty(layer, property, atMs);
    keys.push_back(key);
    std::sort(keys.begin(), keys.end(),
              [](const PropertyKey& a, const PropertyKey& b) { return a.atMs < b.atMs; });
    syncLinkedScale(layer, property);
    markDirty();
    return true;
}

// El rombo de Filmora: un boton pequeno pegado al valor que enciende o apaga la
// animacion DE ESA propiedad. Relleno = animada; hueco = estatica. Ambar cuando
// hay una clave justo en el instante actual, para saber si estas encima de una
// o entre dos.
bool VisualizerEditor::propertyDiamond(Layer& layer, LayerProperty property,
                                       float atMs) {
    const bool animated = propertyAnimated(layer, property);
    const bool onKey = animated && propertyHasKeyAt(layer, property, atMs);
    ImGui::PushID(static_cast<int>(property));
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const ImVec2 size(18.0f, 18.0f);
    const bool clicked = ImGui::InvisibleButton("##property-key", size);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 center(at.x + size.x * 0.5f, at.y + size.y * 0.5f);
    drawAnimationState(draw,at,animated,onKey);
    if (ImGui::IsItemHovered())
        draw->AddCircle(center, 7.5f, IM_COL32(255, 255, 255, 80));
    if (ImGui::IsItemHovered()) {
        ImGui::BeginTooltip();
        ImGui::TextUnformatted(propertyLabel(property));
        ImGui::TextDisabled("%s", animated
            ? (onKey ? uiText("Key here. Click to remove it.")
                     : uiText("Animated. Click to add a key here."))
            : uiText("Not animated. Editing changes the whole clip."));
        ImGui::EndTooltip();
    }
    ImGui::PopID();
    if (clicked) {
        toggleProperty(layer, property, atMs);
        m_keyframeProperty = static_cast<int>(property);
        m_keyframeEditorOpen = true;
        return true;
    }
    return false;
}

// Un valor con su rombo delante. Devuelve true si el valor cambio, y se encarga
// de que ese cambio sea estatico o una clave segun corresponda: nunca crea
// animacion por accidente.
bool VisualizerEditor::propertyDrag(Layer& layer, LayerProperty property,
                                    const char* label, float atMs, float speed,
                                    float minimum, float maximum,
                                    const char* format) {
    const bool stacked=ImGui::CalcTextSize(label).x>110 || ImGui::GetContentRegionAvail().x<250;
    if(stacked) ImGui::TextWrapped("%s",label);
    propertyDiamond(layer, property, atMs);
    ImGui::SameLine();
    float value = sampleProperty(layer, property, atMs);
    ImGui::PushID(static_cast<int>(property));
    if(stacked) ImGui::SetNextItemWidth(-1);
    const bool changed = ImGui::DragFloat(stacked ? "##value" : label, &value, speed, minimum, maximum,
                                          format);
    ImGui::PopID();
    if (changed) applyPropertyEdit(layer, property, value, atMs);
    return changed;
}

bool VisualizerEditor::propertySlider(Layer& layer, LayerProperty property,
                                      const char* label, float atMs,
                                      float minimum, float maximum,
                                      const char* format) {
    const bool stacked=ImGui::CalcTextSize(label).x>110 || ImGui::GetContentRegionAvail().x<250;
    if(stacked) ImGui::TextWrapped("%s",label);
    propertyDiamond(layer, property, atMs);
    ImGui::SameLine();
    float value = sampleProperty(layer, property, atMs);
    ImGui::PushID(static_cast<int>(property));
    if(stacked) ImGui::SetNextItemWidth(-1);
    const bool changed = ImGui::SliderFloat(stacked ? "##value" : label, &value, minimum, maximum, format);
    ImGui::PopID();
    if (changed) applyPropertyEdit(layer, property, value, atMs);
    return changed;
}

bool VisualizerEditor::hasLayerAnimation(const Layer& layer) const {
    for (const PropertyTrack& track : layer.tracks)
        if (!track.keys.empty()) return true;
    for (const Effect& effect : layer.effects)
        if (!effect.keys.empty()) return true;
    return !layer.animationCues.empty();
}

float VisualizerEditor::keyPickMs() const {
    const double fps = m_export.fps > 0 ? m_export.fps : 60.0;
    return static_cast<float>(std::max(6.0, 500.0 / fps));
}

template <typename Keys>
bool VisualizerEditor::seekToNeighbourKey(VisualizerHost& host, const Keys& keys,
                                          float atMs, int direction) {
    if (!host.seek) return false;
    const float* best = nullptr;
    for (const auto& key : keys) {
        const float at = key.atMs;
        // Estrictamente antes o despues, con un margen: si no, «siguiente»
        // sobre la clave en la que ya estas no te mueve.
        if (direction < 0 && at >= atMs - 0.25f) continue;
        if (direction > 0 && at <= atMs + 0.25f) continue;
        if (!best || (direction < 0 ? at > *best : at < *best)) best = &key.atMs;
    }
    if (!best) return false;
    seekTimeline(host,static_cast<double>(*best));
    return true;
}

bool VisualizerEditor::drawCurveEditor(PropertyKey& key,const PropertyKey* next) {
    const bool segment=next && next->atMs>key.atMs;
    const bool descending=segment && next->value<key.value;
    const bool overshoot=key.easing==8 || key.easing==5 || key.easing==6;
    const float valueLow=overshoot ? -1.05f : -.05f;
    const float valueHigh=overshoot ? 2.05f : 1.05f;
    if(segment) ImGui::TextWrapped("Tramo %.3f - %.3f s | %.3f -> %.3f",
        key.atMs/1000,next->atMs/1000,key.value,next->value);
    else ImGui::TextWrapped("%s", uiText("No transition after this key yet."));
    const ImVec2 size(std::max(100.0f, ImGui::GetContentRegionAvail().x), m_advancedView ? 240.0f : 140.0f);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##bezier-curve", size,
                           ImGuiButtonFlags_MouseButtonLeft);
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(at, ImVec2(at.x + size.x, at.y + size.y),
                        IM_COL32(15, 18, 24, 255), 5.0f);
    draw->AddRect(at, ImVec2(at.x + size.x, at.y + size.y),
                  IM_COL32(63, 70, 85, 255), 5.0f);
    const ImVec2 lo(at.x + 54, at.y + 18);
    const ImVec2 hi(at.x + size.x - 14, at.y + size.y - 28);
    const auto screen = [&](float x, float y) {
        const float displayed=descending ? 1-y : y;
        return ImVec2(lo.x + clamp01(x) * (hi.x - lo.x),
                      hi.y - (displayed-valueLow)/(valueHigh-valueLow) * (hi.y - lo.y));
    };
    for (int division = 1; division < 4; ++division) {
        const float ratio = static_cast<float>(division) / 4.0f;
        const float x = lo.x + (hi.x - lo.x) * ratio;
        const float y = lo.y + (hi.y - lo.y) * ratio;
        draw->AddLine({x, lo.y}, {x, hi.y}, IM_COL32(48, 54, 67, 150));
        draw->AddLine({lo.x, y}, {hi.x, y}, IM_COL32(48, 54, 67, 150));
    }
    draw->PushClipRect(at, ImVec2(at.x + size.x, at.y + size.y), true);
    for(float progress:{0.0f,.5f,1.0f}) {
        const ImVec2 row=screen(0,progress);
        draw->AddLine({lo.x,row.y},{hi.x,row.y},IM_COL32(77,90,109,170));
        char valueLabel[32];
        std::snprintf(valueLabel,sizeof valueLabel,"%.2f",segment ? key.value+(next->value-key.value)*progress : progress);
        draw->AddText({at.x+3,row.y-7},IM_COL32(146,163,182,255),valueLabel);
        const ImVec2 column=screen(progress,0);
        char timeLabel[32];
        std::snprintf(timeLabel,sizeof timeLabel,segment ? "%.2fs" : "%.0f%%",
            segment ? (key.atMs+(next->atMs-key.atMs)*progress)/1000 : progress*100);
        const ImVec2 labelSize=ImGui::CalcTextSize(timeLabel);
        draw->AddText({std::clamp(column.x-labelSize.x*.5f,at.x,at.x+size.x-labelSize.x),hi.y+7},
            IM_COL32(146,163,182,255),timeLabel);
    }
    if(segment && m_playheadMs>=key.atMs && m_playheadMs<=next->atMs) {
        const float playhead=(m_playheadMs-key.atMs)/(next->atMs-key.atMs);
        const ImVec2 point=screen(playhead,easedWithCurve(playhead,key.easing,key.curve));
        draw->AddLine({point.x,lo.y},{point.x,hi.y},IM_COL32(96,220,191,145));
        draw->AddCircleFilled(point,4,IM_COL32(96,220,191,255));
    }
    ImVec2 previous = screen(0.0f, 0.0f);
    for (int sample = 1; sample <= 64; ++sample) {
        const float x = static_cast<float>(sample) / 64.0f;
        const ImVec2 next = screen(x, easedWithCurve(x, key.easing, key.curve));
        draw->AddLine(previous, next, IM_COL32(255, 198, 75, 255), 2.0f);
        previous = next;
    }
    bool changed = false;
    if (key.easing == 8) {
        const ImVec2 start = screen(0.0f, 0.0f);
        const ImVec2 end = screen(1.0f, 1.0f);
        const ImVec2 first = screen(key.curve[0], key.curve[1]);
        const ImVec2 second = screen(key.curve[2], key.curve[3]);
        draw->AddLine(start, first, IM_COL32(112, 193, 231, 210), 1.25f);
        draw->AddLine(end, second, IM_COL32(112, 193, 231, 210), 1.25f);
        draw->AddCircleFilled(first, 5.0f, IM_COL32(112, 193, 231, 255));
        draw->AddCircleFilled(second, 5.0f, IM_COL32(112, 193, 231, 255));
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            m_curveHandle=-1;
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            const auto distance2 = [&](const ImVec2& point) {
                const float dx = mouse.x - point.x, dy = mouse.y - point.y;
                return dx * dx + dy * dy;
            };
            if (distance2(first) <= 144.0f) m_curveHandle = 0;
            else if (distance2(second) <= 144.0f) m_curveHandle = 1;
        }
        if (m_curveHandle >= 0 && ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            const int base = m_curveHandle == 0 ? 0 : 2;
            const float x = std::clamp((mouse.x - lo.x) /
                                       std::max(1.0f, hi.x - lo.x), 0.0f, 1.0f);
            const float displayed=valueLow+(hi.y-mouse.y)/std::max(1.0f,hi.y-lo.y)*(valueHigh-valueLow);
            const float y=std::clamp(descending ? 1-displayed : displayed,-1.0f,2.0f);
            if (std::abs(key.curve[base] - x) > 0.0001f ||
                std::abs(key.curve[base + 1] - y) > 0.0001f) {
                key.curve[base] = x;
                key.curve[base + 1] = y;
                changed = true;
            }
        }
    }
    draw->PopClipRect();
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) m_curveHandle = -1;
    if (hovered) {
        const float progress=std::clamp((ImGui::GetIO().MousePos.x-lo.x)/std::max(1.0f,hi.x-lo.x),0.0f,1.0f);
        const float value=easedWithCurve(progress,key.easing,key.curve);
        if(segment) ImGui::SetTooltip("%.3f s | %.4f\n%s",
            (key.atMs+(next->atMs-key.atMs)*progress)/1000,key.value+(next->value-key.value)*value,
            key.easing==8 ? "Arrastra los tiradores para ajustar la transicion." : "Elige curva personalizada para editar los tiradores.");
        else if(key.easing==8) ImGui::SetTooltip("%s",uiText("Drag either handle to shape the transition"));
    }
    return changed;
}

// EL EDITOR DE VINCULOS. Una fila por vinculo: que propiedad, que pattern,
// que fila, cuanto suma y con que ataque y caida. Solo en el espacio
// avanzado; en basico se dice cuantos hay, porque siguen sonando.
void VisualizerEditor::drawPatternLinks(std::vector<PatternLink>& links,
                                        const Layer* layer, const Effect* effect) {
    if (!m_advancedView) {
        if (!links.empty())
            ImGui::TextDisabled("%d %s", static_cast<int>(links.size()),
                                uiText("pattern links (advanced workspace). They stay active."));
        return;
    }
    ImGui::PushID(layer ? "layer-links" : "effect-links");
    ImGui::SeparatorText(uiText("Pattern links"));
    // Las propiedades que se pueden vincular, con su nombre.
    struct Choice { int property; std::string label; };
    std::vector<Choice> choices;
    if (layer) {
        static const LayerProperty kLayerChoices[] = {
            LayerProperty::X, LayerProperty::Y, LayerProperty::ScaleX, LayerProperty::ScaleY,
            LayerProperty::Rotation, LayerProperty::Opacity, LayerProperty::FontSize,
            LayerProperty::ColorR, LayerProperty::ColorG, LayerProperty::ColorB,
            LayerProperty::ColorA, LayerProperty::Volume,
            LayerProperty::TiltX, LayerProperty::TiltY, LayerProperty::Depth};
        for (LayerProperty property : kLayerChoices) {
            if ((layer->type == LayerType::Audio || layer->audioGroup) && property != LayerProperty::Volume) continue;
            if (layer->type != LayerType::Audio && !layer->audioGroup && property == LayerProperty::Volume) continue;
            choices.push_back({static_cast<int>(property), uiText(propertyLabel(property))});
        }
    } else if (effect) {
        const FxDescriptor& fx = fxOf(effect->type);
        choices.push_back({static_cast<int>(EffectProperty::Amount),
                           uiText(fx.amount.label ? fx.amount.label : "Amount")});
        choices.push_back({static_cast<int>(EffectProperty::Speed), uiText("Speed")});
        for (int i = 2; i < static_cast<int>(EffectProperty::Count); ++i)
            if (const auto* spec=fxSpecFor(effect->type,static_cast<EffectProperty>(i)))
                if(continuousEffectProperty(effect->type,spec->property)) choices.push_back({i,uiText(spec->label)});
    }
    const auto choiceLabel = [&](int property) -> const char* {
        for (const Choice& choice : choices)
            if (choice.property == property) return choice.label.c_str();
        return "?";
    };
    int remove = -1;
    for (int index = 0; index < static_cast<int>(links.size()); ++index) {
        PatternLink& link = links[static_cast<std::size_t>(index)];
        ImGui::PushID(index);
        ImGui::SetNextItemWidth(130.0f);
        if (ImGui::BeginCombo("##link-property", choiceLabel(link.property))) {
            for (const Choice& choice : choices)
                if (ImGui::Selectable(choice.label.c_str(), choice.property == link.property)) {
                    link.property = choice.property;
                    markDirty();
                }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        const auto* pattern = m_patterns.pattern(link.patternId);
        ImGui::SetNextItemWidth(130.0f);
        if (ImGui::BeginCombo("##link-pattern", pattern ? pattern->name.c_str()
                : link.patternId >= 0 ? uiText("Pattern ausente (sin disparos)") : uiText("Sin pattern"))) {
            for (const auto& p : m_patterns.patterns) {
                ImGui::PushID(p.id);
                if (ImGui::Selectable(p.name.c_str(), link.patternId == p.id)) {
                    link.patternId = p.id;
                    link.lane = -1;
                    markDirty();
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(90.0f);
        const bool laneValid = pattern && link.lane >= 0 &&
                               link.lane < static_cast<int>(pattern->lanes.size());
        if (ImGui::BeginCombo("##link-lane", laneValid ? pattern->lanes[static_cast<std::size_t>(link.lane)].c_str()
                                                       : uiText("All rows"))) {
            if (ImGui::Selectable(uiText("All rows"), link.lane < 0)) { link.lane = -1; markDirty(); }
            if (pattern)
                for (int lane = 0; lane < static_cast<int>(pattern->lanes.size()); ++lane) {
                    ImGui::PushID(lane);
                    if (ImGui::Selectable(pattern->lanes[static_cast<std::size_t>(lane)].c_str(), link.lane == lane)) {
                        link.lane = lane;
                        markDirty();
                    }
                    ImGui::PopID();
                }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) remove = index;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", uiText("Remove this link"));
        ImGui::SetNextItemWidth(110.0f);
        if (ImGui::DragFloat(uiText("Amount"), &link.amount, 0.5f, -100000.0f, 100000.0f, "%.2f")) markDirty();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText("What each hit adds at full velocity, in the property's own units. Negative subtracts."));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(80.0f);
        if (ImGui::DragFloat(uiText("Attack"), &link.attackMs, 1.0f, 1.0f, 5000.0f, "%.0f ms")) {
            link.attackMs = std::max(1.0f, link.attackMs);
            markDirty();
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(80.0f);
        if (ImGui::DragFloat(uiText("Decay"), &link.decayMs, 1.0f, 1.0f, 10000.0f, "%.0f ms")) {
            link.decayMs = std::max(1.0f, link.decayMs);
            markDirty();
        }
        ImGui::PopID();
    }
    if (remove >= 0) {
        links.erase(links.begin() + remove);
        markDirty();
    }
    if (ImGui::SmallButton(uiText("+ Link a property to a pattern"))) {
        PatternLink link;
        if (!choices.empty()) link.property = choices.front().property;
        if (!m_patterns.patterns.empty()) link.patternId = m_patterns.patterns.front().id;
        // Una cantidad que se vea: un decimo de escala, diez pixeles, media
        // opacidad... con 0 parece que no hace nada.
        link.amount = layer ? (link.property == static_cast<int>(LayerProperty::X) ||
                               link.property == static_cast<int>(LayerProperty::Y) ? 20.0f : 0.2f)
                            : 1.0f;
        links.push_back(link);
        markDirty();
    }
    if (m_patterns.patterns.empty())
        ImGui::TextDisabled("%s", uiText("Create a pattern in the playlist first."));
    ImGui::PopID();
}

void VisualizerEditor::drawKeyframeEditor(VisualizerHost& host, Layer& layer,
                                          float atMs) {
    m_keyframeEditorOpen = false;
    ImGui::PushID("keyframe-editor");
    ImGui::SeparatorText(m_advancedView ? "CURVAS / PROPIEDAD" : "ANIMACION");
    const auto available = [&](LayerProperty property) {
        if (layer.type == LayerType::Audio || layer.audioGroup) return property == LayerProperty::Volume;
        if (property == LayerProperty::Volume) return false;
        if(property>=LayerProperty::MaskCenterX && property<=LayerProperty::MaskFeather)
            return layer.mask.mode!=0 && (property>=LayerProperty::MaskAmount || layer.mask.mode>=3);
        if(property>=LayerProperty::TextBend && property<=LayerProperty::TextDepth) return layer.type==LayerType::Text;
        return property != LayerProperty::FontSize || layer.type == LayerType::Text;
    };
    if (m_keyframeProperty < 0 || m_keyframeProperty >= static_cast<int>(LayerProperty::Count) ||
        !available(static_cast<LayerProperty>(m_keyframeProperty)))
        m_keyframeProperty = static_cast<int>((layer.type == LayerType::Audio || layer.audioGroup) ? LayerProperty::Volume : LayerProperty::X);
    const auto chosen = static_cast<LayerProperty>(m_keyframeProperty);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##animated-property",propertyLabel(chosen))) {
        for (int i=0;i<static_cast<int>(LayerProperty::Count);++i) {
            const auto property=static_cast<LayerProperty>(i); if (!available(property)) continue;
            ImGui::PushID(i);
            const std::string label=std::string(propertyLabel(property))+"  ("+std::to_string(layer.tracks[i].keys.size())+")";
            if (ImGui::Selectable(label.c_str(),i==m_keyframeProperty)) m_keyframeProperty=i;
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (layer.tracks[static_cast<size_t>(m_keyframeProperty)].keys.empty())
        ImGui::TextWrapped("Esta propiedad aun no tiene animacion. Anade una clave, mueve el cabezal y cambia su valor para crear la transicion.");
    if (m_keyframeProperty >= 0 &&
        m_keyframeProperty < static_cast<int>(LayerProperty::Count) &&
        available(static_cast<LayerProperty>(m_keyframeProperty))) {
        const LayerProperty property = static_cast<LayerProperty>(m_keyframeProperty);
        std::vector<PropertyKey>& keys =
            layer.tracks[static_cast<std::size_t>(property)].keys;
        // Direct key selection, including dense/overlapping regions: time and
        // value identify the exact property instead of an anonymous diamond.
        if (!keys.empty() && ImGui::BeginCombo("Clave",m_selectedKeys.empty() ? "Elige una clave" : "Seleccionar por tiempo / valor")) {
            for (size_t i=0;i<keys.size();++i) {
                const auto& item=keys[i]; char label[96];
                std::snprintf(label,sizeof label,"%.3f s  =  %.4f##%zu",item.atMs/1000,item.value,i);
                if (ImGui::Selectable(label)) {
                    m_selectedKeys={{layer.id,-1,static_cast<int>(property),item.atMs}};
                    if (host.seek) seekTimeline(host,item.atMs);
                }
            }
            ImGui::EndCombo();
        }
        // LA CLAVE SELECCIONADA MANDA. Si hay una clave de esta propiedad en la
        // seleccion, es esa la que se edita, este el cabezal donde este:
        // seleccionar es senalar, y senalar tiene que bastar. Sin seleccion,
        // la que hay bajo el cabezal, como antes.
        int keyIndex = -1;
        for (auto sel = m_selectedKeys.rbegin(); sel != m_selectedKeys.rend() && keyIndex < 0; ++sel) {
            if (sel->layerId != layer.id || sel->effectId >= 0 ||
                sel->property != static_cast<int>(property)) continue;
            for (int index = 0; index < static_cast<int>(keys.size()); ++index)
                if (std::abs(keys[static_cast<std::size_t>(index)].atMs - sel->atMs) <= 0.5f) {
                    keyIndex = index;
                    break;
                }
        }
        if (keyIndex < 0)
            for (int index = 0; index < static_cast<int>(keys.size()); ++index)
                if (std::abs(keys[static_cast<std::size_t>(index)].atMs - atMs) <=
                    keyPickMs()) {
                    keyIndex = index;
                    break;
                }
        // IR A UNA CLAVE, en vez de pedirte que la caces con el raton. Los
        // presets y la curva Bezier existian desde siempre; lo que no habia era
        // forma fiable de ponerse encima de una clave para verlos.
        if (!keys.empty()) {
            if (ImGui::SmallButton(uiText("< Key")))
                seekToNeighbourKey(host, keys, atMs, -1);
            ImGui::SameLine();
            if (ImGui::SmallButton(uiText("Key >")))
                seekToNeighbourKey(host, keys, atMs, +1);
            ImGui::SameLine();
            ImGui::TextDisabled("%d", static_cast<int>(keys.size()));
        }
        if (keyIndex < 0) {
            if (ImGui::Button(uiText("Add key at playhead")))
                toggleProperty(layer, property, atMs);
            if (!keys.empty()) {
                ImGui::SameLine();
                ImGui::TextDisabled("%s", uiText(
                    "Use < Key and Key > to land on one"));
            }
        } else {
            PropertyKey& key = keys[static_cast<std::size_t>(keyIndex)];
            // Cual es, para no editar a ciegas cuando el cabezal esta en otro sitio.
            ImGui::TextDisabled("%s %s", uiText("Key at"), formatTime(key.atMs).c_str());
            if (ImGui::Button(uiText("Remove this key"))) {
                const KeyRef doomed{layer.id, -1, static_cast<int>(property), key.atMs};
                deleteKey(doomed);
                m_selectedKeys.erase(std::remove_if(m_selectedKeys.begin(), m_selectedKeys.end(),
                    [&](const KeyRef& sel) {
                        return sel.layerId == doomed.layerId && sel.effectId < 0 &&
                               sel.property == doomed.property &&
                               std::abs(sel.atMs - doomed.atMs) <= 0.5f;
                    }), m_selectedKeys.end());
                ImGui::PopID();
                return;
            }
            float seconds = key.atMs / 1000.0f;
            if (ImGui::DragFloat(uiText("Time"), &seconds, 0.001f, 0.0f,
                                 static_cast<float>(m_durationMs / 1000.0), "%.3f s")) {
                const float movedTo = std::clamp(seconds * 1000.0f, 0.0f,
                                                 static_cast<float>(m_durationMs));
                // La seleccion nombra la clave por su instante: si se mueve,
                // la seleccion se mueve con ella o la perderia.
                for (KeyRef& sel : m_selectedKeys)
                    if (sel.layerId == layer.id && sel.effectId < 0 &&
                        sel.property == static_cast<int>(property) &&
                        std::abs(sel.atMs - key.atMs) <= 0.5f)
                        sel.atMs = movedTo;
                key.atMs = movedTo;
                std::sort(keys.begin(), keys.end(),
                          [](const PropertyKey& a, const PropertyKey& b) {
                              return a.atMs < b.atMs;
                          });
                syncLinkedScale(layer, property);
                if (host.seek) seekTimeline(host,movedTo);
                markDirty();
                // Sorting changes what the old reference points to. Resume the
                // selected key next frame before exposing value/curve controls.
                ImGui::PopID();
                return;
            }
            if (ImGui::DragFloat(uiText("Value"), &key.value, 0.01f,
                                 -20000.0f, 20000.0f, "%.4f")) {
                syncLinkedScale(layer, property);
                markDirty();
            }
            // LA CURVA QUE LLEGA. Lo que se edita es el tramo que ENTRA en esta
            // clave -desde la anterior-, que es lo que uno acaba de crear al
            // mover el cabezal y cambiar el valor. El dato vive en la clave
            // anterior; la primera clave modela su salida, que es la unica.
            const int shapedIndex = shapedKeyIndex(keyIndex, keys.size());
            if (shapedIndex < 0) {
                ImGui::TextDisabled("%s", uiText("A single key has no transition yet: add another and the curve appears here."));
            } else {
                PropertyKey& shaped = keys[static_cast<std::size_t>(shapedIndex)];
                const PropertyKey& arrives = keys[static_cast<std::size_t>(shapedIndex + 1)];
                std::array<std::string, kEasingCount> easingText;
                std::array<const char*, kEasingCount> easingItems{};
                for (int easing = 0; easing < kEasingCount; ++easing) {
                    easingText[static_cast<std::size_t>(easing)] = easingName(easing);
                    easingItems[static_cast<std::size_t>(easing)] =
                        easingText[static_cast<std::size_t>(easing)].c_str();
                }
                int easing = std::clamp(shaped.easing, 0, kEasingCount - 1);
                if (vizui::curveCombo(uiText(keyIndex > 0 ? "Curve into this key" : "Curve out of the first key"),
                                 &easing, easingItems.data(), kEasingCount,[&](int e,float t){return easedWithCurve(t,e,shaped.curve);},
                                 [&](int e){requestCurveHover(layer.id,-1,static_cast<int>(property),shaped,arrives,e);})) {
                    shaped.easing = easing;
                    syncLinkedScale(layer, property);
                    markDirty();
                }
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("%s", uiText(keyIndex > 0
                        ? "How the value travels from the previous key to this one."
                        : "The first key has no way in: this shapes the way out to the next one."));
                if (drawCurveEditor(shaped, &arrives)) {
                    syncLinkedScale(layer, property);
                    markDirty();
                }
                if (shaped.easing == 8)
                    ImGui::TextWrapped("%s", uiText("Custom curve: drag the two orange handles on the graph, or type them below. Shift while dragging keeps one axis."));
                // Varias a la vez: la curva de ESTA clave se copia a todas las
                // seleccionadas. Ajustar diez claves una a una es lo que hace
                // que nadie ajuste diez claves.
                if (m_selectedKeys.size() > 1) {
                    char apply[96];
                    std::snprintf(apply, sizeof apply, "%s (%d)",
                                  uiText("Apply this curve to the selected keys"),
                                  static_cast<int>(m_selectedKeys.size()));
                    if (ImGui::Button(apply)) applyCurveToSelectedKeys(shaped.easing, shaped.curve);
                }
                if (shaped.easing == 8) {
                    float curve[4] = {shaped.curve[0], shaped.curve[1],
                                      shaped.curve[2], shaped.curve[3]};
                    if (ImGui::DragFloat4(uiText("Bezier handles"), curve, 0.005f,
                                          -1.0f, 2.0f, "%.3f")) {
                        shaped.curve[0] = clamp01(curve[0]);
                        shaped.curve[1] = std::clamp(curve[1], -1.0f, 2.0f);
                        shaped.curve[2] = clamp01(curve[2]);
                        shaped.curve[3] = std::clamp(curve[3], -1.0f, 2.0f);
                        syncLinkedScale(layer, property);
                        markDirty();
                    }
                }
            }
        }
    }
    ImGui::PopID();
}

void VisualizerEditor::applyPropertyEdit(Layer& layer, LayerProperty property,
                                         float value, float atMs) {
    if(layerEditingLocked(layer.id)) return;
    const auto editOne = [&](LayerProperty edited, float editedValue) {
        if (!propertyAnimated(layer, edited)) {
        // Sin animar: el valor es del clip entero. Esto es lo que evita que
        // colocar un personaje en su sitio lo deje animado por accidente.
            setStaticProperty(layer, edited, editedValue);
            return;
        }
        std::vector<PropertyKey>& keys =
            layer.tracks[static_cast<std::size_t>(edited)].keys;
        for (PropertyKey& key : keys)
            if (std::abs(key.atMs - atMs) <= 0.5f) {
                key.value = editedValue;
                return;
            }
        PropertyKey key;
        key.atMs = atMs;
        key.value = editedValue;
        keys.push_back(key);
        std::sort(keys.begin(), keys.end(),
                  [](const PropertyKey& a, const PropertyKey& b) {
                      return a.atMs < b.atMs;
                  });
    };
    editOne(property, value);
    syncLinkedScale(layer, property);
    markDirty();
}

// Un proyecto guardado con el modelo de foto se reparte entre las pistas: cada
// foto aporta una clave a CADA propiedad. El resultado se ve igual que antes, y
// a partir de ahi ya se puede tocar una sola.
void VisualizerEditor::shiftLayerContent(Layer& layer, float deltaMs,bool includeChildren) {
    if(includeChildren && layer.type==LayerType::Group) shiftGroupChildren(layer.id,deltaMs);
    if (std::abs(deltaMs) < 0.001f) return;
    viz::shiftVideoTime(layer.videoTime,deltaMs);
    layer.videoFadeClock.shift(deltaMs);layer.audioFadeClock.shift(deltaMs);
    if(layer.clipMotion.fixedEnvelope){layer.clipMotion.startMs+=deltaMs;layer.clipMotion.endMs+=deltaMs;}
    if(layer.compoundFixedEnvelope) {layer.compoundEnvelopeStartMs+=deltaMs;layer.compoundEnvelopeEndMs+=deltaMs;}
    // Todo lo que este anclado a un instante se va con el clip. Si algo de esto
    // se quedara atras, mover un clip cambiaria su animacion en vez de
    // trasladarla, que es lo que se veia: las claves dibujadas fuera del clip.
    for (PropertyTrack& track : layer.tracks)
        for (PropertyKey& key : track.keys) key.atMs += deltaMs;
    for (Effect& effect : layer.effects) {
        effect.startMs += deltaMs;
        effect.endMs += deltaMs;
        effect.contentClock.shift(deltaMs);
        for (EffectKeyframe& key : effect.keys) key.atMs += deltaMs;
    }
    for (AnimationCue& cue : layer.animationCues) cue.atMs += deltaMs;
    // Las claves antiguas en formato foto solo sobreviven hasta que se migran,
    // pero mientras existan tienen que moverse igual.
    for (Keyframe& key : layer.keys) key.atMs += deltaMs;
}

void VisualizerEditor::retargetSelectedKeys(int layerId, int effectId,
                                            float fromMs, float toMs) {
    for (KeyRef& sel : m_selectedKeys)
        if (sel.layerId == layerId && sel.effectId == effectId &&
            std::abs(sel.atMs - fromMs) <= 0.5f) sel.atMs = toMs;
}

void VisualizerEditor::moveLayerKeysAt(Layer& layer, float fromMs, float toMs) {
    bool moved = false;
    for (PropertyTrack& track : layer.tracks) {
        bool touched = false;
        for (PropertyKey& key : track.keys)
            if (std::abs(key.atMs - fromMs) <= 0.5f) {
                key.atMs = toMs;
                touched = true;
            }
        // Reordenar solo la pista que cambio: arrastrar una clave por encima de
        // otra tiene que dejar la lista coherente, no invertida.
        if (touched) {
            std::sort(track.keys.begin(), track.keys.end(),
                      [](const PropertyKey& a, const PropertyKey& b) {
                          return a.atMs < b.atMs;
                      });
            moved = true;
        }
    }
    if (moved) markDirty();
}

void VisualizerEditor::migrateLegacyKeys(Layer& layer) {
    if (layer.keys.empty()) return;
    const auto push = [&](LayerProperty property, float value, float atMs, int easing) {
        auto& keys = layer.tracks[static_cast<std::size_t>(property)].keys;
        keys.push_back({atMs, value, easing});
    };
    for (const Keyframe& key : layer.keys) {
        push(LayerProperty::X, key.x, key.atMs, key.easing);
        push(LayerProperty::Y, key.y, key.atMs, key.easing);
        push(LayerProperty::ScaleX, key.scaleX, key.atMs, key.easing);
        push(LayerProperty::ScaleY, key.scaleY, key.atMs, key.easing);
        push(LayerProperty::Rotation, key.rotation, key.atMs, key.easing);
        push(LayerProperty::Opacity, key.opacity, key.atMs, key.easing);
        push(LayerProperty::FontSize, key.fontSize, key.atMs, key.easing);
        push(LayerProperty::ColorR, key.color[0], key.atMs, key.easing);
        push(LayerProperty::ColorG, key.color[1], key.atMs, key.easing);
        push(LayerProperty::ColorB, key.color[2], key.atMs, key.easing);
        push(LayerProperty::ColorA, key.color[3], key.atMs, key.easing);
    }
    for (PropertyTrack& track : layer.tracks)
        std::sort(track.keys.begin(), track.keys.end(),
                  [](const PropertyKey& a, const PropertyKey& b) { return a.atMs < b.atMs; });
    layer.keys.clear();
}

void VisualizerEditor::upsertLayerKey(Layer& layer, const Keyframe& value) {
    for (Keyframe& key : layer.keys) {
        if (std::abs(key.atMs - value.atMs) > 0.5f) continue;
        key = value;
        markDirty();
        return;
    }
    layer.keys.push_back(value);
    std::sort(layer.keys.begin(), layer.keys.end(), [](const Keyframe& a, const Keyframe& b) {
        return a.atMs < b.atMs;
    });
    markDirty();
}

void VisualizerEditor::moveEffect(Layer& layer, int index, int direction) {
    const int count = static_cast<int>(layer.effects.size());
    const int target = index + direction;
    if (index < 0 || index >= count || target < 0 || target >= count) return;
    std::swap(layer.effects[static_cast<std::size_t>(index)],
              layer.effects[static_cast<std::size_t>(target)]);
    // La seleccion viaja sola: apunta al efecto, no a la fila que ocupaba.
    // Antes habia que corregirla aqui a mano, y ese apaño solo cubria ESTE
    // gesto -reordenar-; borrar o pegar delante seguian moviendo la seleccion
    // a otro efecto en silencio.
    markDirty();
}

float VisualizerEditor::staticEffectProperty(const Effect& effect,
                                              EffectProperty property) const {
    if(const auto* value=extraEffectValue(effect,property)) return *value;
    if (property == EffectProperty::Speed) return effect.speed;
    const int index = paramIndexOf(property);
    if (index >= 0) return effect.params[static_cast<std::size_t>(index)];
    return effect.amount;
}

void VisualizerEditor::setStaticEffectProperty(Effect& effect,
                                                EffectProperty property,
                                                float value) {
    if(const auto* slot=extraEffectValue(effect,property)) { *const_cast<float*>(slot)=value;return; }
    if (property == EffectProperty::Speed) { effect.speed = value; return; }
    const int index = paramIndexOf(property);
    if (index >= 0) { effect.params[static_cast<std::size_t>(index)] = value; return; }
    if (property == EffectProperty::Amount) effect.amount = value;
}

float VisualizerEditor::patternModulation(const std::vector<PatternLink>& links,
                                          int property, float atMs) const {
    float total = 0.0f;
    for (const PatternLink& link : links) {
        if (link.property != property || link.patternId < 0) continue;
        const auto hit = m_patterns.latest(link.patternId, atMs, link.lane);
        if (!hit.valid) continue;
        // Envolvente finita (forma 1): un golpe suma y se va del todo, no
        // deja una cola que nunca llega a cero.
        total += link.amount * hit.velocity *
                 viz::visualImpulse(static_cast<double>(atMs) - hit.atMs,
                                    link.attackMs, link.decayMs, 1);
    }
    return total;
}

float VisualizerEditor::evaluateEffectProperty(const Effect& effect,
                                                EffectProperty property,
                                                float atMs) const {
    const float base = evaluateEffectPropertyBase(effect, property, atMs);
    float value=base+(effect.patternLinks.empty() ? 0 : patternModulation(effect.patternLinks,static_cast<int>(property),atMs));
    if(!effect.parameterAudio.empty() && continuousEffectProperty(effect.type,property))
        value=modulateParameter(effect.parameterAudio,static_cast<int>(property),value,atMs);
    const bool animatedExtra=static_cast<int>(property)>=14 && (m_curvePreviewRendering ||
        std::any_of(effect.keys.begin(),effect.keys.end(),[&](const auto& k){return k.property==property;}) ||
        std::any_of(effect.patternLinks.begin(),effect.patternLinks.end(),[&](const auto& l){return l.property==static_cast<int>(property);}));
    if(animatedExtra) if(const auto* spec=fxSpecFor(effect.type,property))
        value=std::clamp(std::isfinite(value) ? value : staticEffectProperty(effect,property),spec->min,spec->max);
    return value;
}

float VisualizerEditor::evaluateEffectPropertyBase(const Effect& effect,
                                                    EffectProperty property,
                                                    float atMs) const {
    float preview=0;
    if(curveHoverValue(-1,effect.id,static_cast<int>(property),preview)) return preview;
    std::vector<const EffectKeyframe*> ordered;
    ordered.reserve(effect.keys.size());
    for (const EffectKeyframe& key : effect.keys)
        if (key.property == property) ordered.push_back(&key);
    if (ordered.empty()) return staticEffectProperty(effect, property);
    std::sort(ordered.begin(), ordered.end(),
              [](const EffectKeyframe* a, const EffectKeyframe* b) {
                  return a->atMs < b->atMs;
              });
    if (atMs <= ordered.front()->atMs) return ordered.front()->amount;
    if (atMs >= ordered.back()->atMs) return ordered.back()->amount;
    for (std::size_t index = 0; index + 1 < ordered.size(); ++index) {
        const EffectKeyframe& a = *ordered[index];
        const EffectKeyframe& b = *ordered[index + 1];
        if (atMs < a.atMs || atMs > b.atMs) continue;
        const float amount = easedWithCurve((atMs - a.atMs) /
            std::max(0.001f, b.atMs - a.atMs), a.easing, a.curve);
        return mixFloat(a.amount, b.amount, amount);
    }
    return staticEffectProperty(effect, property);
}

float VisualizerEditor::evaluateEffectAmount(const Effect& effect,
                                              float atMs) const {
    return evaluateEffectProperty(effect, EffectProperty::Amount, atMs);
}

VisualizerEditor::Effect VisualizerEditor::makeEffect(EffectType type,
                                                       float startMs,
                                                       float endMs) {
    // Nace con lo que dice su descriptor y luego se le pone identidad y
    // sitio. Antes esto era un `switch` de 90 lineas al final de la funcion.
    Effect effect = fxOf(type).defaults;
    effect.id = m_nextId++;
    effect.type = type;
    effect.name = effectTypeName(static_cast<int>(type));
    const float documentEnd = static_cast<float>(
        std::max<double>(kMinimumClipMs, m_durationMs));
    effect.startMs = std::clamp(startMs, 0.0f,
        std::max(0.0f, documentEnd - kMinimumClipMs));
    effect.endMs = std::clamp(endMs,
        effect.startMs + kMinimumClipMs, documentEnd);
    return effect;
}

// El catalogo. Es la UNICA lista de efectos: lo que antes contestaban diez
// `switch` -como se llama, con que valores nace, que rango tiene su
// intensidad, que parametros propios ensena, de que color sale en el timeline,
// si la sugerencia musical lo toca- ahora se lee de aqui.
//
// Anadir un efecto es anadir un bloque. Lo que sigue siendo codigo es su
// comportamiento, y `kind` dice de que tipo: Transform mueve el encuadre, Post
// alimenta el shader de pantalla completa, Draw dibuja encima.

const char* VisualizerEditor::effectTypeName(int type) {
    // Del catalogo, no de una lista paralela: una segunda lista de nombres es
    // una lista que se queda vieja.
    return uiText(fxOf(static_cast<EffectType>(type)).name);
}

// El ultimo tipo valido. Cuatro sitios recortaban contra el nombre del
// ultimo efecto
// escrito a mano, asi que anadir un efecto al catalogo NO bastaba: el
// documento lo cargaba recortado al anterior y el efecto no hacia nada, sin
// error ninguno. Ahora lo dice el catalogo.
int VisualizerEditor::fxLastType() {
    return static_cast<int>(fxCatalog().size()) - 1;
}

const std::vector<const char*>& VisualizerEditor::fxCategories() {
    static const std::vector<const char*> order = {
        "Motion", "Distort", "Focus", "Light", "Generators", "Finish"};
    return order;
}

const VisualizerEditor::FxDescriptor& VisualizerEditor::fxOf(EffectType type) {
    const auto& catalog = fxCatalog();
    const std::size_t index = static_cast<std::size_t>(type);
    // Un valor fuera de rango devuelve el primero, que es lo que hacian los
    // `default:` que esto sustituye. Un documento de otra version no puede
    // dejar la ventana sin dibujar.
    return index < catalog.size() ? catalog[index] : catalog.front();
}

bool VisualizerEditor::effectMasterOnly(EffectType type) const {
    if(m_orderedEffects) return type==EffectType::Camera3D;
    return !m_orderedEffects && fxOf(type).masterOnly;
}

void VisualizerEditor::addEffectTo(std::vector<Effect>& effects,
                                   EffectType type, float startMs,
                                   float endMs) {
    for(const auto& layer:m_layers) if(&effects==&layer.effects &&
        (layer.type==LayerType::Audio || layer.audioGroup || layerEditingLocked(layer.id))) {
        m_status=uiText("Choose an unlocked video layer or MASTER for video effects.");return;
    }
    effects.push_back(makeEffect(type, startMs, endMs));
    m_selectedEffectId = effects.back().id;
    markDirty();
}

void VisualizerEditor::addEffectRecipe(int recipe, VisualizerHost& host,
                                       float atMs) {
    (void)host;
    const float start = static_cast<float>(std::clamp(
        snapToSourceGrid(atMs), 0.0,
        std::max(0.0, m_durationMs - kMinimumClipMs)));
    const float beatMs = static_cast<float>(std::max(1.0,
        sourceBeatLengthMs(start)));
    const auto finish = [&](float beats) {
        return std::clamp(start + beatMs * beats,
                          start + kMinimumClipMs,
                          static_cast<float>(m_durationMs));
    };
    const auto amountKey = [](float at, float value, int easing = 3) {
        EffectKeyframe key;
        key.property = EffectProperty::Amount;
        key.atMs = at;
        key.amount = value;
        key.easing = easing;
        return key;
    };

    m_selected = -1;
    m_selectedChannel = -1;
    m_selectedMarker = -1;
    m_masterTimelineExpanded = true;
    switch (recipe) {
        case 0: { // La referencia: empieza cerca/borroso y revela el encuadre.
            const float end = finish(4.0f);
            Effect blur = makeEffect(EffectType::Blur, start, end);
            blur.name = uiText("Reveal · focus");
            blur.beatSync = false;
            blur.audioBand = EffectAudioBand::Off;
            blur.keys = {amountKey(start, 18.0f), amountKey(end, 0.0f)};
            Effect zoom = makeEffect(EffectType::CameraZoom, start, end);
            zoom.name = uiText("Reveal · camera pull back");
            zoom.keys = {amountKey(start, 0.14f), amountKey(end, 0.0f)};
            m_masterEffects.push_back(std::move(blur));
            m_masterEffects.push_back(std::move(zoom));
            m_selectedEffectId = m_masterEffects.back().id;
            m_status = uiText("Soft reveal added to MASTER");
            break;
        }
        case 1: { // Pulso corto, no senoide generica.
            Effect pulse = makeEffect(EffectType::Pulse, start, finish(8.0f));
            pulse.name = uiText("Bass Pulse · subtle");
            m_masterEffects.push_back(std::move(pulse));
            m_selectedEffectId = m_masterEffects.back().id;
            m_status = uiText("Bass pulse added to MASTER");
            break;
        }
        case 2: {
            Effect flash = makeEffect(EffectType::BeatFlash, start, finish(8.0f));
            flash.name = uiText("Beat Flash · subtle");
            m_masterEffects.push_back(std::move(flash));
            m_selectedEffectId = m_masterEffects.back().id;
            m_status = uiText("Beat flash added to MASTER");
            break;
        }
        case 3: { // Textura cinematografica, tres clips que siguen separados.
            const float end = static_cast<float>(m_durationMs);
            Effect grain = makeEffect(EffectType::Grain, start, end);
            Effect grade = makeEffect(EffectType::ColorFilter, start, end);
            Effect vignette = makeEffect(EffectType::Vignette, start, end);
            grain.name = uiText("Film look · grain");
            grade.name = uiText("Film look · warm color");
            vignette.name = uiText("Film look · vignette");
            m_masterEffects.push_back(std::move(grain));
            m_masterEffects.push_back(std::move(grade));
            m_masterEffects.push_back(std::move(vignette));
            m_selectedEffectId = m_masterEffects.back().id;
            m_status = uiText("Film look added to MASTER");
            break;
        }
        case 4: {
            const float end = finish(8.0f);
            Effect shake = makeEffect(EffectType::Shake, start, end);
            shake.name = uiText("Kick accents · shake");
            shake.amount = 3.0f;
            shake.beatSync = true;
            shake.waveform = EffectWaveform::BeatKick;
            shake.audioBand = EffectAudioBand::Bass;
            Effect rgb = makeEffect(EffectType::ChromaticAberration, start, end);
            rgb.name = uiText("Kick accents · RGB split");
            rgb.beatSync = true;
            rgb.waveform = EffectWaveform::BeatKick;
            rgb.audioBand = EffectAudioBand::Bass;
            m_masterEffects.push_back(std::move(shake));
            m_masterEffects.push_back(std::move(rgb));
            m_selectedEffectId = m_masterEffects.back().id;
            m_status = uiText("Kick accents added to MASTER");
            break;
        }
        default:
            return;
    }
    markDirty();
}

float VisualizerEditor::effectAudioLevel(VisualizerHost& host,
                                         EffectAudioBand band,
                                         float atMs) {
    if (band == EffectAudioBand::Off) return 1.0f;
    if (std::abs(m_effectAnalysisAtMs - atMs) > 0.01) {
        m_effectAnalysisAtMs = atMs;
        m_effectAudioLevels = {{0.0f, 0.0f, 0.0f, 0.0f}};
        const std::vector<float> bands = host.spectrumBands
            ? host.spectrumBands(atMs, 24) : std::vector<float>{};
        m_effectAudioHasSignal = !bands.empty();
        if (!bands.empty()) {
            const auto rms = [&](std::size_t begin, std::size_t end) {
                begin = std::min(begin, bands.size());
                end = std::min(end, bands.size());
                if (begin >= end) return 0.0f;
                double sum = 0.0;
                for (std::size_t i = begin; i < end; ++i)
                    sum += static_cast<double>(bands[i]) * bands[i];
                return static_cast<float>(std::sqrt(sum / (end - begin)));
            };
            m_effectAudioLevels[0] = rms(0, bands.size());
            m_effectAudioLevels[1] = rms(0, 7);
            m_effectAudioLevels[2] = rms(7, 16);
            m_effectAudioLevels[3] = rms(16, bands.size());
        }
    }
    const int index = std::clamp(static_cast<int>(band) - 1, 0, 3);
    return m_effectAudioLevels[static_cast<std::size_t>(index)];
}

float VisualizerEditor::effectAudioDrive(VisualizerHost& host,
                                         const Effect& effect,
                                         float atMs) {
    if (effect.audioBand == EffectAudioBand::Off) return 1.0f;
    const float level = effectAudioLevel(host, effect.audioBand, atMs);
    // SIN audio no hay reaccion al audio: neutro. Antes esto devolvia cero -no
    // hay banda, luego no hay nivel, luego no hay efecto- y el resultado era
    // que media lista de efectos parecia no hacer nada mientras no hubiera una
    // cancion cargada. Un efecto que no se ve es un efecto roto, aunque el
    // motivo sea razonable.
    if (!m_effectAudioHasSignal) return 1.0f;
    const float threshold = std::clamp(evaluateEffectProperty(effect,EffectProperty::AudioThreshold,atMs), 0.0f, 0.95f);
    const float above = std::clamp(
        (level - threshold) / std::max(0.05f, 1.0f - threshold), 0.0f, 1.0f);
    // Y el audio decide CUANTO, no SI, igual que en el impulso: el suelo
    // `1 - peso` es lo que evita que un pasaje flojo apague el efecto entero.
    const float weight = std::clamp(evaluateEffectProperty(effect,EffectProperty::AudioWeight,atMs), 0.0f, 1.0f);
    return std::clamp((1.0f - weight) +
                          weight * above * std::max(0.0f, evaluateEffectProperty(effect,EffectProperty::AudioGain,atMs)),
                      0.0f, 2.0f);
}

float VisualizerEditor::effectRhythmDrive(const Effect& effect,
                                          float atMs) const {
    if (!effect.beatSync) return 1.0f;
    const double cycle = std::max(0.0625f, effect.beatsPerCycle);
    double position = (sourceBeatAtMs(atMs) + effect.phaseBeats) / cycle;
    position -= std::floor(position);
    const float phase = static_cast<float>(position);
    switch (effect.waveform) {
        case EffectWaveform::BeatKick: return std::pow(1.0f - phase, 3.4f);
        case EffectWaveform::Triangle:
            return 1.0f - 2.0f * std::min(phase, 1.0f - phase);
        case EffectWaveform::Square: return phase < 0.22f ? 1.0f : 0.0f;
        case EffectWaveform::Sine:
            return 0.5f + 0.5f * std::cos(phase * 6.2831853f);
    }
    return 1.0f;
}

// Cuanto hace del ultimo disparo, en milisegundos. Con el compas, el disparo
// es el comienzo de cada ciclo; sin el, el periodo sale de la velocidad en Hz.
// Todo esto se calcula a partir del instante que se pide y no de un estado que
// avanza, porque exportar y arrastrar el cabezal piden fotogramas en cualquier
// orden: una envolvente con memoria daria un resultado distinto segun por donde
// hubieras pasado antes.

bool VisualizerEditor::effectPropertyDiamond(Effect& effect,
                                              EffectProperty property,
                                              float atMs) {
    ImGui::PushID(static_cast<int>(property));
    int keyAt = -1;
    bool animated = false;
    for (int index = 0; index < static_cast<int>(effect.keys.size()); ++index) {
        const EffectKeyframe& key = effect.keys[static_cast<std::size_t>(index)];
        if (key.property != property) continue;
        animated = true;
        if (std::abs(key.atMs - atMs) <= 0.5f) keyAt = index;
    }
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const ImVec2 size(18.0f, 18.0f);
    if (ImGui::InvisibleButton("##effect-property-key", size)) {
        prepareEffectPropertyAnimation(effect,property);
        m_effectKeyframeProperty = static_cast<int>(property);
        if (keyAt >= 0) {
            const float keep = effect.keys[static_cast<std::size_t>(keyAt)].amount;
            effect.keys.erase(effect.keys.begin() + keyAt);
            bool any = false;
            for (const EffectKeyframe& key : effect.keys)
                if (key.property == property) { any = true; break; }
            if (!any) setStaticEffectProperty(effect, property, keep);
            keyAt = -1;
        } else {
            EffectKeyframe key;
            key.property = property;
            key.atMs = atMs;
            key.amount = evaluateEffectPropertyBase(effect, property, atMs);
            effect.keys.push_back(key);
            std::sort(effect.keys.begin(), effect.keys.end(),
                [](const EffectKeyframe& a, const EffectKeyframe& b) {
                    if (a.atMs != b.atMs) return a.atMs < b.atMs;
                    return static_cast<int>(a.property) <
                           static_cast<int>(b.property);
                });
            keyAt = 0;
        }
        animated = std::any_of(effect.keys.begin(),effect.keys.end(),[&](const auto& key){return key.property==property;});
        markDirty();
    }
    ImDrawList* draw = ImGui::GetWindowDrawList();
    drawAnimationState(draw,at,animated,keyAt>=0);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", keyAt >= 0
            ? uiText("Remove this property key here")
            : uiText("Add a key for this property here"));
    if(continuousEffectProperty(effect.type,property) && ImGui::BeginPopupContextItem("##property-curves")) {
        if(ImGui::MenuItem(uiText("Edit property curve"))) openEffectCurveDialog(property);
        ImGui::EndPopup();
    }
    ImGui::PopID();
    return keyAt >= 0;
}

bool VisualizerEditor::effectPropertyDrag(Effect& effect,
                                           EffectProperty property,
                                           const char* label, float atMs,
                                           float dragSpeed, float minimum,
                                           float maximum,
                                           const char* format) {
    ImGui::PushID(static_cast<int>(property));
    const bool hadKey = effectPropertyDiamond(effect, property, atMs);
    ImGui::SameLine();
    float value = evaluateEffectPropertyBase(effect, property, atMs);
    bool changed = false;
    const bool freeRotation=(effect.type==EffectType::CameraZoom && property==paramProperty(2)) ||
        (effect.type==EffectType::Pulse && property==paramProperty(10));
    const bool edited=freeRotation ? ImGui::InputFloat(label,&value,1.f,15.f,format) :
        ImGui::DragFloat(label, &value, dragSpeed, minimum, maximum, format);
    if (edited && std::isfinite(value)) {
        setEffectPropertyAt(effect,property,atMs,value);
        changed = true;
    }
    (void)hadKey;
    ImGui::PopID();
    return changed;
}

void VisualizerEditor::setEffectPropertyAt(Effect& effect,EffectProperty property,float atMs,float value) {
    prepareEffectPropertyAnimation(effect,property);
    int keyAt=-1; bool animated=false;
    for (int i=0;i<static_cast<int>(effect.keys.size());++i) {
        const auto& key=effect.keys[i];
        if (key.property!=property) continue;
        animated=true;
        if (std::abs(key.atMs-atMs)<=.5f) keyAt=i;
    }
    if (!animated) setStaticEffectProperty(effect,property,value);
    else if (keyAt>=0) effect.keys[keyAt].amount=value;
    else {
        EffectKeyframe key; key.property=property; key.atMs=atMs; key.amount=value;
        effect.keys.push_back(key);
        std::sort(effect.keys.begin(),effect.keys.end(),[](const EffectKeyframe& a,const EffectKeyframe& b) {
            return a.atMs!=b.atMs ? a.atMs<b.atMs : static_cast<int>(a.property)<static_cast<int>(b.property);
        });
    }
    m_effectKeyframeProperty=static_cast<int>(property); markDirty();
}

void VisualizerEditor::drawEffectStack(VisualizerHost& host,
                                       std::vector<Effect>& effects,
                                       float rangeStartMs, float rangeEndMs,
                                       bool master) {
    const float atMs = static_cast<float>(host.positionMs ? host.positionMs() : 0.0);
    bool requestedOrder=m_orderedEffects;
    if(ImGui::Checkbox("Pila secuencial (todo el documento)",&requestedOrder)) {
        if(requestedOrder) ImGui::OpenPopup("Adoptar pila secuencial");
        else if(std::any_of(m_layers.begin(),m_layers.end(),[](const auto& l){return l.type==LayerType::Group;}))
            m_status=uiText("Groups require the sequential rendering system");
        else {m_orderedEffects=false;markDirty();}
    }
    centerNextModal();
    if(ImGui::BeginPopupModal("Adoptar pila secuencial",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Cada efecto procesa el resultado anterior. Puede cambiar\nla apariencia de proyectos antiguos, especialmente Glow,\ntransformaciones y feedback. Puedes deshacer el cambio.");
        if(ImGui::Button("Usar nuevo orden")) {m_orderedEffects=true;markDirty();ImGui::CloseCurrentPopup();}
        ImGui::SameLine();if(ImGui::Button("Cancelar")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::TextWrapped("%s",uiText(m_orderedEffects ? "Arriba -> abajo: primero -> ultimo. Arrastra para reordenar."
        : "Compatibilidad: filtros clasicos agrupados. Activa la pila secuencial para un orden real."));
    const auto addEffect = [&](EffectType type) {
        if (!master && effectMasterOnly(type)) return;
        addEffectTo(effects, type, rangeStartMs, rangeEndMs);
    };

    ImGui::TextDisabled("%s", master
        ? uiText("Master effects process every visible track.")
        : uiText("Clip effects process only this layer."));
    // EL CATALOGO VA AL FINAL Y PLEGADO. Estaba encima de la lista y de los
    // parametros: seis categorias de botones que empujaban las propiedades
    // del efecto elegido fuera de la vista, y parecia que elegir un efecto
    // no ensenaba nada. Se abre solo cuando la pila esta vacia.
    // Del catalogo y agrupados. Antes eran siete botones escritos a mano en
    // una fila: los otros ocho no estaban, asi que a la pila de MASTER no se
    // le podian anadir sus propios efectos de pantalla completa.
    const auto drawCatalog = [&]() {
        if(ImGui::Button(uiText("Browse effects..."),ImVec2(-1,0))) requestEffectBrowser(master);
    };
    // Sin efecto elegido en esta pila, se elige el primero: abrir la pestana
    // FX de una capa con efectos y no ver nada era lo que pasaba.
    if (!effects.empty() && effectIndexById(effects, m_selectedEffectId) < 0 &&
        (m_selectedEffectId < 0 || !selectedEffect()))
        m_selectedEffectId = effects.front().id;

    int moveFrom = -1, moveDirection = 0, deleteEffect = -1;
    int droppedFrom=-1,droppedTo=-1;
    int copyEffect = -1, cutEffect = -1, duplicateEffect = -1, strandedToMaster = -1;
    bool pasteEffect = false;
    for (int index = 0; index < static_cast<int>(effects.size()); ++index) {
        Effect& effect = effects[static_cast<std::size_t>(index)];
        const int last = static_cast<int>(effects.size()) - 1;
        ImGui::PushID(effect.id);
        if (ImGui::Checkbox("##enabled", &effect.enabled)) markDirty();
        ImGui::SameLine();
        ImGui::BeginDisabled(index == 0);
        if (ImGui::SmallButton("^")) { moveFrom = index; moveDirection = -1; }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(index == last);
        if (ImGui::SmallButton("v")) { moveFrom = index; moveDirection = 1; }
        ImGui::EndDisabled();
        ImGui::SameLine();
        // Un efecto de MASTER metido en una capa NO hace nada: lee el
        // fotograma ya compuesto, y una capa no lo tiene. Antes se quedaba en
        // la lista, apagado en silencio, y parecia que el efecto estaba roto.
        const bool stranded = !master && effectMasterOnly(effect.type);
        const std::string label = std::to_string(index + 1) + ". " + effect.name +
                                  (stranded ? "   !" : "");
        if (stranded)
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, .78f, .30f, 1.0f));
        if (ImGui::Selectable(label.c_str(), m_selectedEffectId == effect.id))
            m_selectedEffectId = effect.id;
        if (stranded) ImGui::PopStyleColor();
        if(ImGui::BeginDragDropSource()) {
            const int payload[2]={master ? -1 : m_layers[m_selected].id,effect.id};
            ImGui::SetDragDropPayload("FML_EFFECT_ORDER",payload,sizeof payload);
            ImGui::TextUnformatted(effect.name.c_str()); ImGui::EndDragDropSource();
        }
        if(ImGui::BeginDragDropTarget()) {
            if(const auto* payload=ImGui::AcceptDragDropPayload("FML_EFFECT_ORDER")) {
                if(payload->DataSize==sizeof(int)*2) {
                    const auto* values=static_cast<const int*>(payload->Data);
                    if(values[0]==(master ? -1 : m_layers[m_selected].id)) {
                        droppedFrom=effectIndexById(effects,values[1]);droppedTo=index;
                    }
                }
            }
            ImGui::EndDragDropTarget();
        }
        if (stranded && ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "This effect reads the composed frame, so in a layer it does "
                "nothing. Its menu moves it to MASTER."));
        if (ImGui::BeginPopupContextItem("##effect-menu")) {
            m_selectedEffectId = effect.id;
            if (ImGui::MenuItem(uiText("Enabled"), nullptr, effect.enabled)) {
                effect.enabled = !effect.enabled;
                markDirty();
            }
            if (ImGui::MenuItem(uiText("Raise priority"), nullptr, false, index > 0)) {
                moveFrom = index; moveDirection = -1;
            }
            if (ImGui::MenuItem(uiText("Lower priority"), nullptr, false, index < last)) {
                moveFrom = index; moveDirection = 1;
            }
            ImGui::Separator();
            if (ImGui::MenuItem(master ? uiText("Span the whole document")
                                       : uiText("Match the layer clip"))) {
                effect.startMs = rangeStartMs;
                effect.endMs = rangeEndMs;
                markDirty();
            }
            if (stranded && ImGui::MenuItem(uiText("Move it to MASTER")))
                strandedToMaster = index;
            ImGui::Separator();
            if (ImGui::MenuItem(uiText("Cut"), "Ctrl+X")) cutEffect = index;
            if (ImGui::MenuItem(uiText("Copy"), "Ctrl+C")) copyEffect = index;
            if (ImGui::MenuItem(uiText("Paste at playhead"), "Ctrl+V", false,
                                m_hasClipboardEffect)) pasteEffect = true;
            if (ImGui::MenuItem(uiText("Duplicate"), "Ctrl+D"))
                duplicateEffect = index;
            if (ImGui::MenuItem(uiText("Delete"))) deleteEffect = index;
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }
    if(droppedFrom>=0 && droppedTo>=0 && droppedFrom!=droppedTo) {
        auto moved=std::move(effects[droppedFrom]);effects.erase(effects.begin()+droppedFrom);
        effects.insert(effects.begin()+droppedTo,std::move(moved));markDirty();
    }
    if (moveFrom >= 0) {
        const int target = moveFrom + moveDirection;
        if (target >= 0 && target < static_cast<int>(effects.size())) {
            std::swap(effects[static_cast<std::size_t>(moveFrom)],
                      effects[static_cast<std::size_t>(target)]);
            markDirty();
        }
    }
    if (strandedToMaster >= 0 &&
        strandedToMaster < static_cast<int>(effects.size())) {
        // Se va entero, con sus claves y su tramo: es el mismo efecto, movido
        // al unico sitio donde puede hacer algo.
        m_masterEffects.push_back(effects[static_cast<std::size_t>(strandedToMaster)]);
        effects.erase(effects.begin() + strandedToMaster);
        m_selectedEffectId = -1;
        m_status = uiText("Effect moved to MASTER");
        markDirty();
    }
    if (deleteEffect >= 0 && deleteEffect < static_cast<int>(effects.size())) {
        effects.erase(effects.begin() + deleteEffect);
        m_selectedEffectId = -1;
        markDirty();
    }
    // Ojo: `effects` es la pila que el panel esta dibujando, que no tiene por
    // que ser la de la seleccion. Por eso se resuelve contra ELLA y no con
    // `selectedEffect()`.
    if (copyEffect >= 0) {
        m_selectedEffectId = effects[static_cast<std::size_t>(copyEffect)].id;
        copySelectedEffect();
    }
    if (cutEffect >= 0) {
        m_selectedEffectId = effects[static_cast<std::size_t>(cutEffect)].id;
        copySelectedEffect();
        deleteSelectedEffect();
        return;
    }
    if (duplicateEffect >= 0) {
        m_selectedEffectId = effects[static_cast<std::size_t>(duplicateEffect)].id;
        duplicateSelectedEffect();
        return;
    }
    if (pasteEffect) {
        pasteEffectAt(atMs);
        return;
    }
    const int selectedAt = effectIndexById(effects, m_selectedEffectId);
    if (selectedAt < 0) {
        if (!effects.empty()) ImGui::TextDisabled("%s", uiText("Click an effect in the list to see its properties."));
        drawCatalog();
        return;
    }
    drawEffectEditor(host, effects, selectedAt, master);
    ImGui::Spacing();
    drawCatalog();
}

// Los parametros de UN efecto, al detalle: nombre, intensidad con su medidor
// en vivo, parametros propios, acabado, impulso, ritmo y audio, vinculos,
// tramo y curva. Lo llama la pila del inspector y la ventana del mezclador;
// los dos ensenan lo mismo porque son la misma funcion.
void VisualizerEditor::drawEffectEditor(VisualizerHost& host, std::vector<Effect>& effects,
                                        int index, bool master) {
    if (index < 0 || index >= static_cast<int>(effects.size())) return;
    const float atMs = static_cast<float>(host.positionMs ? host.positionMs() : 0.0);
    Effect& effect = effects[static_cast<std::size_t>(index)];
    ImGui::SeparatorText(uiText("Effect properties"));
    drawParameterAudio(effect.parameterAudio,nullptr,&effect);
    if(ImGui::Button(uiText("Curves / animate properties")))
        openEffectCurveDialog(static_cast<EffectProperty>(m_effectKeyframeProperty));
    std::string effectName = inputBuffer(effect.name, 256);
    if (ImGui::InputText(uiText("Effect name"), effectName.data(), effectName.size())) {
        effect.name.assign(effectName.c_str());
        markDirty();
    }

    // Etiqueta, rango, paso y formato salen del descriptor.
    const FxParamSpec& amountSpec = fxOf(effect.type).amount;
    const char* amountLabel = uiText(amountSpec.label);
    const float amountMin = amountSpec.min, amountMax = amountSpec.max;
    const float amountStep = amountSpec.step;
    const char* amountFormat = amountSpec.format;
    effectPropertyDrag(effect, EffectProperty::Amount, amountLabel, atMs,
                       amountStep, amountMin, amountMax, amountFormat);
    // EN VIVO. Lo que el efecto esta haciendo AHORA, con compas, audio y
    // patterns puestos: el control de arriba ensena el valor base y por eso
    // no se mueve al sonar; esto si.
    {
        const float live = drivenEffectAmount(host, effect, atMs);
        const float span = std::max(0.0001f, amountMax - amountMin);
        char liveText[64];
        std::snprintf(liveText, sizeof liveText, "%s %.3g", uiText("live"), live);
        ImGui::ProgressBar(std::clamp((live - amountMin) / span, 0.0f, 1.0f), ImVec2(-1.0f, 5.0f), "");
        ImGui::SameLine(0.0f, 0.0f);
        ImGui::TextDisabled(" %s", liveText);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText("The intensity at the playhead after beat sync, audio and patterns. Press play to see it move."));
    }

    // Parametros propios, cada uno con su propia pista de claves. La barra del
    // efecto sigue siendo una sola pieza, pero su interior ya no es un unico
    // numero generico.
    const FxDescriptor& fx = fxOf(effect.type);
    const int creativeIndex=creativeIndexFor(effect.type);
    const fx::CreativeSpec* creativeSpec=creativeIndex>=0 && creativeIndex<static_cast<int>(fx::creativeCatalog().size())
        ? &fx::creativeCatalog()[creativeIndex] : nullptr;
    if (fx.detail) ImGui::TextWrapped("%s",uiText(fx.detail));
    drawBloomMode(effect);
    if(static_cast<int>(effect.type)<19) {
        if(ImGui::Checkbox("Refined look (optional)",&effect.refined)) {
            if(effect.refined) for(int i=6;i<kMaxEffectParams;++i) {
                if(std::none_of(effect.keys.begin(),effect.keys.end(),[&](const auto& k){return k.property==paramProperty(i);})) effect.params[i]=fx.defaults.params[i];
            }
            markDirty();
        }
        ImGui::TextWrapped("%s",uiText(effect.refined ? "Refined: smooth hits, clip fades and extra image controls." : "Compatibility: keeps the saved classic look. Enable refinement explicitly to change it."));
        if(effect.refined && ImGui::TreeNodeEx("Mix, fades and finish",ImGuiTreeNodeFlags_DefaultOpen)) {
            for(int i=6;i<kMaxEffectParams;++i) {const auto& p=fx.extra[i];if(p.label) effectPropertyDrag(effect,p.property,uiText(p.label),atMs,p.step,p.min,p.max,p.format);}
            ImGui::TreePop();
        }
    }
    const bool lightFilter=effect.type==EffectType::Blur || effect.type==EffectType::Glow;
    bool softLight=lightFilter && evaluateEffectPropertyBase(effect,paramProperty(5),atMs)>=.5f;
    if(lightFilter) {
        effectPropertyDiamond(effect,paramProperty(5),atMs); ImGui::SameLine();
        int mode=softLight ? 1 : 0;
        const char* modes[]={"Clasico (compatibilidad)","Suave / GPU"};
        if(ImGui::Combo("Calidad",&mode,modes,2)) {
            if(mode==1 && !softLight) {
                const auto hasKey=[&](int slot){return std::any_of(effect.keys.begin(),effect.keys.end(),[&](const auto& key){return key.property==paramProperty(slot);});};
                if(effect.type==EffectType::Blur && effect.params[2]==0 && !hasKey(2)) effect.params[2]=1;
                if(effect.type==EffectType::Glow) {
                    bool unused=true; for(int i=0;i<5;++i) unused&=effect.params[i]==0 && !hasKey(i);
                    if(unused) for(int i=0;i<5;++i) effect.params[i]=fx.defaults.params[i];
                }
            }
            setEffectPropertyAt(effect,paramProperty(5),atMs,static_cast<float>(mode)); softLight=mode==1;
        }
        if(!softLight) ImGui::TextWrapped("Se conserva el resultado anterior. Activa Suave para usar el filtro de imagen y sus controles nuevos.");
    }
    drawFrameEffectControls(effect,atMs);
    const auto lightMainParam=[&](int slot){return effect.type==EffectType::Blur ? slot==2 : slot==0 || slot==4;};
    if (effect.type==EffectType::Pulse) {
        effectPropertyDiamond(effect,paramProperty(2),atMs); ImGui::SameLine();
        int response=static_cast<int>(std::round(evaluateEffectPropertyBase(effect,paramProperty(2),atMs)));
        // Los elementos de un Combo no pasan por la traduccion de la
        // etiqueta: se traducen uno a uno.
        const char* responses[]={uiText("Clasico (compatibilidad)"),uiText("Suave"),uiText("Resorte")};
        if (ImGui::Combo("Respuesta",&response,responses,3)) setEffectPropertyAt(effect,paramProperty(2),atMs,static_cast<float>(response));
    }
    for (const FxParamSpec& spec : fx.extra) {
        if (spec.label == nullptr || paramIndexOf(spec.property)>=6) continue;
        if(effect.type==EffectType::Mirror && (paramIndexOf(spec.property)==0 || paramIndexOf(spec.property)==2 ||
            (paramIndexOf(spec.property)==1 && effect.refined && evaluateEffectPropertyBase(effect,paramProperty(2),atMs)>.5f))) continue;
        if(effect.type==EffectType::BlackBars && paramIndexOf(spec.property)==0) continue;
        if(effect.type==EffectType::Bloom && !effect.bloomMultipass && paramIndexOf(spec.property)>=4) continue;
        if(lightFilter && (spec.property==paramProperty(5) ||
            (!softLight && (effect.type==EffectType::Glow || paramIndexOf(spec.property)>1)) ||
            (softLight && !m_advancedView && !lightMainParam(paramIndexOf(spec.property))))) continue;
        if (effect.type==EffectType::Pulse && (spec.property==paramProperty(2) || !m_advancedView)) continue;
        if (!m_advancedView && creativeSpec && !creativeSpec->params[paramIndexOf(spec.property)].basic) continue;
        effectPropertyDrag(effect, spec.property, uiText(spec.label), atMs,
                           spec.step, spec.min, spec.max, spec.format);
    }
    if (!m_advancedView && effect.type==EffectType::Pulse && ImGui::TreeNode("Centro y respuesta detallada")) {
        for (const auto& spec:fx.extra) if (spec.label && paramIndexOf(spec.property)<6 && spec.property!=paramProperty(2))
            effectPropertyDrag(effect,spec.property,uiText(spec.label),atMs,spec.step,spec.min,spec.max,spec.format);
        ImGui::TreePop();
    }
    if (!m_advancedView && creativeSpec && ImGui::TreeNode("Ajustes del filtro")) {
        for (int i=0;i<6;++i) {
            const auto& p=creativeSpec->params[i];
            if(effect.type==EffectType::Bloom && !effect.bloomMultipass && i>=4) continue;
            if (p.name && !p.basic) effectPropertyDrag(effect,paramProperty(i),uiText(p.name),atMs,p.step,p.min,p.max,p.format);
        }
        ImGui::TreePop();
    }
    if(lightFilter && softLight && !m_advancedView && ImGui::TreeNode("Forma / luz detallada")) {
        for(const auto& spec:fx.extra) if(spec.label && paramIndexOf(spec.property)<6 && spec.property!=paramProperty(5) && !lightMainParam(paramIndexOf(spec.property)))
            effectPropertyDrag(effect,spec.property,uiText(spec.label),atMs,spec.step,spec.min,spec.max,spec.format);
        ImGui::TreePop();
    }
    if (fx.colorLabel != nullptr && (!lightFilter || softLight)) drawEffectColorControls(effect,atMs);
    if(effect.type==EffectType::BeatParticles) drawParticleControls(effect,atMs);

    const bool freeSpeed = fx.freeSpeed;
    if (freeSpeed && !effect.beatSync)
        effectPropertyDrag(effect, EffectProperty::Speed, uiText("Speed"), atMs,
                           0.05f, 0.0f, 60.0f, "%.2f Hz");

    // El impulso se ajusta en tiempo, no en fracciones de compas: es lo que
    // hace que el mismo golpe suene igual a 90 y a 180 BPM.
    if (effect.type == EffectType::Pulse || effect.patternId >= 0 || effect.triggerLaneId>=0 || effect.refined) {
        ImGui::SeparatorText(uiText("Impulse"));
        effectPropertyDrag(effect,EffectProperty::Attack,uiText("Attack"),atMs,1,1,2000,"%.0f ms");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "How long it takes to reach full size. Short is a hit; long is "
                "a swell."));
        effectPropertyDrag(effect,EffectProperty::Decay,uiText("Decay"),atMs,1,1,10000,"%.0f ms");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "How long it takes to fade back. In milliseconds, so the punch "
                "stays the same when the tempo changes."));
        effectPropertyDrag(effect,EffectProperty::AudioWeight,uiText("Audio drives size"),atMs,.01f,0,1,"%.2f");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "The band decides HOW BIG each hit is, not whether there is "
                "one. At 0 every hit is the same size; at 1 a quiet bar barely "
                "moves."));
        const struct ImpulsePreset {
            const char* name; float attack; float decay; float weight;
        } presets[] = {
            {"Kick", 10.0f, 180.0f, 0.6f},
            {"Heartbeat", 40.0f, 520.0f, 0.35f},
            {"Breathe", 180.0f, 900.0f, 0.2f},
        };
        for (int preset = 0; preset < 3; ++preset) {
            if (preset > 0) ImGui::SameLine();
            if (ImGui::SmallButton(uiText(presets[preset].name))) {
                setEffectPropertyAt(effect,EffectProperty::Attack,atMs,presets[preset].attack);
                setEffectPropertyAt(effect,EffectProperty::Decay,atMs,presets[preset].decay);
                setEffectPropertyAt(effect,EffectProperty::AudioWeight,atMs,presets[preset].weight);
                markDirty();
            }
        }
    }

    ImGui::SeparatorText(uiText("Rhythm and audio"));
    if (m_advancedView) {
        const auto* pattern = m_patterns.pattern(effect.patternId);
        if (ImGui::BeginCombo("Pattern##fx-pattern", pattern ? pattern->name.c_str() :
                effect.patternId >= 0 ? "Pattern ausente (sin disparos)" : "Sin pattern")) {
            if (ImGui::Selectable("Sin pattern", effect.patternId < 0)) { effect.patternId=-1; markDirty(); }
            for (const auto& p : m_patterns.patterns) {
                ImGui::PushID(p.id);
                if (ImGui::Selectable(p.name.c_str(),effect.patternId == p.id)) { effect.patternId=p.id; effect.patternLane=-1; markDirty(); }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        if (pattern) ImGui::TextWrapped("Las instancias de este pattern disparan el efecto. Ataque y caida son propios del efecto; velocity controla la intensidad.");
        pattern=m_patterns.pattern(effect.patternId);
        if (pattern) {
            // Un pattern sin instancia en la playlist no dispara nunca, y eso
            // parecia «no se actualiza». Se dice y se arregla con un boton.
            const bool placed=std::any_of(m_patterns.clips.begin(),m_patterns.clips.end(),
                [&](const viz::PatternClip& c){return c.patternId==pattern->id;});
            if (!placed) {
                ImGui::TextColored(ImVec4(1.0f,0.72f,0.3f,1.0f),"%s",uiText("This pattern is not on any playlist track: it never fires."));
                if (ImGui::SmallButton(uiText("Place it on a track from 0 s"))) placePatternOnTrack(pattern->id,m_selectedPatternTrack,0.0);
            }
        }
        if (pattern && ImGui::BeginCombo("Fila del pattern",effect.patternLane>=0 && effect.patternLane<static_cast<int>(pattern->lanes.size()) ? pattern->lanes[effect.patternLane].c_str() : uiText("All rows"))) {
            if (ImGui::Selectable(uiText("All rows"),effect.patternLane<0)) { effect.patternLane=-1; markDirty(); }
            for (int lane=0;lane<static_cast<int>(pattern->lanes.size());++lane) {
                ImGui::PushID(lane);
                if (ImGui::Selectable(pattern->lanes[lane].c_str(),effect.patternLane==lane)) { effect.patternLane=lane; markDirty(); }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
    } else if (effect.patternId >= 0) {
        ImGui::TextWrapped("Este efecto usa un pattern del modo avanzado. Sigue activo en modo basico.");
    }
    drawPatternLinks(effect.patternLinks, nullptr, &effect);
    ImGui::BeginDisabled(effect.patternId >= 0);
    // De donde salen los golpes. Va ANTES de «seguir el compas» porque manda
    // sobre el: si hay carril, el compas deja de decidir cuando.
    if (m_advancedView) {
        const TriggerLane* bound = triggerLaneById(effect.triggerLaneId);
        const std::string preview = bound ? bound->name
                                          : std::string(uiText("Song beat"));
        if (ImGui::BeginCombo(uiText("Fires on"), preview.c_str())) {
            if (ImGui::Selectable(uiText("Song beat"), bound == nullptr)) {
                effect.triggerLaneId = -1;
                markDirty();
            }
            for (const TriggerLane& lane : m_triggerLanes) {
                char label[128];
                std::snprintf(label, sizeof label, "%s  (%d)",
                              lane.name.c_str(),
                              static_cast<int>(lane.atMs.size()));
                if (ImGui::Selectable(label, bound && bound->id == lane.id)) {
                    effect.triggerLaneId = lane.id;
                    markDirty();
                }
            }
            // Y aqui esta la diferencia con programar el patron a mano: la
            // cancion ya lo trae.
            ImGui::Separator();
            ImGui::TextDisabled("%s", uiText("From this chart"));
            for (const VisualizerStrumLine& strum : m_strumLines) {
                char label[128];
                std::snprintf(label, sizeof label, "%s %d%s%s",
                              uiText("Notes of strumline"), strum.index,
                              strum.position.empty() ? "" : "  -  ",
                              strum.position.c_str());
                if (ImGui::Selectable(label)) {
                    const int id = addTriggerLaneFromStrum(strum.index);
                    if (id >= 0) effect.triggerLaneId = id;
                }
            }
            if (ImGui::Selectable(uiText("Chart events"))) {
                const int id = addTriggerLaneFromEvents();
                if (id >= 0) effect.triggerLaneId = id;
            }
            if (m_strumLines.empty() && m_eventMarkers.empty())
                ImGui::TextDisabled("%s", uiText("No song source loaded"));
            ImGui::EndCombo();
        }
        if (bound) {
            ImGui::SameLine();
            if (ImGui::SmallButton(uiText("Forget lane")))
                removeTriggerLane(bound->id);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", uiText(
                    "Removes the lane and unties every effect using it."));
        }
    }
    ImGui::EndDisabled();
    if (ImGui::Checkbox(uiText("Sync to song beats"), &effect.beatSync))
        markDirty();
    if (effect.beatSync) {
        if (ImGui::DragFloat(uiText("Beats per cycle"), &effect.beatsPerCycle,
                             0.0625f, 0.0625f, 16.0f, "%.3f beats"))
            markDirty();
        if (ImGui::DragFloat(uiText("Beat phase"), &effect.phaseBeats,
                             0.01f, -16.0f, 16.0f, "%+.2f beats"))
            markDirty();
        if (effect.type == EffectType::Pulse)
            ImGui::TextDisabled("%s", uiText(
                "The impulse uses its own attack and decay; the beat only "
                "triggers it."));
        const char* waves[] = {uiText("Smooth wave"), uiText("Kick impulse"),
                               uiText("Triangle"), uiText("Short gate")};
        int waveform = static_cast<int>(effect.waveform);
        if (ImGui::Combo(uiText("Beat shape"), &waveform, waves, 4)) {
            effect.waveform = static_cast<EffectWaveform>(
                std::clamp(waveform, 0, 3));
            markDirty();
        }
    }
    const char* bands[] = {uiText("Off"), uiText("Whole mix"), uiText("Bass"),
                           uiText("Mids"), uiText("Treble")};
    int band = static_cast<int>(effect.audioBand);
    if (ImGui::Combo(uiText("Audio reaction"), &band, bands, 5)) {
        effect.audioBand = static_cast<EffectAudioBand>(std::clamp(band, 0, 4));
        markDirty();
    }
    if (effect.audioBand != EffectAudioBand::Off) {
        effectPropertyDrag(effect,EffectProperty::AudioThreshold,uiText("Detection threshold"),atMs,.005f,0,.95f,"%.3f");
        effectPropertyDrag(effect,EffectProperty::AudioGain,uiText("Audio gain"),atMs,.01f,0,8,"%.2fx");
    }

    const double beatMs = sourceBeatLengthMs(atMs);
    const float localBpm = beatMs > 0.0
        ? static_cast<float>(60000.0 / beatMs) : 100.0f;
    const float fullEnergy = effectAudioLevel(host, EffectAudioBand::Full, atMs);
    const float bassEnergy = effectAudioLevel(host, EffectAudioBand::Bass, atMs);
    const float mood = std::clamp((localBpm - 70.0f) / 130.0f, 0.0f, 1.0f) * 0.55f +
                       std::clamp(fullEnergy, 0.0f, 1.0f) * 0.45f;
    const int suggestion = mood < 0.36f ? 0 : mood < 0.68f ? 1 : 2;
    const char* suggestionName[] = {uiText("soft"), uiText("balanced"),
                                     uiText("energetic")};
    ImGui::TextDisabled("%.1f BPM  |  %s %.0f%%  |  %s: %s",
        localBpm, uiText("bass"), bassEnergy * 100.0f,
        uiText("suggestion"), suggestionName[suggestion]);
    if (ImGui::Button(uiText("Apply music suggestion"))) {
        effect.beatSync = true;
        effect.waveform = EffectWaveform::BeatKick;
        effect.beatsPerCycle = suggestion == 0 ? 2.0f : suggestion == 1 ? 1.0f : 0.5f;
        setEffectPropertyAt(effect,EffectProperty::AudioThreshold,atMs,suggestion == 0 ? 0.04f : suggestion == 1 ? 0.09f : 0.14f);
        setEffectPropertyAt(effect,EffectProperty::AudioGain,atMs,suggestion == 0 ? 0.9f : suggestion == 1 ? 1.25f : 1.6f);
        effect.audioBand = fxOf(effect.type).suggestFullBand
            ? EffectAudioBand::Full : EffectAudioBand::Bass;
        const float strengths[3] = {0.65f, 1.0f, 1.45f};
        // Los que la sugerencia no toca declaran base 0 y se quedan como
        // estaban, que es lo que hacia el `default: break;`.
        const float base = fxOf(effect.type).suggestBase;
        if (base > 0.0f) effect.amount = base * strengths[suggestion];
        m_status = std::string(uiText("Music suggestion applied")) + ": " +
                   suggestionName[suggestion];
        markDirty();
    }

    float range[2] = {effect.startMs / 1000.0f, effect.endMs / 1000.0f};
    if (ImGui::DragFloat2(uiText("Effect in / out"), range, 0.01f, 0.0f,
                          static_cast<float>(m_durationMs / 1000.0), "%.3f s")) {
        // Por el mismo camino que el arrastre: teclear una entrada mas alla
        // del final tiene que PARARLA, no llevarse el final por delante.
        const TimeRange typed{range[0] * 1000.0f, range[1] * 1000.0f};
        const TimeEdit moved =
            std::abs(typed.startMs - effect.startMs) > 0.0001f
                ? TimeEdit::Start : TimeEdit::End;
        const TimeRange now = clampTimeRange(typed, moved);
        freezeEffectTiming(effect);
        effect.startMs = now.startMs;
        effect.endMs = now.endMs;
        markDirty();
    }

    // Editor de la curva de la ultima propiedad tocada. Intensidad, velocidad
    // y parametros propios comparten exactamente la misma semantica.
    int keyAt = -1;
    const EffectProperty curveProperty = static_cast<EffectProperty>(std::clamp(
        m_effectKeyframeProperty, 0,
        static_cast<int>(EffectProperty::Count) - 1));
    // La clave SELECCIONADA manda, este el cabezal donde este.
    {
        const int ownerId = master ? -1
            : (m_selected >= 0 && m_selected < static_cast<int>(m_layers.size())
                   ? m_layers[static_cast<std::size_t>(m_selected)].id : -1);
        for (auto sel = m_selectedKeys.rbegin(); sel != m_selectedKeys.rend() && keyAt < 0; ++sel) {
            if (sel->layerId != ownerId || sel->effectId != effect.id ||
                sel->property != static_cast<int>(curveProperty)) continue;
            for (int index = 0; index < static_cast<int>(effect.keys.size()); ++index)
                if (effect.keys[static_cast<std::size_t>(index)].property == curveProperty &&
                    std::abs(effect.keys[static_cast<std::size_t>(index)].atMs - sel->atMs) <= 0.5f) {
                    keyAt = index;
                    break;
                }
        }
    }
    if (keyAt < 0)
        for (int index = 0; index < static_cast<int>(effect.keys.size()); ++index)
            if (effect.keys[static_cast<std::size_t>(index)].property == curveProperty &&
                std::abs(effect.keys[static_cast<std::size_t>(index)].atMs - atMs) <=
                    keyPickMs()) {
                keyAt = index;
                break;
            }
    if (keyAt >= 0) {
        EffectKeyframe& key = effect.keys[static_cast<std::size_t>(keyAt)];
        ImGui::TextDisabled("%s %s", uiText("Key at"), formatTime(key.atMs).c_str());
        // LA CURVA QUE LLEGA, igual que en la capa: se edita el tramo que
        // entra en esta clave, guardado en la anterior de su propiedad.
        EffectKeyframe* shaped = shapedEffectKey(effect.keys, static_cast<int>(key.property), key.atMs);
        if (!shaped) {
            ImGui::TextDisabled("%s", uiText("A single key has no transition yet: add another and the curve appears here."));
        } else {
            const bool incoming = shaped != &key;
            // La clave a la que llega el tramo: esta, o la siguiente si esta
            // es la primera.
            const EffectKeyframe* arrives = &key;
            if (!incoming)
                for (const auto& candidate : effect.keys)
                    if (candidate.property == key.property && candidate.atMs > key.atMs &&
                        (arrives == &key || candidate.atMs < arrives->atMs)) arrives = &candidate;
            std::array<std::string, kEasingCount> easingText;
            std::array<const char*, kEasingCount> easingItems{};
            for (int easing = 0; easing < kEasingCount; ++easing) {
                easingText[static_cast<std::size_t>(easing)] = easingName(easing);
                easingItems[static_cast<std::size_t>(easing)] =
                    easingText[static_cast<std::size_t>(easing)].c_str();
            }
            int easing = std::clamp(shaped->easing, 0, kEasingCount - 1);
            if (vizui::curveCombo(uiText(incoming ? "Curve into this key" : "Curve out of the first key"), &easing,
                             easingItems.data(), kEasingCount,[&](int e,float t){return easedWithCurve(t,e,shaped->curve);},
                             [&](int e){
                                 PropertyKey from{shaped->atMs,shaped->amount,shaped->easing,shaped->curve};
                                 PropertyKey to{arrives->atMs,arrives->amount,arrives->easing,arrives->curve};
                                 requestCurveHover(master ? -1 : m_layers[m_selected].id,effect.id,static_cast<int>(key.property),from,to,e);
                             })) {
                shaped->easing = easing;
                markDirty();
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", uiText(incoming
                    ? "How the value travels from the previous key to this one."
                    : "The first key has no way in: this shapes the way out to the next one."));
            PropertyKey proxy;
            proxy.atMs = shaped->atMs;
            proxy.value = shaped->amount;
            proxy.easing = shaped->easing;
            proxy.curve = shaped->curve;
            PropertyKey arrivesProxy;
            arrivesProxy.atMs = arrives->atMs;
            arrivesProxy.value = arrives->amount;
            ImGui::PushID("effect-curve");
            if (drawCurveEditor(proxy, &arrivesProxy)) {
                shaped->curve = proxy.curve;
                markDirty();
            }
            if (shaped->easing == 8)
                ImGui::TextWrapped("%s", uiText("Custom curve: drag the two orange handles on the graph, or type them below. Shift while dragging keeps one axis."));
            if (m_selectedKeys.size() > 1) {
                char apply[96];
                std::snprintf(apply, sizeof apply, "%s (%d)",
                              uiText("Apply this curve to the selected keys"),
                              static_cast<int>(m_selectedKeys.size()));
                if (ImGui::Button(apply)) applyCurveToSelectedKeys(shaped->easing, shaped->curve);
            }
            if (shaped->easing == 8) {
                float curve[4] = {shaped->curve[0], shaped->curve[1], shaped->curve[2], shaped->curve[3]};
                if (ImGui::DragFloat4(uiText("Bezier handles"), curve, 0.005f, -1.0f, 2.0f, "%.3f")) {
                    shaped->curve[0] = clamp01(curve[0]);
                    shaped->curve[1] = std::clamp(curve[1], -1.0f, 2.0f);
                    shaped->curve[2] = clamp01(curve[2]);
                    shaped->curve[3] = std::clamp(curve[3], -1.0f, 2.0f);
                    markDirty();
                }
            }
            ImGui::PopID();
        }
    } else if (!effect.keys.empty()) {
        ImGui::TextDisabled("%s", uiText(
            "No key under the playhead."));
    }
    if (!effect.keys.empty()) {
        if (ImGui::SmallButton(uiText("< Key")))
            seekToNeighbourKey(host, effect.keys, atMs, -1);
        ImGui::SameLine();
        if (ImGui::SmallButton(uiText("Key >")))
            seekToNeighbourKey(host, effect.keys, atMs, +1);
        ImGui::SameLine();
        ImGui::TextDisabled("%d", static_cast<int>(effect.keys.size()));
    }
}

fs::path VisualizerEditor::projectPathFor(const VisualizerHost& host) const {
    std::ostringstream hash;
    hash << std::hex << std::setw(16) << std::setfill('0') << fnv1a(host.contextKey);
    // El documento por defecto pertenece al espacio del visualizador, no a la
    // cancion que Song Lab tuviera abierta al mostrar la ventana.
    const std::string stem = "visualizer";
    return host.storageRoot / (stem + "-" + hash.str() + ".fmlviz");
}

const char* VisualizerEditor::timeEditLabel(TimeEdit edit, bool effect) {
    if (edit == TimeEdit::Body)
        return effect ? uiText("Move effect clip") : uiText("Move clip");
    return effect ? uiText("Trim effect clip") : uiText("Trim clip");
}

const VisualizerEditor::TriggerLane* VisualizerEditor::triggerLaneById(
        int id) const {
    if (id < 0) return nullptr;
    for (const TriggerLane& lane : m_triggerLanes)
        if (lane.id == id) return &lane;
    return nullptr;
}

float VisualizerEditor::lastTriggerAt(const TriggerLane& lane, float atMs) {
    if (lane.atMs.empty()) return -1.0f;
    // `upper_bound` da el primero POSTERIOR; el anterior es el que suena.
    const auto after = std::upper_bound(lane.atMs.begin(), lane.atMs.end(), atMs);
    if (after == lane.atMs.begin()) return -1.0f;
    return *(after - 1);
}

int VisualizerEditor::addTriggerLaneFromStrum(int strumLine) {
    TriggerLane lane;
    for (const VisualizerNoteMarker& note : m_noteMarkers)
        if (strumLine < 0 || note.strumLine == strumLine)
            lane.atMs.push_back(static_cast<float>(note.timeMs));
    // Un carril vacio seria un efecto mudo sin explicacion: mejor no crearlo y
    // decir que esa strumline no tenia notas.
    if (lane.atMs.empty()) {
        m_status = uiText("That strumline has no notes in this chart");
        return -1;
    }
    std::sort(lane.atMs.begin(), lane.atMs.end());
    // Dos notas a la vez -un acorde- son UN disparo. Sin esto, un acorde de
    // tres reinicia la envolvente tres veces en el mismo instante y el golpe
    // suena igual pero cuesta el triple.
    lane.atMs.erase(std::unique(lane.atMs.begin(), lane.atMs.end(),
                                [](float a, float b) {
                                    return std::abs(a - b) <= 1.0f;
                                }),
                    lane.atMs.end());
    lane.id = m_nextId++;
    char name[96];
    if (strumLine < 0)
        std::snprintf(name, sizeof name, "%s", uiText("Notes - all"));
    else
        std::snprintf(name, sizeof name, "%s %d", uiText("Notes - strumline"),
                      strumLine);
    lane.name = name;
    const int id = lane.id;
    m_triggerLanes.push_back(std::move(lane));
    markDirty();
    return id;
}

int VisualizerEditor::addTriggerLaneFromEvents() {
    TriggerLane lane;
    for (const VisualizerEventMarker& event : m_eventMarkers)
        lane.atMs.push_back(static_cast<float>(event.timeMs));
    if (lane.atMs.empty()) {
        m_status = uiText("This chart has no events");
        return -1;
    }
    std::sort(lane.atMs.begin(), lane.atMs.end());
    lane.id = m_nextId++;
    lane.name = uiText("Chart events");
    const int id = lane.id;
    m_triggerLanes.push_back(std::move(lane));
    markDirty();
    return id;
}

void VisualizerEditor::removeTriggerLane(int id) {
    for (std::size_t at = 0; at < m_triggerLanes.size(); ++at) {
        if (m_triggerLanes[at].id != id) continue;
        m_triggerLanes.erase(m_triggerLanes.begin() +
                             static_cast<std::ptrdiff_t>(at));
        break;
    }
    // Y se DESATA a quien lo usaba, en vez de dejarlo apuntando a un carril
    // que ya no existe: un efecto atado a la nada no volveria a dispararse y
    // nada lo explicaria.
    const auto untie = [id](std::vector<Effect>& stack) {
        for (Effect& effect : stack)
            if (effect.triggerLaneId == id) effect.triggerLaneId = -1;
    };
    untie(m_masterEffects);
    for (Layer& layer : m_layers) untie(layer.effects);
    markDirty();
}

const VisualizerEditor::FxParamSpec* VisualizerEditor::fxSpecFor(
        EffectType type, EffectProperty property) {
    const FxDescriptor& descriptor = fxOf(type);
    if (property == EffectProperty::Amount) return &descriptor.amount;
    static const FxParamSpec speed{EffectProperty::Speed,"Speed",.05f,0,60,"%.2f Hz"};
    if(property==EffectProperty::Speed) return &speed;
    for(const auto& p:extraEffectSpecs(type)) if(p.property==property) return &p;
    const int slot = paramIndexOf(property);
    if (slot < 0) return nullptr;
    // Un hueco sin etiqueta no existe para ese efecto: dibujarle una curva
    // seria dibujar un parametro que nadie puede tocar.
    return descriptor.extra[slot].label ? &descriptor.extra[slot] : nullptr;
}

VisualizerEditor::AutomationClip* VisualizerEditor::automationClipFor(
        int layerId, int effectId, EffectProperty property) {
    for (AutomationClip& clip : m_automationClips)
        if (clip.layerId == layerId && clip.effectId == effectId &&
            clip.property == property)
            return &clip;
    return nullptr;
}

bool VisualizerEditor::toggleAutomationClip(int layerId, int effectId,
                                            EffectProperty property) {
    for (std::size_t at = 0; at < m_automationClips.size(); ++at) {
        const AutomationClip& clip = m_automationClips[at];
        if (clip.layerId == layerId && clip.effectId == effectId &&
            clip.property == property) {
            m_automationClips.erase(m_automationClips.begin() +
                                    static_cast<std::ptrdiff_t>(at));
            markDirty();
            return false;
        }
    }
    AutomationClip clip;
    clip.layerId = layerId;
    clip.effectId = effectId;
    clip.property = property;
    m_automationClips.push_back(clip);
    markDirty();
    return true;
}

std::vector<const VisualizerEditor::AutomationClip*>
VisualizerEditor::automationClipsOf(int layerId, int effectId) const {
    std::vector<const AutomationClip*> out;
    for (const AutomationClip& clip : m_automationClips)
        if (clip.layerId == layerId && clip.effectId == effectId)
            out.push_back(&clip);
    return out;
}

int VisualizerEditor::layerIndexById(int id) const {
    if (id < 0) return -1;
    for (std::size_t at = 0; at < m_layers.size(); ++at)
        if (m_layers[at].id == id) return static_cast<int>(at);
    return -1;
}

bool VisualizerEditor::applyTimeEditStep(const UndoStep& step, bool forward) {
    std::vector<Effect>* stack = &m_masterEffects;
    if (step.layerId >= 0) {
        const int at = layerIndexById(step.layerId);
        if (at < 0) return false;
        stack = &m_layers[static_cast<std::size_t>(at)].effects;
    }
    const int fx = effectIndexById(*stack, step.effectId);
    if (fx < 0) return false;
    Effect& effect = (*stack)[static_cast<std::size_t>(fx)];
    const TimeRange to = forward ? step.after : step.before;
    // Mover se llevo las claves; recortar no. Deshacer tiene que invertir
    // exactamente lo que se hizo, no «algo parecido».
    if (step.edit == TimeEdit::Body) {
        const float shift = to.startMs - effect.startMs;
        for (EffectKeyframe& key : effect.keys) key.atMs += shift;
    }
    effect.contentClock=forward?step.afterClock:step.beforeClock;
    effect.startMs = to.startMs;
    effect.endMs = to.endMs;
    return true;
}

bool VisualizerEditor::pushPendingTimeEdit() {
    if (m_pendingFx.edit == TimeEdit::None) return false;
    UndoStep step = m_pendingFx;
    m_pendingFx = UndoStep{};
    std::vector<Effect>* stack = &m_masterEffects;
    if (step.layerId >= 0) {
        const int at = layerIndexById(step.layerId);
        if (at < 0) return false;
        stack = &m_layers[static_cast<std::size_t>(at)].effects;
    }
    const int fx = effectIndexById(*stack, step.effectId);
    if (fx < 0) return false;
    const Effect& effect = (*stack)[static_cast<std::size_t>(fx)];
    step.after = {effect.startMs, effect.endMs};
    step.afterClock=effect.contentClock;
    // Un gesto que acabo donde empezo no es un paso.
    if (std::abs(step.after.startMs - step.before.startMs) < 0.001f &&
        std::abs(step.after.endMs - step.before.endMs) < 0.001f)
        return false;
    step.kind = UndoStep::Kind::TimeEdit;
    m_undoStack.push_back(std::move(step));
    trimHistory();
    m_redoStack.clear();
    // La foto de referencia se pone al dia sin apilarla: el paso ya esta
    // guardado, y si no se actualizara el siguiente gesto creeria que este
    // cambio tambien es suyo.
    m_undoBaseline = serializeDocumentText();
    return true;
}


void VisualizerEditor::markDirty() {
    ++m_effectHistoryRevision;
    m_dirty = true;
    m_changedSinceSnapshot = true;
    m_masterWaveformDirty = true;
    // Sin contexto de ImGui no hay reloj -y no lo hay en los modos de
    // comprobacion, que corren el modelo sin ventana-. El modelo no puede
    // depender de que exista una interfaz para no reventar: es la misma
    // leccion que sacar `KeyAlt` del resolutor de tiempo.
    m_lastChangeAt = ImGui::GetCurrentContext() ? ImGui::GetTime() : 0.0;
    m_status = uiText("Unsaved changes");
}

void VisualizerEditor::resetProject(double durationMs, bool withGameplay) {
    m_editorialGesture={};m_preciseDialogOpen=false;m_preciseDialogOwner=-1;m_editorSourceBounds.clear();m_mediaPreviewAudio=-1;
    m_compoundScope=-1;m_groupAsCompound=false;
    m_renameLayerId=-1;m_groupDialogOpen=false;m_groupPending.clear();m_layerSelectionAnchor=-1;m_layerTreeVisible.clear();m_rowDragLayer=-1;
    m_keyTimingOpen=false;m_keyTimingOffset=0;m_keyTimingScale=1;m_selectedKeys.clear();
    m_exportCompletion.cancel();
    m_renderParent=-1;m_renderOnlyLayer=-1;m_maskBypassId=-1;m_maskSourceId=-1;m_effectPreviewSourceValid=false;
    m_curveHover={};m_curvePreviewRendering=false;m_effectHoverClock={};m_effectCurveDialogOpen=false;m_effectCurveDialogId=-1;
    m_mediaLibrary.entries.clear();
    m_compositionBounds.clear();m_canvasParentTransforms.clear(); m_compositionAtMs=-1;
    m_canvasMoveLayer=-1; m_keyboardArea=viz::VisualKeyArea::Timeline;
    m_layers.clear();
    m_masterEffects.clear();
    m_markers.clear();
    m_triggerLanes.clear();
    m_automationClips.clear();
    m_patterns = {};
    m_patternDrag = {};
    m_playlistSelection.clear();m_playlistBefore.clear();m_playlistClipboard.clear();m_playlistBox=false;
    m_timelineClipboardLayers.clear();m_timelineClipboardEffects.clear();
    m_patternEventDrag = {};
    m_patternDragEvents.clear(); m_patternEventSelection.clear(); m_patternSelectionOwner=-1;
    m_patternMarquee=false; m_patternCursorMs=m_patternRollStartMs=0; m_patternRollZoom=1;
    m_selectedPattern = m_selectedPatternClip = m_selectedPatternEvent = m_selectedPatternTrack = -1;
    m_relinkLayerId=-1;
    m_selectedMarker = -1;
    m_markerDrag = -1;
    m_nextId = 1;
    m_selected = -1;
    m_selectedEffectId = -1;
    m_selectedChannel = -1;
    m_durationMs = std::max(10000.0, durationMs);
    m_masterWaveformDirty = true;
    m_masterOpacity = 1.0f;
    m_cameraDistance = 0.0f;
    m_orderedEffects=true; ++m_effectHistoryRevision;
    m_looseSheets.clear();
    m_looseSheetsFailed.clear();
    m_tempoManual = false;
    m_tempoManualBpm = 120.0f;
    m_tempoManualOffsetMs = 0.0f;
    m_tempoTaps.clear();
    m_curveGraph={};
    m_background = {{0.035f, 0.04f, 0.055f, 1.0f}};
    for (Channel& channel : m_channels) {
        channel.enabled = true;
        channel.opacity = 1.0f;
    }
    if (withGameplay) addGameplay();
    m_dirty = false;
    m_status = uiText("New visualizer project");
}

float VisualizerEditor::defaultLayerEndMs(LayerType type, float startMs) const {
    const float documentEnd = static_cast<float>(m_durationMs);
    switch (type) {
        // Lo que acompana a la cancion entera. Aqui el final SI es el final.
        case LayerType::Spectrum:
        case LayerType::Oscilloscope:
        case LayerType::Gameplay:
        case LayerType::Stage:
        case LayerType::NoteField:
        case LayerType::Audio:
        // Un fondo acompana a la cancion entera por definicion: un fondo que
        // dura cinco segundos no es un fondo.
        case LayerType::Gradient:
        // El video se queda tambien hasta el final: su duracion real no se
        // sabe hasta que se abre el archivo, y quedarse corto es peor que
        // quedarse largo -un video cortado no se ve, uno largo si-.
        case LayerType::Video:
            return documentEnd;
        // Lo que se pone y se quita: rotulos, imagenes, un personaje que
        // entra. Cinco segundos es lo que dura un titulo de credito y es
        // bastante mas facil de estirar que de recortar.
        case LayerType::Image:
        case LayerType::Text:
        case LayerType::Character:
            break;
    }
    constexpr float kShortClipMs = 5000.0f;
    return std::min(documentEnd, startMs + kShortClipMs);
}

void VisualizerEditor::addImage(const std::string& absolutePath) {
    if (absolutePath.empty()) return;
    m_mediaLibrary.remember(absolutePath,false);
    if (m_relinkLayerId >= 0) {
        const int wanted=m_relinkLayerId; m_relinkLayerId=-1;
        for (auto& layer : m_layers) if (layer.id==wanted && layer.type==LayerType::Image) {
            layer.source=absolutePath; layer.naturalWidth=layer.naturalHeight=0;
            markDirty(); return;
        }
    }
    Layer layer;
    layer.id = m_nextId++;
    layer.type = LayerType::Image;
    layer.x=m_canvasWidth*.5f; layer.y=m_canvasHeight*.5f;
    layer.name = fs::u8path(absolutePath).stem().u8string();
    layer.source = absolutePath;
    layer.channel = 3;
    // Nace donde esta el cabezal: lo que insertas aparece donde estas
    // mirando. Antes todo nacia en cero y habia que arrastrarlo.
    layer.startMs = insertAtMs();
    layer.endMs = defaultLayerEndMs(LayerType::Image, layer.startMs);
    layer.autoFit = true;
    if(!adoptCompoundLayer(layer)) return;
    m_layers.push_back(std::move(layer));
    selectLayer(static_cast<int>(m_layers.size()) - 1);
    markDirty();
}

std::string VisualizerEditor::relativeToDocument(const std::string& absolutePath) const {
    if (absolutePath.empty() || m_projectPath.empty()) return {};
    // Solo rutas de archivo: las fuentes del mod (`mod://`, `fml-...://`) no
    // viven en el disco del usuario y no tienen relativa que valga.
    if (absolutePath.find("://") != std::string::npos) return {};
    const std::filesystem::path base = m_projectPath.parent_path();
    const std::filesystem::path target = std::filesystem::u8path(absolutePath);
    const std::filesystem::path relative = target.lexically_relative(base);
    if (relative.empty()) return {};
    // Otra unidad no tiene relativa; `lexically_relative` devuelve vacio y
    // aqui se respeta.
    return relative.generic_u8string();
}

void VisualizerEditor::addVideo(const std::string& absolutePath) {
    if (absolutePath.empty()) return;
    m_mediaLibrary.remember(absolutePath,true);
    // REENLACE. Si una capa esperaba archivo, esto no es una capa nueva: es
    // decirle a esa donde esta ahora su video. Todo lo que se sabia del
    // anterior -reproductor, duracion, sonido- se olvida.
    if (m_relinkLayerId >= 0) {
        const int wanted = m_relinkLayerId;
        m_relinkLayerId = -1;
        for (Layer& layer : m_layers) {
            if (layer.id != wanted || layer.type != LayerType::Video) continue;
            layer.source = absolutePath;
            layer.videoSync = VideoSyncMemory{};
            layer.videoDurationMs = 0.0;
            layer.videoAudioWav.clear();
            layer.videoAudioState = VisualizerVideoAudio::State::Unavailable;
            layer.audioTrack = -1;
            if (m_video) m_video->backend.remove("visualizer-" + std::to_string(layer.id));
            m_audioAttempted = false;
            markDirty();
            return;
        }
    }
    Layer layer;
    layer.id = m_nextId++;
    layer.type = LayerType::Video;
    layer.x=m_canvasWidth*.5f; layer.y=m_canvasHeight*.5f;
    layer.name = fs::u8path(absolutePath).stem().u8string();
    layer.source = absolutePath;
    layer.channel = 1;
    // Nace donde esta el cabezal: lo que insertas aparece donde estas
    // mirando. Antes todo nacia en cero y habia que arrastrarlo.
    layer.startMs = insertAtMs();
    layer.endMs = defaultLayerEndMs(LayerType::Video, layer.startMs);
    layer.autoFit = true;
    layer.videoTexture = "fml-visualizer-video://" + std::to_string(layer.id);
    // Su sonido empieza en el cero del video, no en el del documento: la
    // pista es suya. Al cortar o recortar, `audioSourceMs` se desplaza igual
    // que en cualquier clip de audio.
    layer.audioTrack = -1;
    layer.audioSourceMs = 0.0;
    if(!adoptCompoundLayer(layer)) return;
    m_layers.push_back(std::move(layer));
    selectLayer(static_cast<int>(m_layers.size()) - 1);
    markDirty();
}

float VisualizerEditor::insertAtMs() const {
    // Se deja siempre un hueco minimo hasta el final: insertar pegado al ultimo
    // milisegundo daria un clip de duracion cero que no se puede ni agarrar.
    return std::clamp(m_playheadMs, 0.0f,
                      std::max(0.0f, static_cast<float>(m_durationMs) - 1000.0f));
}

void VisualizerEditor::addText() {
    Layer layer;
    layer.id = m_nextId++;
    layer.type = LayerType::Text;
    layer.name = uiText("Text");
    layer.text = uiText("NEW TEXT");
    layer.fontSource = m_defaultFont;
    layer.channel = 3;
    // Nace donde esta el cabezal: lo que insertas aparece donde estas
    // mirando. Antes todo nacia en cero y habia que arrastrarlo.
    layer.startMs = insertAtMs();
    layer.endMs = defaultLayerEndMs(LayerType::Text, layer.startMs);
    layer.fontSize = 72.0f;
    layer.textTexture = "fml-visualizer-text://" + std::to_string(layer.id);
    if(!adoptCompoundLayer(layer)) return;
    m_layers.push_back(std::move(layer));
    selectLayer(static_cast<int>(m_layers.size()) - 1);
    markDirty();
}

void VisualizerEditor::addGameplay() {
    Layer layer;
    layer.id = m_nextId++;
    layer.type = LayerType::Gameplay;
    layer.name = uiText("Gameplay Clip");
    layer.channel = 1;
    layer.startMs = 0.0f;
    layer.endMs = defaultLayerEndMs(LayerType::Gameplay, layer.startMs);
    layer.autoFit = true;
    layer.naturalWidth = kCanvasWidth;
    layer.naturalHeight = kCanvasHeight;
    if(!adoptCompoundLayer(layer)) return;
    m_layers.push_back(std::move(layer));
    selectLayer(static_cast<int>(m_layers.size()) - 1);
    markDirty();
}

void VisualizerEditor::addSpectrum(int preset) {
    Layer layer;
    layer.id = m_nextId++;
    layer.type = LayerType::Spectrum;
    layer.name = uiText("Audio Spectrum");
    layer.channel = 3;
    // Nace donde esta el cabezal: lo que insertas aparece donde estas
    // mirando. Antes todo nacia en cero y habia que arrastrarlo.
    layer.startMs = insertAtMs();
    layer.endMs = defaultLayerEndMs(LayerType::Spectrum, layer.startMs);
    layer.x = static_cast<float>(m_canvasWidth) * 0.5f;
    layer.y = static_cast<float>(m_canvasHeight) * 0.78f;
    layer.naturalWidth = static_cast<float>(m_canvasWidth) * 0.72f;
    layer.naturalHeight = static_cast<float>(m_canvasHeight) * 0.24f;
    layer.color = {{0.35f, 0.78f, 1.0f, 1.0f}};
    switch (preset) {
        case 4:
            layer.spectrumStyle=SpectrumStyle::DoubleWave;
            layer.spectrumMirror=true;layer.spectrumBandCount=72;
            layer.color={{1,.18f,.55f,1}};layer.spectrumPeakColor={{.15f,.65f,1,1}};
            layer.spectrumGradient=true;layer.spectrumLineWidth=3;break;
        case 1: // Anillo circular reactivo con rotacion automatica.
            layer.name = uiText("Orbit Pulse Ring");
            layer.spectrumStyle = SpectrumStyle::OrbitPulseRing;
            layer.x = static_cast<float>(m_canvasWidth) * 0.5f;
            layer.y = static_cast<float>(m_canvasHeight) * 0.5f;
            layer.naturalWidth = std::min(m_canvasWidth, m_canvasHeight) * 0.76f;
            layer.naturalHeight = layer.naturalWidth;
            layer.spectrumBandCount = 72;
            layer.spectrumSensitivity = 1.9f;
            layer.spectrumSmoothing = 0.74f;
            layer.spectrumRadius = 0.58f;
            layer.spectrumLineWidth = 5.0f;
            layer.spectrumMinimum = 0.16f;
            layer.spectrumGlow = 9.0f;
            layer.spectrumPeakHold = false;
            layer.spectrumGradient = false;
            layer.spectrumAutoRotate = true;
            layer.spectrumRotateSpeed = 12.0f;
            layer.color = {{0.96f, 0.97f, 1.0f, 1.0f}};
            layer.spectrumPeakColor = layer.color;
            break;
        case 2:
            layer.name = uiText("Neon Arc");
            layer.spectrumStyle = SpectrumStyle::NeonArc;
            layer.x = static_cast<float>(m_canvasWidth) * 0.5f;
            layer.y = static_cast<float>(m_canvasHeight) * 0.56f;
            layer.naturalWidth = std::min(m_canvasWidth, m_canvasHeight) * 0.86f;
            layer.naturalHeight = layer.naturalWidth;
            layer.spectrumBandCount = 64;
            layer.spectrumSensitivity = 2.1f;
            layer.spectrumRadius = 0.52f;
            layer.spectrumLineWidth = 6.0f;
            layer.spectrumMinimum = 0.08f;
            layer.spectrumArcDegrees = 280.0f;
            layer.spectrumGlow = 7.0f;
            layer.color = {{0.16f, 0.88f, 1.0f, 1.0f}};
            layer.spectrumPeakColor = {{1.0f, 0.22f, 0.72f, 1.0f}};
            break;
        case 3:
            layer.name = uiText("Mirror Ribbon");
            layer.spectrumStyle = SpectrumStyle::MirrorRibbon;
            layer.x = static_cast<float>(m_canvasWidth) * 0.5f;
            layer.y = static_cast<float>(m_canvasHeight) * 0.74f;
            layer.naturalWidth = static_cast<float>(m_canvasWidth) * 0.78f;
            layer.naturalHeight = static_cast<float>(m_canvasHeight) * 0.28f;
            layer.spectrumBandCount = 96;
            layer.spectrumSensitivity = 1.75f;
            layer.spectrumSmoothing = 0.88f;
            layer.spectrumLineWidth = 4.0f;
            layer.spectrumMinimum = 0.02f;
            layer.spectrumGlow = 4.0f;
            layer.spectrumMirror = true;
            layer.color = {{0.44f, 0.36f, 1.0f, 1.0f}};
            layer.spectrumPeakColor = {{0.16f, 0.92f, 1.0f, 1.0f}};
            break;
        default:
            // BLANCO Y NADA MAS. El basico es el punto de partida para armarse
            // uno propio, asi que no trae color de acento, ni degradado, ni
            // brillo, ni picos: cada cosa que trajera seria una decision ya
            // tomada que habria que deshacer antes de empezar.
            layer.color = {{1.0f, 1.0f, 1.0f, 1.0f}};
            layer.spectrumPeakColor = {{1.0f, 1.0f, 1.0f, 1.0f}};
            layer.spectrumGradient = false;
            layer.spectrumPeakHold = false;
            layer.spectrumGlow = 0.0f;
            break;
    }
    // Recien puesta: todavia no hay nada del usuario que un preset pueda pisar.
    layer.spectrumTuned = false;
    if(!adoptCompoundLayer(layer)) return;
    m_layers.push_back(std::move(layer));
    selectLayer(static_cast<int>(m_layers.size()) - 1);
    markDirty();
}

void VisualizerEditor::spectrumTouched(Layer& layer) {
    layer.spectrumTuned = true;
    markDirty();
}

void VisualizerEditor::addGradient() {
    Layer layer;
    layer.id = m_nextId++;
    layer.type = LayerType::Gradient;
    layer.name = uiText("Gradient background");
    // Al canal 0 y al fondo de la lista: un fondo que nace encima de todo lo
    // tapa, y lo primero que harias seria bajarlo.
    layer.channel = 0;
    layer.startMs = 0.0f;
    layer.endMs = defaultLayerEndMs(LayerType::Gradient, layer.startMs);
    layer.x = static_cast<float>(m_canvasWidth) * 0.5f;
    layer.y = static_cast<float>(m_canvasHeight) * 0.5f;
    layer.color = {{0.16f, 0.20f, 0.42f, 1.0f}};
    layer.gradientColor = {{0.03f, 0.04f, 0.09f, 1.0f}};
    m_layers.insert(m_layers.begin(), std::move(layer));
    selectLayer(0);
    markDirty();
}

void VisualizerEditor::addOscilloscope() {
    Layer layer;
    layer.id = m_nextId++;
    layer.type = LayerType::Oscilloscope;
    layer.name = uiText("CRT Oscilloscope");
    layer.channel = 3;
    layer.startMs = insertAtMs();
    layer.endMs = defaultLayerEndMs(LayerType::Oscilloscope, layer.startMs);
    layer.x = static_cast<float>(m_canvasWidth) * 0.5f;
    layer.y = static_cast<float>(m_canvasHeight) * 0.74f;
    layer.naturalWidth = static_cast<float>(m_canvasWidth) * 0.78f;
    layer.naturalHeight = static_cast<float>(m_canvasHeight) * 0.25f;
    layer.color = {{0.30f, 1.0f, 0.64f, 1.0f}};
    layer.blend = BlendMode::Add;
    if(!adoptCompoundLayer(layer)) return;
    m_layers.push_back(std::move(layer));
    selectLayer(static_cast<int>(m_layers.size()) - 1);
    markDirty();
}

void VisualizerEditor::addAudioTrack(int track, const std::string& name) {
    Layer layer;
    layer.id = m_nextId++;
    layer.type = LayerType::Audio;
    layer.name = name.empty() ? uiText("Audio Track") : name;
    layer.audioTrack = track;
    layer.channel = 0;
    // La PRIMERA vez que se trae una pista se quiere entera; la segunda no se
    // quiere otra copia encima de la primera, se quiere devolverla a partir de
    // un punto -que es el caso de «he cortado las voces y aqui las quiero otra
    // vez»-. Asi que si esa pista ya tiene un clip, este nace en el cabezal.
    const bool already = std::any_of(m_layers.begin(), m_layers.end(),
        [&](const Layer& other) {
            return other.type == LayerType::Audio && other.audioTrack == track;
        });
    layer.startMs = already ? insertAtMs() : 0.0f;
    // Lo que mide es EL AUDIO, no el documento. Copiarle la duracion al
    // documento parecia inofensivo y era un nudo: al abrir el visualizador
    // antes de que la cancion termine de descodificar, el documento vale diez
    // segundos, el clip nace de diez segundos, y despues «seguir al audio» mide
    // el contenido -esos diez segundos- y ya nunca crece.
    const double own = m_audioDurationMs > 1.0 ? m_audioDurationMs : m_durationMs;
    layer.endMs = static_cast<float>(layer.startMs + own);
    // Nace sonando lo que hay debajo: el desfase solo aparece si lo partes y
    // mueves un trozo.
    layer.audioSourceMs = layer.startMs;
    // Una pista no se dibuja en el lienzo: es una fuente que suena y una onda
    // contra la que colocar cosas. Su unica propiedad util es el volumen, y
    // esa si se automatiza como cualquier otra.
    layer.visible = true;
    if(!adoptCompoundLayer(layer)) return;
    m_layers.push_back(std::move(layer));
    selectLayer(static_cast<int>(m_layers.size()) - 1);
    markDirty();
}

void VisualizerEditor::addNoteField() {
    Layer layer;
    layer.id = m_nextId++;
    layer.type = LayerType::NoteField;
    layer.name = uiText("Note Field");
    layer.channel = 2;
    // Nace donde esta el cabezal: lo que insertas aparece donde estas
    // mirando. Antes todo nacia en cero y habia que arrastrarlo.
    layer.startMs = insertAtMs();
    layer.endMs = defaultLayerEndMs(LayerType::NoteField, layer.startMs);
    layer.x = static_cast<float>(m_canvasWidth) * 0.5f;
    layer.y = static_cast<float>(m_canvasHeight) * 0.28f;
    layer.naturalWidth = 440.0f;
    layer.naturalHeight = 280.0f;
    for (const VisualizerStrumLine& line : m_strumLines)
        if (line.keyCount == 4) { layer.boundStrumLine = line.index; break; }
    if(!adoptCompoundLayer(layer)) return;
    m_layers.push_back(std::move(layer));
    selectLayer(static_cast<int>(m_layers.size()) - 1);
    markDirty();
}

void VisualizerEditor::dropModAsset(VisualizerHost& host,
                                    const VisualizerAsset& asset,
                                    float canvasX, float canvasY, int channel) {
    const int before = static_cast<int>(m_layers.size());
    addModAsset(asset);
    // Una fuente puede no crear capa -una tipografia cambia la del texto
    // seleccionado-, asi que se comprueba en vez de suponerlo.
    if (static_cast<int>(m_layers.size()) <= before) return;
    Layer& layer = m_layers.back();
    if (channel >= 0 && channel < static_cast<int>(m_channels.size()))
        layer.channel = channel;
    // Un stage y el gameplay ocupan el encuadre entero: recolocarlos donde
    // cayo el raton los sacaria de sitio sin que nadie lo pidiera.
    const bool framed = layer.type == LayerType::Stage ||
                        layer.type == LayerType::Gameplay || layer.autoFit;
    if (canvasX >= 0.0f && !framed) {
        setStaticProperty(layer, LayerProperty::X, canvasX);
        setStaticProperty(layer, LayerProperty::Y, canvasY);
    }
    // Al soltar, la reproduccion se para. Colocar algo mientras la cancion
    // corre es apuntar a un blanco en movimiento.
    if (host.playing && host.playing() && host.togglePlay) host.togglePlay();
    markDirty();
}

void VisualizerEditor::addModAsset(const VisualizerAsset& asset) {
    if (asset.kind == VisualizerAssetKind::Font) {
        m_defaultFont = asset.source;
        if (m_selected >= 0 && m_selected < static_cast<int>(m_layers.size()) &&
            m_layers[static_cast<std::size_t>(m_selected)].type == LayerType::Text) {
            Layer& layer = m_layers[static_cast<std::size_t>(m_selected)];
            layer.fontSource = asset.source;
            layer.textSignature.clear();
            markDirty();
        } else {
            addText();
        }
        return;
    }
    if (asset.kind == VisualizerAssetKind::Stage) {
        Layer layer;
        layer.id = m_nextId++;
        layer.type = LayerType::Stage;
        layer.name = asset.label.empty() ? asset.id : asset.label;
        layer.modAssetId = asset.id;
        layer.source = asset.source;
        layer.channel = 0;
        layer.x = static_cast<float>(m_canvasWidth) * 0.5f;
        layer.y = static_cast<float>(m_canvasHeight) * 0.5f;
        // El stage NO nace en el cabezal, al contrario que lo demas: ocupa el
        // encuadre entero y es el fondo sobre el que se compone. Un fondo que
        // empieza a mitad de la cancion deja negro todo lo anterior.
        layer.startMs = 0.0f;
        layer.endMs = defaultLayerEndMs(LayerType::Stage, layer.startMs);
        layer.autoFit = true;
        layer.naturalWidth = kCanvasWidth;
        layer.naturalHeight = kCanvasHeight;
        if(!adoptCompoundLayer(layer)) return;
        m_layers.push_back(std::move(layer));
        selectLayer(static_cast<int>(m_layers.size()) - 1);
        markDirty();
        return;
    }
    if (asset.source.empty()) {
        return;
    }
    if (asset.kind == VisualizerAssetKind::Effect) {
        // Un shader HScript no es un filtro intercambiable: puede depender de
        // uniforms, camaras y objetos que solo existen en el PlayState. La V1
        // lo usa por la fuente gameplay, donde conserva esas dependencias, en
        // vez de fingir que el .frag aislado equivale al efecto del mod.
        addGameplay();
        if (m_selected >= 0)
            m_layers[static_cast<std::size_t>(m_selected)].name =
                std::string(uiText("Gameplay effect")) + " · " + asset.label;
        return;
    }
    if (asset.kind == VisualizerAssetKind::Character) {
        Layer layer;
        layer.id = m_nextId++;
        layer.type = LayerType::Character;
        layer.name = asset.label.empty() ? asset.id : asset.label;
        layer.source = asset.source;
        layer.modAssetId = asset.id;
        layer.animation = asset.animations.empty() ? "idle" : asset.animations.front().name;
        for (const VisualizerAnimation& animation : asset.animations)
            if (lowerAscii(animation.name) == "idle") {
                layer.animation = animation.name; break;
            }
        layer.channel = 1;
        layer.startMs = 0.0f;
        layer.endMs = defaultLayerEndMs(LayerType::Character, layer.startMs);
        layer.naturalWidth = asset.width;
        layer.naturalHeight = asset.height;
        for (const VisualizerStrumLine& line : m_strumLines) {
            if (line.keyCount != 4) continue;
            for (int character = 0;
                 character < static_cast<int>(line.characters.size()); ++character) {
                if (line.characters[static_cast<std::size_t>(character)] != asset.id) continue;
                layer.boundStrumLine = line.index;
                layer.boundCharacter = character;
                break;
            }
            if (layer.boundStrumLine >= 0) break;
        }
        if(!adoptCompoundLayer(layer)) return;
        m_layers.push_back(std::move(layer));
        selectLayer(static_cast<int>(m_layers.size()) - 1);
        markDirty();
        return;
    }
    Layer layer;
    layer.id = m_nextId++;
    layer.type = LayerType::Image;
    layer.name = asset.label.empty() ? asset.id : asset.label;
    layer.source = asset.source;
    layer.channel = 0;
    // Nace donde esta el cabezal: lo que insertas aparece donde estas
    // mirando. Antes todo nacia en cero y habia que arrastrarlo.
    layer.startMs = insertAtMs();
    layer.endMs = defaultLayerEndMs(LayerType::Image, layer.startMs);
    layer.uv0x = asset.uv0x;
    layer.uv0y = asset.uv0y;
    layer.uv1x = asset.uv1x;
    layer.uv1y = asset.uv1y;
    layer.naturalWidth = asset.width;
    layer.naturalHeight = asset.height;
    layer.autoFit = asset.kind != VisualizerAssetKind::Character;
    if(!adoptCompoundLayer(layer)) return;
    m_layers.push_back(std::move(layer));
    selectLayer(static_cast<int>(m_layers.size()) - 1);
    markDirty();
}

void VisualizerEditor::selectLayer(int index) {
    m_selected = index >= 0 && index < static_cast<int>(m_layers.size()) ? index : -1;
    m_selectedEffectId = -1;
    m_selectedMarker = -1;
    m_selectedChannel = -1;
    // Picar una cosa deshace lo que hubiera cogido el cuadro: una seleccion
    // que sobrevive al clic siguiente acaba cortando lo que no era.
    clearMultiSelection();
}

void VisualizerEditor::removeSelected() {
    if(m_selected>=0&&m_selected<int(m_layers.size()))deleteEditorialClip(m_layers[m_selected].id);
}

void VisualizerEditor::moveSelected(int direction) {
    if (m_selected < 0 || m_selected >= static_cast<int>(m_layers.size())) return;
    if(direction==0 || layerEditingLocked(m_layers[m_selected].id)) return;
    int target=m_selected+(direction>0 ? 1 : -1);
    while(target>=0 && target<int(m_layers.size()) && m_layers[target].parentGroupId!=m_layers[m_selected].parentGroupId)
        target+=direction>0 ? 1 : -1;
    if(target<0 || target>=int(m_layers.size()) || layerEditingLocked(m_layers[target].id)) return;
    std::swap(m_layers[static_cast<std::size_t>(m_selected)],
              m_layers[static_cast<std::size_t>(target)]);
    m_selected = target;
    markDirty();
}

// Duplicar es la operacion mas usada de cualquier editor y no existia. Copia
// tambien las pistas de propiedad y los efectos: una capa duplicada que pierde
// su animacion no sirve para lo que se duplica normalmente, que es variar algo
// pequeno sobre lo mismo.
bool VisualizerEditor::splitLayerAt(int index, float atMs) {
    if (index < 0 || index >= static_cast<int>(m_layers.size())) return false;
    if(m_layers[index].compound) return splitCompoundAt(index,atMs);
    Layer& original = m_layers[static_cast<std::size_t>(index)];
    if(original.type==LayerType::Group) {m_status=uiText("Split the clips inside the group");return false;}
    if (layerEditingLocked(original.id)) return false;
    if(!canSplitTransition(index,atMs))return false;
    // Cortar fuera del clip no parte nada, y cortar pegado a un extremo dejaria
    // un trozo de cero milisegundos imposible de agarrar para deshacerlo.
    if (atMs <= original.startMs + kMinimumClipMs ||
        atMs >= original.endMs - kMinimumClipMs) return false;

    freezeLayerTiming(original);
    Layer tail = original;
    tail.id = m_nextId++;
    if(tail.transition.type && atMs>=transitionEnd(original))tail.transition.type=0;
    for(auto& linked:m_layers)if(linked.transition.type && linked.transition.sourceId==original.id && linked.startMs>=atMs)linked.transition.sourceId=tail.id;
    // Las dos mitades son la misma PISTA: se dibujan en la misma fila. Si la
    // capa no tenia pista propia todavia, se le da una ahora -su propio id, que
    // ya es unico- y la mitad de abajo la hereda.
    if (original.track < 0) original.track = original.id;
    tail.track = original.track;
    // Recursos del render: son de la instancia, no del contenido. La copia los
    // vuelve a crear sola en cuanto haga falta.
    tail.videoTexture.clear();
    tail.textTexture.clear();
    tail.textSignature.clear();
    tail.videoSync = VideoSyncMemory{};
    tail.videoFrameSerial = 0;
    tail.spectrumSmoothed.clear();
    tail.spectrumPeakLevel.clear();
    tail.spectrumLastMs = -1.0;

    // Both windows retain the exact content curve, including hidden endpoints.
    // Synthesizing a linear boundary key changes easing and overshoot.

    // Un efecto que cae entero en una mitad se va con ella; el que cruza el
    // corte se parte igual que el clip. Copiarlos enteros a las dos mitades
    // haria que un shake sonara dos veces donde antes sonaba una.
    const auto trimEffects = [](std::vector<Effect>& effects, float from, float to) {
        effects.erase(std::remove_if(effects.begin(), effects.end(),
                          [&](const Effect& effect) {
                              return effect.endMs <= from || effect.startMs >= to;
                          }),
                      effects.end());
        for (Effect& effect : effects) {
            effect.startMs = std::max(effect.startMs, from);
            effect.endMs = std::max(effect.startMs + kMinimumClipMs,
                                    std::min(effect.endMs, to));
        }
    };
    trimEffects(original.effects, original.startMs, atMs);
    trimEffects(tail.effects, atMs, tail.endMs);
    for (Effect& effect : tail.effects) effect.id = m_nextId++;

    original.endMs = atMs;
    // La mitad de abajo se queda con SU trozo de audio: sin esto, moverla
    // despues sonaria al audio que viviera en el sitio nuevo -que es
    // exactamente lo que hacia antes de existir este campo-.
    tail.audioSourceMs += atMs - tail.startMs;
    tail.startMs = atMs;
    // `original` queda colgando en cuanto el vector crece, asi que todo lo que
    // dependa de el tiene que estar hecho antes de esta linea.
    m_layers.insert(m_layers.begin() + index + 1, std::move(tail));
    selectLayer(index + 1);
    markDirty();
    return true;
}

// Partir un efecto por la mitad.
//
// Un efecto no es un adorno del clip: tiene principio, fin y claves propias,
// asi que las tijeras tienen que morderlo igual que muerden un clip. Antes,
// para que un shake dejara de temblar a mitad de un compas y volviera mas
// flojo despues, habia que arrastrar su extremo y crear otro shake a mano
// copiando los siete ajustes; ahora es un tijeretazo.
bool VisualizerEditor::splitEffectAt(int layerIndex, int effectIndex,
                                      float atMs) {
    std::vector<Effect>* stack = nullptr;
    if (layerIndex < 0) {
        stack = &m_masterEffects;
    } else if (layerIndex < static_cast<int>(m_layers.size())) {
        Layer& owner = m_layers[static_cast<std::size_t>(layerIndex)];
        if (owner.locked) return false;
        stack = &owner.effects;
    }
    if (!stack) return false;
    if (effectIndex < 0 || effectIndex >= static_cast<int>(stack->size()))
        return false;
    Effect& original = (*stack)[static_cast<std::size_t>(effectIndex)];
    // El mismo margen que el clip: un trozo de cero milisegundos no se puede
    // agarrar despues para deshacer el corte.
    if (atMs <= original.startMs + kMinimumClipMs ||
        atMs >= original.endMs - kMinimumClipMs) return false;

    Effect tail = original;
    tail.id = m_nextId++;

    freezeEffectTiming(original);tail.contentClock=original.contentClock;

    original.endMs = atMs;
    tail.startMs = atMs;
    // `original` cuelga en cuanto el vector crece: todo lo que dependa de el
    // tiene que estar hecho antes de esta linea.
    stack->insert(stack->begin() + effectIndex + 1, std::move(tail));
    m_selected = -1;
    m_selectedChannel = -1;
    m_selectedMarker = -1;
    // La mitad de abajo es un efecto nuevo con su propio id: la seleccion se
    // queda en el trozo que sigue al corte, que es donde estaba el raton.
    m_selectedEffectId = (*stack)[static_cast<std::size_t>(effectIndex + 1)].id;
    m_effectDragMaster = layerIndex < 0;
    markDirty();
    return true;
}

bool VisualizerEditor::isMultiSelected(int layerIndex) const {
    if (layerIndex < 0 || layerIndex >= static_cast<int>(m_layers.size())) return false;
    return isLayerIdMultiSelected(m_layers[static_cast<std::size_t>(layerIndex)].id);
}

bool VisualizerEditor::isLayerIdMultiSelected(int layerId) const {
    return std::find(m_multiLayers.begin(), m_multiLayers.end(), layerId) !=
           m_multiLayers.end();
}

bool VisualizerEditor::isEffectMultiSelected(int layerId, int effectId) const {
    return std::find(m_multiEffects.begin(), m_multiEffects.end(),
                     std::make_pair(layerId, effectId)) != m_multiEffects.end();
}

void VisualizerEditor::toggleMultiLayer(int layerId) {
    const auto at = std::find(m_multiLayers.begin(), m_multiLayers.end(), layerId);
    if (at != m_multiLayers.end()) m_multiLayers.erase(at);
    else m_multiLayers.push_back(layerId);
}

void VisualizerEditor::toggleMultiEffect(int layerId, int effectId) {
    const auto at = std::find(m_multiEffects.begin(), m_multiEffects.end(),
                              std::make_pair(layerId, effectId));
    if (at != m_multiEffects.end()) m_multiEffects.erase(at);
    else m_multiEffects.emplace_back(layerId, effectId);
}

bool VisualizerEditor::multiSelectionHasOthers(int leaderLayerId, int leaderEffectId) const {
    for (int id : m_multiLayers)
        if (id != leaderLayerId || leaderEffectId >= 0) return true;
    for (const std::pair<int, int>& entry : m_multiEffects)
        if (entry.second != leaderEffectId || entry.first != leaderLayerId) return true;
    return false;
}

float VisualizerEditor::multiSelectionLeftRoomMs(int leaderLayerId, int leaderEffectId) const {
    float room = 1.0e9f;
    for (int id : m_multiLayers) {
        if (id == leaderLayerId && leaderEffectId < 0) continue;
        const int at = layerIndexById(id);
        if (at < 0) continue;
        room = std::min(room, m_layers[static_cast<std::size_t>(at)].startMs);
    }
    for (const std::pair<int, int>& entry : m_multiEffects) {
        if (entry.first == leaderLayerId && entry.second == leaderEffectId) continue;
        if (entry.first >= 0 && isLayerIdMultiSelected(entry.first)) continue;
        const std::vector<Effect>* stack = &m_masterEffects;
        if (entry.first >= 0) {
            const int at = layerIndexById(entry.first);
            if (at < 0) continue;
            stack = &m_layers[static_cast<std::size_t>(at)].effects;
        }
        const int fx = effectIndexById(*stack, entry.second);
        if (fx >= 0) room = std::min(room, (*stack)[static_cast<std::size_t>(fx)].startMs);
    }
    return std::max(0.0f, room);
}

void VisualizerEditor::moveMultiSelectionBy(float deltaMs, int leaderLayerId,
                                            int leaderEffectId) {
    if (std::abs(deltaMs) < 0.0001f) return;
    for (int id : m_multiLayers) {
        if (id == leaderLayerId && leaderEffectId < 0) continue;
        if(std::any_of(m_multiLayers.begin(),m_multiLayers.end(),[&](int other){return other!=id && descendantOf(id,other);})) continue;
        if(leaderLayerId>=0 && leaderEffectId<0 && descendantOf(id,leaderLayerId)) continue;
        const int at = layerIndexById(id);
        if (at < 0) continue;
        Layer& layer = m_layers[static_cast<std::size_t>(at)];
        if (layerEditingLocked(layer.id)) continue;
        layer.startMs += deltaMs;
        layer.endMs += deltaMs;
        shiftLayerContent(layer, deltaMs);
    }
    for (const std::pair<int, int>& entry : m_multiEffects) {
        if (entry.first == leaderLayerId && entry.second == leaderEffectId) continue;
        // Su capa ya se lo llevo.
        if (entry.first >= 0 && (entry.first == leaderLayerId && leaderEffectId < 0)) continue;
        if (entry.first >= 0 && isLayerIdMultiSelected(entry.first)) continue;
        std::vector<Effect>* stack = &m_masterEffects;
        if (entry.first >= 0) {
            const int at = layerIndexById(entry.first);
            if (at < 0 || m_layers[static_cast<size_t>(at)].locked) continue;
            stack = &m_layers[static_cast<std::size_t>(at)].effects;
        }
        const int fx = effectIndexById(*stack, entry.second);
        if (fx < 0) continue;
        Effect& effect = (*stack)[static_cast<std::size_t>(fx)];
        effect.startMs += deltaMs;
        effect.endMs += deltaMs;
        effect.contentClock.shift(deltaMs);
        for (EffectKeyframe& key : effect.keys) key.atMs += deltaMs;
    }
}

void VisualizerEditor::setCanvasAnchor(Layer& layer,int anchor) {
    if(layerEditingLocked(layer.id) || layer.type==LayerType::Audio || layer.audioGroup) return;
    anchor=std::clamp(anchor,0,9);
    if(anchor==layer.canvasAnchor) return;
    const auto before=viz::canvasAnchorOffset(layer.canvasAnchor,static_cast<float>(m_canvasWidth),static_cast<float>(m_canvasHeight));
    const auto after=viz::canvasAnchorOffset(anchor,static_cast<float>(m_canvasWidth),static_cast<float>(m_canvasHeight));
    layer.x+=before[0]-after[0]; layer.y+=before[1]-after[1];
    for(auto& key:layer.keys) { key.x+=before[0]-after[0]; key.y+=before[1]-after[1]; }
    for(auto& key:layer.tracks[static_cast<int>(LayerProperty::X)].keys) key.value+=before[0]-after[0];
    for(auto& key:layer.tracks[static_cast<int>(LayerProperty::Y)].keys) key.value+=before[1]-after[1];
    layer.canvasAnchor=anchor;
    m_canvasMoveLayer=-1;
    m_compositionAtMs=-1;
    markDirty(); m_pendingLabel="Cambiar anclaje al lienzo";
}
void VisualizerEditor::placeLayerPosition(Layer& layer,float x,float y,float atMs) {
    if(layerEditingLocked(layer.id) || layer.type==LayerType::Audio || layer.audioGroup) return;
    const auto offset=viz::canvasAnchorOffset(layer.canvasAnchor,static_cast<float>(m_canvasWidth),static_cast<float>(m_canvasHeight));
    applyPropertyEdit(layer,LayerProperty::X,x-offset[0],atMs);
    applyPropertyEdit(layer,LayerProperty::Y,y-offset[1],atMs);
}

void VisualizerEditor::captureKeyboardArea(viz::VisualKeyArea area) {
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) &&
        (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)))
        m_keyboardArea=area;
}

void VisualizerEditor::nudgeCanvasSelection(float x,float y,float atMs) {
    if (m_selected<0 || m_selected>=static_cast<int>(m_layers.size())) return;
    int leader=m_selected;
    for(int id:m_multiLayers) if(descendantOf(m_layers[leader].id,id)) {
        const int parent=layerIndexById(id);if(parent>=0) leader=parent;
    }
    auto& layer=m_layers[leader];
    if (layerEditingLocked(layer.id) || layer.type==LayerType::Audio || layer.audioGroup) return;
    const auto delta=canvasLayerDelta(layer.id,x,y,atMs,true);
    if (delta[0]==0 && delta[1]==0) return;
    applyPropertyEdit(layer,LayerProperty::X,sampleProperty(layer,LayerProperty::X,atMs)+delta[0],atMs);
    applyPropertyEdit(layer,LayerProperty::Y,sampleProperty(layer,LayerProperty::Y,atMs)+delta[1],atMs);
    nudgeMultiSelectionBy(delta[0],delta[1],layer.id,atMs);
    m_pendingLabel="Mover seleccion";
}

void VisualizerEditor::alignComposition(viz::VisualAlign action) {
    // These are the same measured bounds used by hit testing, including sprite
    // frame offsets and the Master transform, never guessed natural sizes.
    if (std::abs(m_compositionAtMs-m_playheadMs)>.5f) {
        m_status="Actualiza la preview en este instante antes de alinear."; return;
    }
    std::vector<viz::VisualBounds> boxes;
    for (const auto& box:m_compositionBounds) {
        const int index=layerIndexById(box.id);
        if (index<0 || layerEditingLocked(box.id) || m_layers[index].type==LayerType::Audio || m_layers[index].audioGroup) continue;
        if (index==m_selected || isLayerIdMultiSelected(box.id)) boxes.push_back(box);
    }
    const auto candidates=boxes;
    boxes.erase(std::remove_if(boxes.begin(),boxes.end(),[&](const auto& box) {
        return std::any_of(candidates.begin(),candidates.end(),[&](const auto& parent){return descendantOf(box.id,parent.id);});
    }),boxes.end());
    const viz::VisualBounds target=m_alignToSelection ? viz::boundsUnion(boxes) :
        viz::VisualBounds{-1,0,0,static_cast<float>(m_canvasWidth),static_cast<float>(m_canvasHeight)};
    for (const auto& move:viz::alignVisualBounds(boxes,target,action)) {
        const int index=layerIndexById(move.id); if(index<0) continue;
        auto& layer=m_layers[index];
        const auto delta=canvasLayerDelta(layer.id,move.x,move.y,m_playheadMs,true);
        if (std::abs(delta[0])<.0001f && std::abs(delta[1])<.0001f) continue;
        applyPropertyEdit(layer,LayerProperty::X,sampleProperty(layer,LayerProperty::X,m_playheadMs)+delta[0],m_playheadMs);
        applyPropertyEdit(layer,LayerProperty::Y,sampleProperty(layer,LayerProperty::Y,m_playheadMs)+delta[1],m_playheadMs);
    }
    m_pendingLabel="Alinear / distribuir seleccion";
    m_compositionAtMs=-1; // Another operation must measure the updated geometry.
}

// ENCUADRAR. Con los mismos limites medidos que alinear: el conjunto se
// escala -proporcional, alrededor de su centro- y se centra para caber en
// el lienzo con margen. Cada objeto recibe la misma escala y su posicion va
// a donde el conjunto la lleva; los bloqueados y el audio no se tocan.
void VisualizerEditor::frameComposition(bool everything) {
    if (std::abs(m_compositionAtMs-m_playheadMs)>.5f) {
        m_status=uiText("Actualiza la preview en este instante antes de alinear."); return;
    }
    std::vector<viz::VisualBounds> boxes;
    for (const auto& box:m_compositionBounds) {
        const int index=layerIndexById(box.id);
        if (index<0 || layerEditingLocked(box.id) || m_layers[index].type==LayerType::Audio || m_layers[index].audioGroup) continue;
        if (everything || index==m_selected || isLayerIdMultiSelected(box.id)) boxes.push_back(box);
    }
    const auto candidates=boxes;
    boxes.erase(std::remove_if(boxes.begin(),boxes.end(),[&](const auto& box) {
        return std::any_of(candidates.begin(),candidates.end(),[&](const auto& parent){return descendantOf(box.id,parent.id);});
    }),boxes.end());
    if (boxes.empty()) { m_status=uiText("Nothing to frame at this instant."); return; }
    const viz::VisualBounds canvas{-1,0,0,static_cast<float>(m_canvasWidth),static_cast<float>(m_canvasHeight)};
    std::vector<viz::VisualFrameMove> moves;
    const float k=viz::frameVisualBounds(boxes,canvas,m_frameMargin,moves);
    for (const auto& move:moves) {
        const int index=layerIndexById(move.id); if(index<0) continue;
        auto& layer=m_layers[index];
        const viz::VisualBounds* box=nullptr;
        for (const auto& candidate:boxes) if (candidate.id==move.id) box=&candidate;
        if (!box) continue;
        // El desplazamiento de la posicion, en pixeles de lienzo, devuelto a
        // las unidades de la capa a traves del Master, como en alinear.
        const auto delta=canvasLayerDelta(layer.id,move.x-box->pivotOrCentreX(),move.y-box->pivotOrCentreY(),m_playheadMs,true);
        applyPropertyEdit(layer,LayerProperty::X,sampleProperty(layer,LayerProperty::X,m_playheadMs)+delta[0],m_playheadMs);
        applyPropertyEdit(layer,LayerProperty::Y,sampleProperty(layer,LayerProperty::Y,m_playheadMs)+delta[1],m_playheadMs);
        if (std::abs(k-1.0f)>.0001f) {
            // La escala es multiplicativa y no depende del Master. Un clip
            // ajustado al lienzo deja de estarlo: acaba de decidir su tamano.
            // Las dos se leen ANTES de escribir la primera: con la escala
            // enlazada, escribir X ya arrastra Y, y leerla despues la
            // multiplicaria dos veces.
            const float scaleX=sampleProperty(layer,LayerProperty::ScaleX,m_playheadMs);
            const float scaleY=sampleProperty(layer,LayerProperty::ScaleY,m_playheadMs);
            applyPropertyEdit(layer,LayerProperty::ScaleX,scaleX*k,m_playheadMs);
            applyPropertyEdit(layer,LayerProperty::ScaleY,scaleY*k,m_playheadMs);
            layer.autoFit=false;
        }
    }
    markDirty();
    m_pendingLabel=uiText(everything ? "Frame everything" : "Frame selection");
    m_compositionAtMs=-1;
}

void VisualizerEditor::drawCompositionActions() {
    ImGui::MenuItem("Referencia: seleccion",nullptr,&m_alignToSelection);
    ImGui::TextDisabled("%s",m_alignToSelection ? "Limites del grupo seleccionado" : "Limites del lienzo");
    int count=0;
    for (const auto& box:m_compositionBounds) {
        const int i=layerIndexById(box.id);
        if(i>=0 && !m_layers[i].locked && (i==m_selected || isLayerIdMultiSelected(box.id))) ++count;
    }
    const bool ready=count>0 && std::abs(m_compositionAtMs-m_playheadMs)<=.5f;
    const char* labels[]={"Borde izquierdo","Centro horizontal","Borde derecho","Borde superior",
        "Centro vertical","Borde inferior","Espacios iguales horizontales","Espacios iguales verticales"};
    ImGui::Separator();
    for(int i=0;i<8;++i) if(ImGui::MenuItem(labels[i],nullptr,false,ready && (i<6 || count>=3)))
        alignComposition(static_cast<viz::VisualAlign>(i));
    ImGui::Separator();
    // Encuadrar: caber en el lienzo con margen, de una vez.
    if(ImGui::MenuItem(uiText("Frame selection"),nullptr,false,ready)) frameComposition(false);
    if(ImGui::MenuItem(uiText("Frame everything"),nullptr,false,std::abs(m_compositionAtMs-m_playheadMs)<=.5f && !m_compositionBounds.empty())) frameComposition(true);
    float marginPct=m_frameMargin*100.0f;
    ImGui::SetNextItemWidth(140.0f);
    if(ImGui::SliderFloat(uiText("Frame margin"),&marginPct,0.0f,40.0f,"%.0f %%")) m_frameMargin=std::clamp(marginPct/100.0f,0.0f,0.45f);
    ImGui::TextDisabled("Se omiten objetos ocultos y bloqueados.");
}

void VisualizerEditor::nudgeMultiSelectionBy(float deltaX, float deltaY,
                                             int leaderLayerId, float atMs) {
    if (std::abs(deltaX) < 0.0001f && std::abs(deltaY) < 0.0001f) return;
    const auto world=canvasLayerDelta(leaderLayerId,deltaX,deltaY,atMs,false);
    for (int id : m_multiLayers) {
        if (id == leaderLayerId) continue;
        if(descendantOf(id,leaderLayerId) || std::any_of(m_multiLayers.begin(),m_multiLayers.end(),[&](int other){return other!=id && descendantOf(id,other);})) continue;
        const int at = layerIndexById(id);
        if (at < 0) continue;
        Layer& layer = m_layers[static_cast<std::size_t>(at)];
        if (layerEditingLocked(layer.id) || layer.type == LayerType::Audio || layer.audioGroup) continue;
        const auto local=canvasLayerDelta(id,world[0],world[1],atMs,true);
        // Igual que el lider: estatico si la posicion no tiene rombo, clave
        // del instante si lo tiene. Mover un grupo no deja a nadie animado.
        applyPropertyEdit(layer, LayerProperty::X,
                          sampleProperty(layer, LayerProperty::X, atMs) + local[0], atMs);
        applyPropertyEdit(layer, LayerProperty::Y,
                          sampleProperty(layer, LayerProperty::Y, atMs) + local[1], atMs);
    }
}

void VisualizerEditor::deleteMultiSelection() {
    if(m_rippleEditing && !m_multiLayers.empty()){deleteEditorialSelection();return;}
    // Primero los efectos sueltos -los de capas que se van a borrar caen con
    // ellas-, despues las capas. Todo por identidad, que es lo que hace que
    // borrar varias no dependa del orden.
    bool changed = false;
    for (const std::pair<int, int>& entry : m_multiEffects) {
        if (entry.first >= 0 && isLayerIdMultiSelected(entry.first)) continue;
        std::vector<Effect>* stack = &m_masterEffects;
        if (entry.first >= 0) {
            const int at = layerIndexById(entry.first);
            if (at < 0 || m_layers[static_cast<size_t>(at)].locked) continue;
            stack = &m_layers[static_cast<std::size_t>(at)].effects;
        }
        const int fx = effectIndexById(*stack, entry.second);
        if (fx < 0) continue;
        stack->erase(stack->begin() + fx);
        changed = true;
    }
    const auto layersToDelete=m_multiLayers;
    for (int id : layersToDelete) {
        const int at = layerIndexById(id);
        if (at < 0) continue;
        Layer& layer = m_layers[static_cast<std::size_t>(at)];
        if (layerEditingLocked(layer.id)) continue;
        if(layer.type==LayerType::Group) {removeGroup(id);changed=true;continue;}
        if (m_video && !layer.videoTexture.empty())
            m_video->backend.remove("visualizer-" + std::to_string(layer.id));
        m_layers.erase(m_layers.begin() + at);
        changed = true;
    }
    clearMultiSelection();
    m_selected = -1;
    m_selectedEffectId = -1;
    if (changed) markDirty();
}

void VisualizerEditor::editTimelineBlock(PatternEdit action,float atMs) {
    if(action==PatternEdit::Copy || action==PatternEdit::Duplicate) {
        m_timelineClipboardLayers.clear();m_timelineClipboardEffects.clear();
        for(const auto& layer:m_layers)
            if(isLayerIdMultiSelected(layer.id) || std::any_of(m_multiLayers.begin(),m_multiLayers.end(),[&](int id){return descendantOf(layer.id,id);}))
                m_timelineClipboardLayers.push_back(layer);
        for(const auto& item:m_multiEffects) {
            if(item.first>=0 && std::any_of(m_timelineClipboardLayers.begin(),m_timelineClipboardLayers.end(),[&](const auto& l){return l.id==item.first;})) continue;
            const int i=layerIndexById(item.first);
            const auto* stack=item.first<0 ? &m_masterEffects : i>=0 ? &m_layers[i].effects : nullptr;
            if(!stack) continue;const int j=effectIndexById(*stack,item.second);
            if(j>=0) m_timelineClipboardEffects.emplace_back(item.first,(*stack)[j]);
        }
        m_hasClipboardLayer=false;m_hasClipboardEffect=false;
        if(action==PatternEdit::Copy) {m_status="Bloque copiado con sus claves y efectos.";return;}
        atMs=0;
        for(const auto& l:m_timelineClipboardLayers) atMs=std::max(atMs,l.endMs);
        for(const auto& e:m_timelineClipboardEffects) atMs=std::max(atMs,e.second.endMs);
    }
    if(action==PatternEdit::Paste || action==PatternEdit::Duplicate) {
        if(m_timelineClipboardLayers.empty() && m_timelineClipboardEffects.empty()) return;
        float first=std::numeric_limits<float>::max(),last=0;
        for(const auto& l:m_timelineClipboardLayers) {first=std::min(first,l.startMs);last=std::max(last,l.endMs);}
        for(const auto& item:m_timelineClipboardEffects) {
            first=std::min(first,item.second.startMs);last=std::max(last,item.second.endMs);
            const int i=layerIndexById(item.first);
            if(item.first>=0 && (i<0 || m_layers[i].locked)) {m_status="No se pego el bloque: falta o esta bloqueado el destino de un efecto.";return;}
        }
        if(!std::isfinite(atMs) || atMs<0 || atMs+last-first>viz::PatternProject::maxTimeMs) {m_status="El bloque no cabe en el documento.";return;}
        const float delta=atMs-first;clearMultiSelection();m_selectedKeys.clear();
        std::map<int,int> copiedIds;
        for(const auto& layer:m_timelineClipboardLayers) copiedIds[layer.id]=m_nextId++;
        for(auto layer:m_timelineClipboardLayers) {
            layer.id=copiedIds[layer.id];layer.name+=" (copia)";
            if(copiedIds.count(layer.parentGroupId)) layer.parentGroupId=copiedIds[layer.parentGroupId];
            else if(layer.parentGroupId>=0 && layerIndexById(layer.parentGroupId)<0) layer.parentGroupId=-1;
            for(auto& source:layer.spectrumSourceIds) if(copiedIds.count(source)) source=copiedIds[source];
            if(copiedIds.count(layer.mask.sourceId))layer.mask.sourceId=copiedIds[layer.mask.sourceId];
            if(copiedIds.count(layer.transition.sourceId))layer.transition.sourceId=copiedIds[layer.transition.sourceId];
            const auto remapAudio=[&](auto& links){for(auto& p:links)for(auto& source:p.sourceIds)if(copiedIds.count(source))source=copiedIds[source];};
            remapAudio(layer.parameterAudio);for(auto& e:layer.effects)remapAudio(e.parameterAudio);
            for(auto& effect:layer.effects) effect.id=m_nextId++;
            layer.startMs+=delta;layer.endMs+=delta;shiftLayerContent(layer,delta,false);
            layer.videoTexture.clear();layer.videoFrameSerial=0;layer.videoSync={};
            layer.textTexture.clear();layer.textSignature.clear();layer.spectrumSmoothed.clear();layer.spectrumPeakLevel.clear();layer.spectrumLastMs=-1;
            m_multiLayers.push_back(layer.id);m_layers.push_back(std::move(layer));
        }
        for(const auto& item:m_timelineClipboardEffects) {
            auto effect=item.second;effect.id=m_nextId++;effect.startMs+=delta;effect.endMs+=delta;
            effect.contentClock.shift(delta);
            for(auto& key:effect.keys) key.atMs+=delta;
            const int i=layerIndexById(item.first);auto& stack=item.first<0 ? m_masterEffects : m_layers[i].effects;
            m_multiEffects.emplace_back(item.first,effect.id);stack.push_back(std::move(effect));
        }
        m_durationMs=std::max(m_durationMs,static_cast<double>(atMs+last-first));
        m_selected=m_multiLayers.empty() ? (m_multiEffects.empty() ? -1 : layerIndexById(m_multiEffects.front().first)) : layerIndexById(m_multiLayers.front());
        m_selectedEffectId=m_multiLayers.empty() && !m_multiEffects.empty() ? m_multiEffects.front().second : -1;
        markDirty();m_pendingLabel="Pegar bloque de clips / FX";return;
    }
    if(action==PatternEdit::Delete) deleteMultiSelection();
}
void VisualizerEditor::drawTimelineBlockActions() {
    const bool has=!m_multiLayers.empty() || !m_multiEffects.empty();
    if(!has && m_timelineClipboardLayers.empty() && m_timelineClipboardEffects.empty()) return;
    ImGui::TextDisabled("Bloque: %zu clips / %zu FX",m_multiLayers.size(),m_multiEffects.size());
    if(ImGui::MenuItem("Copiar bloque","Ctrl+C",false,has)) editTimelineBlock(PatternEdit::Copy,m_playheadMs);
    if(ImGui::MenuItem("Cortar bloque","Ctrl+X",false,has)) {editTimelineBlock(PatternEdit::Copy,m_playheadMs);editTimelineBlock(PatternEdit::Delete,m_playheadMs);}
    if(ImGui::MenuItem("Pegar bloque en cabezal","Ctrl+V",false,!m_timelineClipboardLayers.empty() || !m_timelineClipboardEffects.empty())) editTimelineBlock(PatternEdit::Paste,m_playheadMs);
    if(ImGui::MenuItem("Duplicar bloque despues","Ctrl+D",false,has)) editTimelineBlock(PatternEdit::Duplicate,m_playheadMs);
    if(ImGui::MenuItem("Partir bloque en cabezal",nullptr,false,has)) cutAtPlayhead();
    if(ImGui::MenuItem("Borrar bloque","Supr",false,has)) editTimelineBlock(PatternEdit::Delete,m_playheadMs);
    ImGui::Separator();
}

void VisualizerEditor::clearMultiSelection() {
    m_multiLayers.clear();
    m_multiEffects.clear();
}

// Las tijeras del cabezal.
//
// La regla es la de cualquier editor de video: si hay algo seleccionado se
// corta eso, y si no hay nada se corta todo lo que cruce la linea. Lo segundo
// es lo que hace falta cuando quieres partir la escena entera por un golpe de
// la cancion; lo primero, cuando ya sabes en que capa estas.
//
// Se recorre de atras adelante porque partir una capa inserta la mitad de
// abajo justo detras: al ir hacia atras los indices que faltan por visitar no
// se mueven. `splitLayerAt` ya reparte los efectos de la capa que parte, asi
// que solo se miran los efectos de las capas que el corte no toca.
int VisualizerEditor::cutAtPlayhead() {
    const float atMs = m_playheadMs;
    int cuts = 0;

    const bool haveSelection = !m_multiLayers.empty() || !m_multiEffects.empty() ||
                               m_selected >= 0 || m_selectedEffectId >= 0;
    if (haveSelection) {
        // La seleccion es por identidad; aqui hacen falta POSICIONES, porque
        // partir corta por posicion. Se resuelven ahora, de golpe, y lo que ya
        // no exista sencillamente no se corta.
        std::vector<int> layers;
        for (int id : m_multiLayers)
            if (const int at = layerIndexById(id); at >= 0) layers.push_back(at);
        if (m_selected >= 0 && !isMultiSelected(m_selected))
            layers.push_back(m_selected);
        const auto selectedLayers=layers;
        layers.erase(std::remove_if(layers.begin(),layers.end(),[&](int i){
            return std::any_of(selectedLayers.begin(),selectedLayers.end(),[&](int p){return p!=i && m_layers[p].compound && descendantOf(m_layers[i].id,m_layers[p].id);});
        }),layers.end());
        std::sort(layers.begin(), layers.end(), std::greater<int>());
        for (int index : layers)
            if (splitLayerAt(index, atMs)) ++cuts;
        // Los efectos sueltos que hubiera en la seleccion, tambien de atras
        // adelante y solo los de capas que no se acaban de partir.
        std::vector<std::pair<int, int>> effects;
        for (const std::pair<int, int>& entry : m_multiEffects) {
            const int layerAt = entry.first < 0 ? -1 : layerIndexById(entry.first);
            if (entry.first >= 0 && layerAt < 0) continue;
            const std::vector<Effect>& stack = layerAt < 0
                ? m_masterEffects : m_layers[static_cast<std::size_t>(layerAt)].effects;
            const int fx = effectIndexById(stack, entry.second);
            if (fx >= 0) effects.emplace_back(layerAt, fx);
        }
        const int soloAt = selectedEffectIndex();
        if (soloAt >= 0 && effects.empty() && layers.empty())
            effects.emplace_back(m_effectDragMaster ? -1 : m_selected, soloAt);
        std::sort(effects.begin(), effects.end(),
                  [](const std::pair<int, int>& a, const std::pair<int, int>& b) {
                      return a.second > b.second;
                  });
        for (const std::pair<int, int>& entry : effects)
            if (std::find(layers.begin(), layers.end(), entry.first) == layers.end() &&
                splitEffectAt(entry.first, entry.second, atMs)) ++cuts;
    } else {
        std::vector<int> visibleIds;
        for(auto it=m_layers.rbegin();it!=m_layers.rend();++it) if(compoundScopeContains(it->id)) visibleIds.push_back(it->id);
        for (int id:visibleIds) {
            const int index=layerIndexById(id);if(index<0) continue;
            if (splitLayerAt(index, atMs)) { ++cuts; continue; }
            const Layer& layer = m_layers[static_cast<std::size_t>(index)];
            for (int fx = static_cast<int>(layer.effects.size()) - 1; fx >= 0; --fx)
                if (splitEffectAt(index, fx, atMs)) ++cuts;
        }
        for (int fx = static_cast<int>(m_masterEffects.size()) - 1; fx >= 0; --fx)
            if (splitEffectAt(-1, fx, atMs)) ++cuts;
    }

    m_status = cuts > 0 ? uiText("Cut at the playhead")
                        : uiText("Nothing crosses the playhead here");
    return cuts;
}

// Mover el borde de ENTRADA sin arrastrar el contenido.
//
// Recortar ensena u oculta; mover traslada. Para el audio esa diferencia es la
// que decide que se oye: al recortar, cada instante tiene que seguir sonando lo
// que sonaba, asi que la fuente se desplaza lo mismo que el borde. Un clip que
// se MUEVE no pasa por aqui, y por eso se lleva su audio consigo.
VisualizerEditor::TimeRange VisualizerEditor::clampTimeRange(
        TimeRange range, TimeEdit moved) const {
    const float last = static_cast<float>(m_durationMs);
    if (moved == TimeEdit::Body) {
        // Mover conserva la duracion, que es la unica regla del gesto. Por eso
        // el ancho se mide ANTES de sujetar nada: sujetar los dos extremos por
        // separado lo encogeria contra el borde del documento.
        const float span = std::max(kMinimumClipMs, range.endMs - range.startMs);
        range.startMs = std::clamp(range.startMs, 0.0f, std::max(0.0f, last - span));
        range.endMs = range.startMs + span;
        return range;
    }
    range.startMs = std::clamp(range.startMs, 0.0f, last);
    range.endMs = std::clamp(range.endMs, 0.0f, last);
    // Recortar mueve UN extremo. El otro se queda donde esta, y el minimo lo
    // paga siempre el que se mueve.
    if (moved == TimeEdit::Start)
        range.startMs = std::min(range.startMs,
                                 std::max(0.0f, range.endMs - kMinimumClipMs));
    else if (moved == TimeEdit::End)
        range.endMs = std::max(range.endMs,
                               std::min(last, range.startMs + kMinimumClipMs));
    return range;
}

VisualizerEditor::TimeRange VisualizerEditor::resolveTimeEdit(
        TimeRange current, TimeEdit edit, double pointerMs, float grabMs,
        int ignoreLayer, double magnetThresholdMs, bool snap,
        SnapHit* hit) const {
    if (hit) *hit = SnapHit{};
    if (edit == TimeEdit::None) return current;
    // Al mover se conserva el punto por el que se agarro: centrar el clip en
    // el raton al cogerlo lo hace saltar.
    const double target = edit == TimeEdit::Body
        ? pointerMs - static_cast<double>(grabMs) : pointerMs;
    SnapHit local;
    const double snapped = snap
        ? snapTimelineTime(target, ignoreLayer, magnetThresholdMs, -1, &local)
        : target;
    if (hit) *hit = local;
    const float value = static_cast<float>(std::clamp(snapped, 0.0, m_durationMs));
    const float span = current.endMs - current.startMs;
    switch (edit) {
        case TimeEdit::Start: current.startMs = value; break;
        case TimeEdit::End:   current.endMs = value; break;
        case TimeEdit::Body:
            current.startMs = value;
            current.endMs = value + span;
            break;
        case TimeEdit::None: break;
    }
    return clampTimeRange(current, edit);
}

void VisualizerEditor::setLayerStart(Layer& layer, float newStart) {
    if(newStart!=layer.startMs)freezeLayerTiming(layer);
    layer.audioSourceMs += newStart - layer.startMs;
    layer.startMs = newStart;
}

// Recortar al cabezal. Es el gesto con el que se ajusta la entrada y la salida
// de un clip sin tocar numeros, y en cualquier editor tiene tecla propia.
void VisualizerEditor::trimSelectedTo(float atMs,bool fromStart) {
    if(m_selected<0||m_selected>=int(m_layers.size()))return;
    const auto& l=m_layers[m_selected];
    const auto range=clampTimeRange({fromStart?atMs:l.startMs,fromStart?l.endMs:atMs},fromStart?TimeEdit::Start:TimeEdit::End);
    applyClipWindow(l.id,range.startMs,range.endMs);
}

void VisualizerEditor::duplicateSelected() {
    if (m_selected < 0 || m_selected >= static_cast<int>(m_layers.size())) return;
    if(m_layers[m_selected].type==LayerType::Group) {duplicateGroup(m_layers[m_selected].id);return;}
    Layer copy = m_layers[static_cast<std::size_t>(m_selected)];
    copy.id = m_nextId++;
    copy.name += " (copia)";
    for(auto& effect:copy.effects) effect.id=m_nextId++;
    // El estado del decoder y las texturas cacheadas son de la instancia, no del
    // contenido: heredarlos haria que las dos capas se pelearan por el mismo
    // recurso efimero.
    copy.videoTexture.clear();
    copy.videoFrameSerial = 0;
    copy.videoSync = VideoSyncMemory{};
    copy.textTexture.clear();
    copy.textSignature.clear();
    m_layers.insert(m_layers.begin() + m_selected + 1, std::move(copy));
    m_selected += 1;
    m_selectedEffectId = -1;
    markDirty();
}

void VisualizerEditor::copySelected() {
    m_timelineClipboardLayers.clear();m_timelineClipboardEffects.clear();
    m_compoundClipboard.clear();
    m_hasClipboardLayer=false;m_hasClipboardEffect=false;
    if (m_selected < 0 || m_selected >= static_cast<int>(m_layers.size())) return;
    if(m_layers[m_selected].compound) {copyCompound(m_layers[m_selected].id);return;}
    if(m_layers[m_selected].type==LayerType::Group) {m_hasClipboardLayer=false;m_status=uiText("Use Duplicate to copy a group with its contents");return;}
    m_clipboardLayer = m_layers[static_cast<std::size_t>(m_selected)];
    m_hasClipboardLayer = true;
    m_status = uiText("Clip copied");
}

void VisualizerEditor::cutSelected() {
    if (m_selected < 0 || m_selected >= static_cast<int>(m_layers.size())) return;
    if(m_layers[m_selected].compound) {
        const int id=m_layers[m_selected].id;
        for(const auto& l:m_layers) if((l.id==id || descendantOf(l.id,id)) && layerEditingLocked(l.id)) return;
        pushUndoSnapshot(uiText("Edit"));copySelected();removeSelected();
        pushUndoSnapshot(uiText("Cut"));m_changedSinceSnapshot=false;return;
    }
    if(m_layers[m_selected].type==LayerType::Group) {m_status=uiText("Use Duplicate to copy a group with its contents");return;}
    copySelected();
    removeSelected();
    m_status = uiText("Clip cut");
}

void VisualizerEditor::pasteCopiedAt(float atMs) {
    if (!m_hasClipboardLayer) return;
    if(!m_compoundClipboard.empty()) {pasteCompoundAt(atMs);return;}
    Layer copy = m_clipboardLayer;
    copy.parentGroupId=compoundScope();
    if(copy.parentGroupId>=0) {
        const auto& destination=m_layers[layerIndexById(copy.parentGroupId)];
        if(layerEditingLocked(destination.id) || destination.audioGroup!=(copy.type==LayerType::Audio || copy.audioGroup) ||
            atMs<destination.startMs || atMs+copy.endMs-copy.startMs>destination.endMs) {
            m_status=uiText("The compound does not fit in the destination window.");return;
        }
    }
    copy.id = m_nextId++;
    for (Effect& effect : copy.effects) effect.id = m_nextId++;
    const float span = std::max(kMinimumClipMs, copy.endMs - copy.startMs);
    const float start = std::clamp(atMs, 0.0f,
        std::max(0.0f, static_cast<float>(m_durationMs) - span));
    const float delta = start - copy.startMs;
    shiftLayerContent(copy, delta);
    copy.startMs = start;
    copy.endMs = std::min(static_cast<float>(m_durationMs), start + span);
    copy.videoTexture.clear();
    copy.videoFrameSerial = 0;
    copy.videoSync = VideoSyncMemory{};
    copy.textTexture.clear();
    copy.textSignature.clear();
    copy.spectrumSmoothed.clear();
    copy.spectrumPeakLevel.clear();
    copy.spectrumLastMs = -1.0;
    m_layers.push_back(std::move(copy));
    selectLayer(static_cast<int>(m_layers.size()) - 1);
    markDirty();
    m_status = uiText("Clip pasted at playhead");
}

std::vector<VisualizerEditor::Effect>* VisualizerEditor::selectedEffectStack() {
    if (m_selected >= 0 && m_selected < static_cast<int>(m_layers.size()))
        return &m_layers[static_cast<std::size_t>(m_selected)].effects;
    if (m_selected < 0 && m_selectedChannel < 0 && m_selectedMarker < 0)
        return &m_masterEffects;
    return nullptr;
}

const std::vector<VisualizerEditor::Effect>*
VisualizerEditor::selectedEffectStack() const {
    if (m_selected >= 0 && m_selected < static_cast<int>(m_layers.size()))
        return &m_layers[static_cast<std::size_t>(m_selected)].effects;
    if (m_selected < 0 && m_selectedChannel < 0 && m_selectedMarker < 0)
        return &m_masterEffects;
    return nullptr;
}

int VisualizerEditor::effectIndexById(const std::vector<Effect>& stack, int id) {
    if (id < 0) return -1;
    for (std::size_t at = 0; at < stack.size(); ++at)
        if (stack[at].id == id) return static_cast<int>(at);
    return -1;
}

int VisualizerEditor::selectedEffectIndex() const {
    const std::vector<Effect>* stack = selectedEffectStack();
    return stack ? effectIndexById(*stack, m_selectedEffectId) : -1;
}

VisualizerEditor::Effect* VisualizerEditor::selectedEffect() {
    std::vector<Effect>* stack = selectedEffectStack();
    if (!stack) return nullptr;
    const int at = effectIndexById(*stack, m_selectedEffectId);
    return at < 0 ? nullptr : &(*stack)[static_cast<std::size_t>(at)];
}

const VisualizerEditor::Effect* VisualizerEditor::selectedEffect() const {
    const std::vector<Effect>* stack = selectedEffectStack();
    if (!stack) return nullptr;
    const int at = effectIndexById(*stack, m_selectedEffectId);
    return at < 0 ? nullptr : &(*stack)[static_cast<std::size_t>(at)];
}

int VisualizerEditor::effectIdAt(int layer, int fx) const {
    const std::vector<Effect>* stack = &m_masterEffects;
    if (layer >= 0) {
        if (layer >= static_cast<int>(m_layers.size())) return -1;
        stack = &m_layers[static_cast<std::size_t>(layer)].effects;
    }
    if (fx < 0 || fx >= static_cast<int>(stack->size())) return -1;
    return (*stack)[static_cast<std::size_t>(fx)].id;
}

void VisualizerEditor::copySelectedEffect() {
    m_timelineClipboardLayers.clear();m_timelineClipboardEffects.clear();
    const Effect* chosen = selectedEffect();
    if (!chosen) return;
    m_clipboardEffect = *chosen;
    m_hasClipboardEffect = true;
    m_status = uiText("Effect clip copied");
}

void VisualizerEditor::pasteEffectAt(float atMs) {
    if (!m_hasClipboardEffect) return;

    // Los efectos que leen el fotograma ya compuesto no pueden fingirse como
    // un efecto local. Si se pegan desde una capa, su destino real es Master.
    std::vector<Effect>* stack = selectedEffectStack();
    bool master = stack == &m_masterEffects;
    if (!stack || (!master && effectMasterOnly(m_clipboardEffect.type))) {
        stack = &m_masterEffects;
        master = true;
        m_selected = -1;
        m_selectedChannel = -1;
        m_selectedMarker = -1;
    }

    float lower = 0.0f;
    float upper = static_cast<float>(m_durationMs);
    if (!master && m_selected >= 0 &&
        m_selected < static_cast<int>(m_layers.size())) {
        const Layer& owner = m_layers[static_cast<std::size_t>(m_selected)];
        lower = owner.startMs;
        upper = owner.endMs;
    }
    const float span = std::max(kMinimumClipMs,
                                m_clipboardEffect.endMs -
                                m_clipboardEffect.startMs);
    const float start = std::clamp(atMs, lower,
        std::max(lower, upper - std::min(span, upper - lower)));
    Effect copy = m_clipboardEffect;
    copy.id = m_nextId++;
    const float delta = start - copy.startMs;
    copy.startMs = start;
    copy.endMs = std::min(upper, start + span);
    for (EffectKeyframe& key : copy.keys) key.atMs += delta;
    stack->push_back(std::move(copy));
    m_selectedEffectId = stack->back().id;
    markDirty();
    m_status = uiText(master && effectMasterOnly(m_clipboardEffect.type)
        ? "Effect pasted on Master"
        : "Effect pasted at playhead");
}

void VisualizerEditor::duplicateSelectedEffect() {
    const Effect* chosen = selectedEffect();
    if (!chosen) return;
    const Effect source = *chosen;
    m_clipboardEffect = source;
    m_hasClipboardEffect = true;
    pasteEffectAt(source.endMs);
    m_status = uiText("Effect clip duplicated");
}

void VisualizerEditor::deleteSelectedEffect() {
    std::vector<Effect>* stack = selectedEffectStack();
    const int at = selectedEffectIndex();
    if (!stack || at < 0) return;
    stack->erase(stack->begin() + at);
    m_selectedEffectId = -1;
    markDirty();
    m_status = uiText("Effect clip deleted");
}


void VisualizerEditor::addImportedMarkers(
        const std::vector<std::pair<double, std::string>>& labels) {
    if (labels.empty()) return;
    int added = 0;
    for (const std::pair<double, std::string>& label : labels) {
        // Fuera del documento no se descarta: se recorta al final. Una etiqueta
        // que cae mas alla suele significar que el documento todavia es corto,
        // no que la etiqueta sobre.
        TimelineMarker marker;
        marker.id = m_nextId++;
        marker.atMs = static_cast<float>(
            std::clamp(label.first, 0.0, m_durationMs));
        marker.name = label.second.empty()
            ? std::string(uiText("Marker")) + " " + std::to_string(m_markers.size() + 1)
            : label.second;
        m_markers.push_back(std::move(marker));
        ++added;
    }
    std::sort(m_markers.begin(), m_markers.end(),
              [](const TimelineMarker& a, const TimelineMarker& b) {
                  return a.atMs < b.atMs;
              });
    m_selectedMarker = -1;
    markDirty();
    m_status = std::to_string(added) + " " + uiText("markers imported");
}

void VisualizerEditor::addMarker(float atMs) {
    TimelineMarker marker;
    marker.id = m_nextId++;
    marker.atMs = static_cast<float>(std::clamp(
        static_cast<double>(atMs), 0.0, m_durationMs));
    marker.name = std::string(uiText("Marker")) + " " +
                  std::to_string(m_markers.size() + 1);
    m_markers.push_back(std::move(marker));
    std::sort(m_markers.begin(), m_markers.end(),
              [](const TimelineMarker& a, const TimelineMarker& b) {
                  return a.atMs < b.atMs;
              });
    for (int index = 0; index < static_cast<int>(m_markers.size()); ++index)
        if (m_markers[static_cast<std::size_t>(index)].id == marker.id) {
            m_selectedMarker = index;
            break;
        }
    m_selected = -1;
    m_selectedEffectId = -1;
    m_selectedChannel = -1;
    markDirty();
}

fs::path VisualizerEditor::autosavePath() const {
    return m_projectPath.empty() ? fs::path{} : viz::persist::suffix(m_projectPath, ".autosave");
}
fs::path VisualizerEditor::backupPath(int slot) const {
    return m_projectPath.empty() ? fs::path{} : viz::persist::suffix(m_projectPath, ".bak"+std::to_string(slot));
}
bool VisualizerEditor::writeAutosave() {
    m_lastAutosaveAt=ImGui::GetCurrentContext()?ImGui::GetTime():0.0;
    try {
        const auto target=autosavePath();
        if(target.empty()){m_status=uiText("Choose a project file before preserving changes.");return false;}
        std::string error;
        if(m_autosaveRevisionPath!=target) {
            if(!viz::persist::readRevision(target,m_autosaveRevision,error)) {
                m_status=std::string(uiText("Could not preserve unsaved work"))+": "+uiText(error.c_str());return false;
            }
            m_autosaveRevisionPath=target;
        }
        const auto bytes=serializeDocumentText()+"\n";
        if(!viz::persist::atomicWrite(target,bytes,&m_autosaveRevision,error)) {
            m_status=std::string(uiText("Could not preserve unsaved work"))+": "+uiText(error.c_str());return false;
        }
        m_autosaveRevision=viz::persist::revisionOf(bytes);
        m_lastAutosaveAt=ImGui::GetCurrentContext()?ImGui::GetTime():0.0;
        return true;
    }catch(const std::exception& e){m_status=std::string(uiText("Could not preserve unsaved work"))+": "+e.what();return false;}
}
void VisualizerEditor::discardAutosave() {
    const auto target=autosavePath();if(target.empty())return;
    viz::persist::Revision current;std::string error;
    if(!viz::persist::readRevision(target,current,error))return;
    // A different window's newer recovery does not belong to this session.
    if(m_autosaveRevisionPath!=target || current!=m_autosaveRevision)return;
    std::error_code ec;fs::remove(target,ec);
    if(!ec)m_autosaveRevision={};
}
bool VisualizerEditor::rotateBackups(std::string& error) {
    std::error_code ec;
    if(m_projectPath.empty() || !fs::exists(m_projectPath,ec))return !ec;
    if(!fs::is_regular_file(m_projectPath,ec)){error="The backup source is not a file.";return false;}
    std::ifstream input(m_projectPath,std::ios::binary);
    if(!input){error="Could not read the project backup source.";return false;}
    const std::string bytes((std::istreambuf_iterator<char>(input)),std::istreambuf_iterator<char>());
    if(input.bad()){error="Could not read the project backup source.";return false;}
    fs::remove(backupPath(kBackupSlots),ec);
    if(ec){error=ec.message();return false;}
    for(int slot=kBackupSlots-1;slot>=1;--slot) {
        const auto source=backupPath(slot);ec.clear();
        const bool present=fs::exists(source,ec);
        if(ec){error=ec.message();return false;}
        if(!present)continue;
        if(!fs::is_regular_file(source,ec)){error="A project backup path is not a regular file.";return false;}
        fs::rename(source,backupPath(slot+1),ec);
        if(ec){error=ec.message();return false;}
    }
    return viz::persist::atomicWrite(backupPath(1),bytes,nullptr,error);
}

bool VisualizerEditor::autosaveIsNewer() const {
    const fs::path recovery = autosavePath();
    if (recovery.empty() || !fs::is_regular_file(recovery)) return false;
    if (!fs::is_regular_file(m_projectPath)) return true;
    std::error_code ec;
    const auto saved = fs::last_write_time(m_projectPath, ec);
    if (ec) return false;
    ec.clear();
    const auto pending = fs::last_write_time(recovery, ec);
    if (ec) return false;
    return pending > saved;
}

bool VisualizerEditor::restoreFrom(const fs::path& path) {
    if (!fs::is_regular_file(path)) return false;
    std::error_code sizeError;
    if(fs::file_size(path,sizeError)>64ull*1024*1024 || sizeError){m_status=uiText("Project file is unreadable or exceeds 64 MiB.");return false;}
    std::ifstream input(path, std::ios::binary);
    if (!input) return false;
    const std::string text((std::istreambuf_iterator<char>(input)),
                            std::istreambuf_iterator<char>());
    if (!applyDocumentText(text)) return false;
    // Recuperar deja el documento SUCIO a proposito: lo recuperado todavia no
    // esta en el fichero, y decir lo contrario seria mentir sobre lo que hay
    // en el disco.
    m_dirty = true;
    resetHistory();
    m_status = uiText("Recovered unsaved work");
    return true;
}

std::string VisualizerEditor::serializeDocumentText() const {
    nlohmann::json root;
    // Older readers reject v3 instead of clamping new property IDs to Param11.
    root["version"] = usesExtendedControls() ? 7 : std::any_of(m_layers.begin(),m_layers.end(),[](const auto& l){return l.mask.mode!=0 || l.maskOnly;}) ? 6 : std::any_of(m_layers.begin(),m_layers.end(),[](const auto& l){return l.compoundFixedEnvelope || l.spectrumSourceMode!=0;}) ? 5 : std::any_of(m_layers.begin(),m_layers.end(),[](const auto& l){return l.compound;}) ? 4 : usesExtendedEffectCurves() ? 3 : 2;
    // Revision dentro de la version: lo que cambia de significado sin cambiar
    // de forma. 3 = X e Y por separado en los efectos, en vez de un eje 0/1/2.
    if(usesClipMotion())root["version"]=8;
    const auto hasNewFx=[](const auto& effects){return std::any_of(effects.begin(),effects.end(),[](const auto& e){return e.type>=EffectType::DropShadow;});};
    if(hasNewFx(m_masterEffects) || std::any_of(m_layers.begin(),m_layers.end(),[&](const auto& l){return hasNewFx(l.effects);}))root["version"]=9;
    if(usesMaskAnimation())root["version"]=10;
    if(std::any_of(m_layers.begin(),m_layers.end(),[](const auto& l){return l.fadeInCurve || l.fadeOutCurve || l.audioFadeInCurve || l.audioFadeOutCurve;}))root["version"]=11;
    const auto region=[](const auto& stack){return std::any_of(stack.begin(),stack.end(),[](const auto& e){return e.regionMask.mode!=0;});};
    if(region(m_masterEffects) || std::any_of(m_layers.begin(),m_layers.end(),[&](const auto& l){return region(l.effects);}))root["version"]=12;
    const auto clocked=[](const auto& effects){return std::any_of(effects.begin(),effects.end(),[](const auto& e){return e.contentClock.fixed;});};
    if(clocked(m_masterEffects) || std::any_of(m_layers.begin(),m_layers.end(),[&](const auto& l){return l.videoFadeClock.fixed || l.audioFadeClock.fixed || clocked(l.effects);}))root["version"]=13;
    root["revision"] = 3;
    root["documentType"] = "standalone-music-visualizer";
    root["documentName"] = m_documentName;
    // La cancion se anota como la FUENTE con la que se compuso, no como duena
    // del documento: sirve para reconocerlo en la lista, no para atarlo.
    root["song"] = m_songName;
    root["difficulty"] = m_difficulty;
    // La clave conserva el nombre viejo para no romper los .fmlviz ya
    // guardados; lo que cambio es a QUE sigue: al contenido de la linea de
    // tiempo, no a la duracion del fichero de audio.
    root["followAudioDuration"] = m_fitDurationToContent;
    root["exportRange"] = {{"set", m_exportRangeSet},
                           {"inMs", m_exportInMs},
                           {"outMs", m_exportOutMs}};
    root["audioSongId"] = m_audioSongId;
    root["audioDifficulty"] = m_audioDifficulty;
    root["audioLabel"] = m_audioLabel;
    root["audioImported"] = m_audioImported;
    root["audioImportedRelative"] = relativeImportedAudioPaths();
    root["exportSettings"] = nlohmann::json::parse(serializeExportOptions());
    root["audioInstrumental"] = m_audioWantsInstrumental;
    root["audioVocals"] = m_audioWantsVocals;
    root["durationMs"] = m_durationMs;
    root["canvas"] = {{"width", m_canvasWidth}, {"height", m_canvasHeight},
                      {"background", colorJson(m_background)}};
    root["masterOpacity"] = m_masterOpacity;
    root["orderedEffects"] = m_orderedEffects;
    // Solo cuando esta puesto: un documento sin tempo a mano no cambia de
    // forma, y una version anterior lo abre igual que antes.
    if (m_tempoManual)
        root["tempo"] = {{"manual", true}, {"bpm", m_tempoManualBpm},
                         {"offsetMs", m_tempoManualOffsetMs}};
    // Los vinculos a patterns, iguales en capa y efecto. Vacio = no se
    // escribe nada distinto de un array vacio, que un lector viejo ignora.
    const auto linksJson = [](const std::vector<PatternLink>& links) {
        nlohmann::json out = nlohmann::json::array();
        for (const PatternLink& link : links)
            out.push_back({{"property", link.property}, {"patternId", link.patternId},
                           {"lane", link.lane}, {"amount", link.amount},
                           {"attackMs", link.attackMs}, {"decayMs", link.decayMs}});
        return out;
    };
    const auto effectJson = [&](const Effect& effect) {
        nlohmann::json fx = {
            {"id", effect.id}, {"type", static_cast<int>(effect.type)},
            {"name", effect.name}, {"enabled", effect.enabled}, {"refined",effect.refined},
            {"regionMask",viz::maskJson(effect.regionMask)},
            {"contentClock",viz::contentClockJson(effect.contentClock)},
            {"animateColor",effect.animateColor},{"bloomMultipass",effect.bloomMultipass},{"blurNormalized",effect.blurNormalized},{"particleEngine",effect.particleEngine},{"particleContinuous",effect.particleContinuous},
            {"particleLife",effect.particleLife},{"particleDamping",effect.particleDamping},{"particleRadius",effect.particleRadius},{"particleSeed",effect.particleSeed},
            {"particleDesign",viz::particleDesignJson(effect.particleDesign)},
            {"startMs", effect.startMs}, {"endMs", effect.endMs},
            {"amount", effect.amount}, {"speed", effect.speed},
            // Los dos primeros con su nombre de siempre: asi un documento
            // escrito hoy se abre en una version anterior sin perderlos.
            {"parameterA", effect.params[0]},
            {"parameterB", effect.params[1]},
            {"params", effect.params},
            {"color", colorJson(effect.color)},
            {"beatSync", effect.beatSync},
            {"beatsPerCycle", effect.beatsPerCycle},
            {"phaseBeats", effect.phaseBeats},
            {"waveform", static_cast<int>(effect.waveform)},
            {"audioBand", static_cast<int>(effect.audioBand)},
            {"audioThreshold", effect.audioThreshold},
            {"audioGain", effect.audioGain},
            {"attackMs", effect.attackMs},
            {"triggerLaneId", effect.triggerLaneId},
            {"patternId", effect.patternId},
            {"patternLane", effect.patternLane},
            {"patternLinks", linksJson(effect.patternLinks)},
            {"parameterAudio",viz::parameterAudioJson(effect.parameterAudio)},
            {"decayMs", effect.decayMs},
            {"audioWeight", effect.audioWeight},
            {"keys", nlohmann::json::array()},
        };
        for (const EffectKeyframe& key : effect.keys)
            fx["keys"].push_back({
                {"atMs", key.atMs},
                {"property", static_cast<int>(key.property)},
                // `amount` queda como alias para lectores v2 anteriores.
                {"value", key.amount}, {"amount", key.amount},
                {"easing", key.easing},
                {"curve", {key.curve[0], key.curve[1],
                           key.curve[2], key.curve[3]}},
            });
        return fx;
    };
    root["channels"] = nlohmann::json::array();
    for (const Channel& channel : m_channels)
        root["channels"].push_back({{"name", channel.name},
                                     {"enabled", channel.enabled},
                                     {"opacity", channel.opacity}});
    root["masterEffects"] = nlohmann::json::array();
    for (const Effect& effect : m_masterEffects)
        root["masterEffects"].push_back(effectJson(effect));
    // Los carriles de disparo SI cambian lo que suena -dicen cuando late un
    // efecto-, asi que van siempre que existan, no solo cuando hay alguno
    // atado: un carril suelto es trabajo hecho que no se puede perder.
    if (!m_triggerLanes.empty()) {
        root["triggerLanes"] = nlohmann::json::array();
        for (const TriggerLane& lane : m_triggerLanes)
            root["triggerLanes"].push_back({{"id", lane.id},
                                            {"name", lane.name},
                                            {"atMs", lane.atMs}});
    }
    // Los carriles de automatizacion son de la INTERFAZ: dicen que se dibuja, no que suena.
    // Por eso van al final y por eso un documento sin ellos es identico al de
    // siempre -no se escribe un array vacio-.
    root["advancedView"] = m_advancedView;
    if (m_cameraDistance > 0.0f) root["cameraDistance"] = m_cameraDistance;
    auto media=m_mediaLibrary;
    for(const auto& layer:m_layers) if(layer.type==LayerType::Image || layer.type==LayerType::Video)
        media.remember(layer.source,layer.type==LayerType::Video);
    if(!m_looseSheets.empty()) root["looseSheets"]=m_looseSheets;
    if(!media.entries.empty()) {
        root["mediaLibrary"]=nlohmann::json::array();
        for(const auto& entry:media.entries) root["mediaLibrary"].push_back({
            {"source",entry.source},{"relative",relativeToDocument(entry.source)},{"video",entry.video}});
    }
    if (!m_patterns.patterns.empty() || !m_patterns.tracks.empty())
        root["patternProject"] = viz::patternsJson(m_patterns);
    if (!m_automationClips.empty()) {
        root["automationClips"] = nlohmann::json::array();
        for (const AutomationClip& clip : m_automationClips)
            root["automationClips"].push_back({
                {"layerId", clip.layerId}, {"effectId", clip.effectId},
                {"property", static_cast<int>(clip.property)},
                {"muted", clip.muted}});
    }
    root["markers"] = nlohmann::json::array();
    for (const TimelineMarker& marker : m_markers)
        root["markers"].push_back({{"id", marker.id}, {"atMs", marker.atMs},
            {"name", marker.name}, {"color", colorJson(marker.color)}});
    root["layers"] = nlohmann::json::array();
    for (const Layer& layer : m_layers) {
        nlohmann::json item = {
            {"id", layer.id}, {"type", static_cast<int>(layer.type)},
            {"parentGroupId",layer.parentGroupId}, {"audioGroup",layer.audioGroup},
            {"compound",layer.compound},
            {"mask",viz::maskJson(layer.mask)},{"maskOnly",layer.maskOnly},
            {"videoTime",viz::videoTimeJson(layer.videoTime)},
            {"clipMotion",viz::clipMotionJson(layer.clipMotion)},
            {"transition",viz::clipTransitionJson(layer.transition)},
            {"parameterAudio",viz::parameterAudioJson(layer.parameterAudio)},
            {"compoundFixedEnvelope",layer.compoundFixedEnvelope},
            {"videoFadeClock",viz::contentClockJson(layer.videoFadeClock)},
            {"audioFadeClock",viz::contentClockJson(layer.audioFadeClock)},
            {"compoundEnvelopeStartMs",layer.compoundEnvelopeStartMs},
            {"compoundEnvelopeEndMs",layer.compoundEnvelopeEndMs},
            {"fadeInMs", layer.fadeInMs}, {"fadeOutMs", layer.fadeOutMs},
            {"fadeInCurve",layer.fadeInCurve},{"fadeOutCurve",layer.fadeOutCurve},
            {"audioFadeInCurve",layer.audioFadeInCurve},{"audioFadeOutCurve",layer.audioFadeOutCurve},
            {"audioMuted", layer.audioMuted}, {"audioPan", layer.audioPan},
            {"audioFadeInMs", layer.audioFadeInMs}, {"audioFadeOutMs", layer.audioFadeOutMs},
            {"patternLinks", linksJson(layer.patternLinks)},
            {"clipColorSet", layer.clipColorSet}, {"clipColor", colorJson(layer.clipColor)},
            {"flipX", layer.flipX}, {"flipY", layer.flipY},
            {"noteScrollSpeed", layer.noteScrollSpeed},
            {"textLetterSpacing", layer.textLetterSpacing},
            {"textAlign", layer.textAlign},
            {"textFieldWidth", layer.textFieldWidth},
            {"textWordWrap", layer.textWordWrap},
            {"textBorderStyle", layer.textBorderStyle},
            {"textBorderSize", layer.textBorderSize},
            {"textBorderQuality", layer.textBorderQuality},
            {"textBorderColor", colorJson(layer.textBorderColor)},
            {"textLineHeight", layer.textLineHeight}, {"textBold", layer.textBold},
            {"textItalic", layer.textItalic}, {"textCase", layer.textCase},
            {"textShadow", layer.textShadow}, {"textShadowX", layer.textShadowX},
            {"textShadowY", layer.textShadowY}, {"textShadowBlur", layer.textShadowBlur},
            {"textShadowColor", colorJson(layer.textShadowColor)},
            {"textGradientSet", layer.textGradientSet},
            {"textGradientColor", colorJson(layer.textGradientColor)},
            {"textBoxSet", layer.textBoxSet}, {"textBoxColor", colorJson(layer.textBoxColor)},
            {"textShapeEnabled",layer.textShapeEnabled},{"textShape",layer.textShape},{"textDepthAngle",layer.textDepthAngle},{"textDepthColor",colorJson(layer.textDepthColor)},
            {"textBoxPadding", layer.textBoxPadding},
            {"gradientColor", colorJson(layer.gradientColor)},
            {"gradientAngle", layer.gradientAngle},
            {"gradientDriftHz", layer.gradientDriftHz},
            {"gradientFog", layer.gradientFog},
            {"name", layer.name}, {"source", layer.source},
            // La misma ruta relativa al documento, cuando se puede. Mover la
            // carpeta entera -documento y videos juntos- deja la absoluta
            // apuntando a donde ya no hay nada; la relativa sigue valiendo.
            {"sourceRelative", relativeToDocument(layer.source)},
            {"text", layer.text},
            {"font", layer.fontSource}, {"channel", layer.channel},
            {"visible", layer.visible}, {"locked", layer.locked},
            {"autoFit", layer.autoFit}, {"startMs", layer.startMs},
            {"endMs", layer.endMs}, {"x", layer.x}, {"y", layer.y},
            {"scaleX", layer.scaleX}, {"scaleY", layer.scaleY},
            {"scaleLinked", layer.scaleLinked},{"canvasAnchor",layer.canvasAnchor},
            {"rotation", layer.rotation}, {"opacity", layer.opacity},
            {"tiltX", layer.tiltX}, {"tiltY", layer.tiltY}, {"depth", layer.depth},
            {"fontSize", layer.fontSize}, {"color", colorJson(layer.color)},
            {"uv", {layer.uv0x, layer.uv0y, layer.uv1x, layer.uv1y}},
            {"natural", {layer.naturalWidth, layer.naturalHeight}},
            {"spectrumBands", layer.spectrumBandCount},
            {"spectrumSensitivity", layer.spectrumSensitivity},
            {"spectrumSmoothing", layer.spectrumSmoothing},
            {"spectrumMirror", layer.spectrumMirror},
            {"modAssetId", layer.modAssetId}, {"animation", layer.animation},
            {"noteLinked", layer.noteLinked},
            {"boundStrumLine", layer.boundStrumLine},
            {"boundCharacter", layer.boundCharacter},
            {"noteHoldMs", layer.noteHoldMs},
            {"noteLookAheadMs", layer.noteLookAheadMs},
            {"noteDownscroll", layer.noteDownscroll},
        };
        item["animationCues"] = nlohmann::json::array();
        for (const AnimationCue& cue : layer.animationCues)
            item["animationCues"].push_back({{"atMs", cue.atMs},
                                               {"animation", cue.animation}});
        // Pistas por propiedad. `keys` se sigue escribiendo vacio para que un
        // FML anterior abra el proyecto sin romperse.
        item["volume"] = layer.volume;
        item["tracks"] = nlohmann::json::object();
        for (std::size_t p = 0; p < layer.tracks.size(); ++p) {
            if (layer.tracks[p].keys.empty()) continue;
            nlohmann::json entries = nlohmann::json::array();
            for (const PropertyKey& key : layer.tracks[p].keys)
                entries.push_back({{"atMs", key.atMs}, {"value", key.value},
                                   {"easing", key.easing},
                                   {"curve", {key.curve[0], key.curve[1],
                                              key.curve[2], key.curve[3]}}});
            item["tracks"][std::to_string(p)] = std::move(entries);
        }
        item["keys"] = nlohmann::json::array();
        for (const Keyframe& key : layer.keys)
            item["keys"].push_back({{"atMs", key.atMs}, {"x", key.x}, {"y", key.y},
                {"scaleX", key.scaleX}, {"scaleY", key.scaleY},
                {"rotation", key.rotation}, {"opacity", key.opacity},
                {"fontSize", key.fontSize}, {"color", colorJson(key.color)},
                {"easing", key.easing}});
        item["audioTrack"] = layer.audioTrack;
        item["track"] = layer.track;
        item["audioSourceMs"] = layer.audioSourceMs;
        item["blend"] = static_cast<int>(layer.blend);
        item["timelineExpanded"] = layer.timelineExpanded;
        item["groupCollapsed"] = layer.groupCollapsed;
        item["spectrumStyle"] = static_cast<int>(layer.spectrumStyle);
        item["spectrumTimelineResponse"]=layer.spectrumTimelineResponse;
        item["spectrumSourceMode"]=layer.spectrumSourceMode;
        item["spectrumSourceIds"]=layer.spectrumSourceIds;
        item["spectrumSourceGains"]=layer.spectrumSourceGains;
        item["spectrumNoiseFloor"]=layer.spectrumNoiseFloor;
        item["spectrumLowBand"]=layer.spectrumLowBand;
        item["spectrumHighBand"]=layer.spectrumHighBand;
        if (layer.type == LayerType::Video)
            item["videoDurationMs"] = layer.videoDurationMs;
        item["spectrumTuned"] = layer.spectrumTuned;
        item["spectrumTilt"] = layer.spectrumTilt;
        item["spectrumPeakHold"] = layer.spectrumPeakHold;
        item["spectrumPeakFall"] = layer.spectrumPeakFall;
        item["spectrumGradient"] = layer.spectrumGradient;
        item["spectrumRadius"] = layer.spectrumRadius;
        item["spectrumBarWidth"] = layer.spectrumBarWidth;
        item["spectrumLineWidth"] = layer.spectrumLineWidth;
        item["spectrumMinimum"] = layer.spectrumMinimum;
        item["spectrumAngleDeg"] = layer.spectrumAngleDeg;
        item["spectrumAutoRotate"] = layer.spectrumAutoRotate;
        item["spectrumRotateSpeed"] = layer.spectrumRotateSpeed;
        item["spectrumArcDegrees"] = layer.spectrumArcDegrees;
        item["spectrumGlow"] = layer.spectrumGlow;
        item["spectrumReverse"] = layer.spectrumReverse;
        item["spectrumPeakColor"] = colorJson(layer.spectrumPeakColor);
        item["oscilloscopeSpanMs"] = layer.oscilloscopeSpanMs;
        item["oscilloscopeGain"] = layer.oscilloscopeGain;
        item["oscilloscopePersistence"] = layer.oscilloscopePersistence;
        item["oscilloscopeLineWidth"] = layer.oscilloscopeLineWidth;
        item["oscilloscopeGrid"] = layer.oscilloscopeGrid;
        item["danceOnBeat"] = layer.danceOnBeat;
        item["danceEvery"] = layer.danceEvery;
        item["characterTimingV2"]=layer.characterTimingV2;item["characterFitIdle"]=layer.characterFitIdle;
        item["characterBpm"]=layer.characterBpm;item["characterAnimationRate"]=layer.characterAnimationRate;
        item["danceBounce"] = layer.danceBounce;
        item["holdMs"] = layer.holdMs;
        item["effects"] = nlohmann::json::array();
        for (const Effect& effect : layer.effects)
            item["effects"].push_back(effectJson(effect));
        root["layers"].push_back(std::move(item));
    }
    return root.dump(2);
}

bool VisualizerEditor::saveProject() {
    try {
        if(m_projectPath.empty())return false;
        std::string error;
        if(m_diskRevisionPath!=m_projectPath) {
            if(!viz::persist::readRevision(m_projectPath,m_diskRevision,error)) {
                m_status=std::string(uiText("Could not save the visualizer project"))+": "+uiText(error.c_str());return false;
            }
            m_diskRevisionPath=m_projectPath;
        }
        const auto bytes=serializeDocumentText()+"\n";
        if(!viz::persist::atomicWrite(m_projectPath,bytes,&m_diskRevision,error,
            [this](std::string& why){return rotateBackups(why);})) {
            m_status=std::string(uiText("Could not save the visualizer project"))+": "+uiText(error.c_str());return false;
        }
        m_diskRevision=viz::persist::revisionOf(bytes);
        discardAutosave();m_dirty=false;m_status=uiText("Visualizer project saved");return true;
    }catch(const std::exception& e){m_status=std::string(uiText("Could not save the visualizer project"))+": "+e.what();return false;}
}

bool VisualizerEditor::loadProject() {
    if (m_projectPath.empty() || !fs::is_regular_file(m_projectPath)) return false;
    std::error_code sizeError;
    if(fs::file_size(m_projectPath,sizeError)>64ull*1024*1024 || sizeError){m_status=uiText("Project file is unreadable or exceeds 64 MiB.");return false;}
    std::ifstream input(m_projectPath, std::ios::binary);
    if (!input) return false;
    const std::string text((std::istreambuf_iterator<char>(input)),
                            std::istreambuf_iterator<char>());
    viz::persist::Revision recovery;std::string error;
    const auto recoveryPath=autosavePath();
    if(!viz::persist::readRevision(recoveryPath,recovery,error)) {
        m_status=std::string(uiText("Could not read project recovery"))+": "+uiText(error.c_str());return false;
    }
    if(!applyDocumentText(text))return false;
    m_diskRevisionPath=m_projectPath;m_diskRevision=viz::persist::revisionOf(text);
    m_autosaveRevisionPath=recoveryPath;m_autosaveRevision=std::move(recovery);
    return true;
}

// Abrir desde disco y deshacer recorren EXACTAMENTE el mismo camino. Por eso
// deshacer restaura lo que se guardaria: no hay dos maneras de reconstruir el
// documento que puedan discrepar.

void VisualizerEditor::releaseLayerResources(GlRenderer* renderer) {
    releaseBakes(renderer);
    releaseMediaBrowser(renderer);
    if (!renderer) return;
    for (Layer& layer : m_layers) {
        if (!layer.videoTexture.empty()) renderer->removeDynamicFrame(layer.videoTexture);
        if (!layer.textTexture.empty()) renderer->removeDynamicFrame(layer.textTexture);
        layer.videoTexture.clear();
        layer.textTexture.clear();
        layer.textSignature.clear();
        layer.videoSync = VideoSyncMemory{};
    }
}

void VisualizerEditor::bindSongSources(VisualizerHost& host) {
    m_contextKey = host.contextKey;
    m_storageRoot = host.storageRoot;
    m_modAssets = host.modAssets ? host.modAssets() : std::vector<VisualizerAsset>{};
    tagSourceAssets();
    m_libraryAsset = -1;
    m_libraryAnimation = 0;
    m_defaultFont.clear();
    for (const VisualizerAsset& asset : m_modAssets)
        if (asset.kind == VisualizerAssetKind::Font) {
            m_defaultFont = asset.source;
            if (asset.id == "vcr" || asset.source.find("vcr.ttf") != std::string::npos) break;
        }
    refreshAudioPeaks(host);
}

// Los picos se leian SOLO al cambiar de cancion, dentro de `bindSongSources`.
// Importar audio propio no cambia el contexto, asi que las ondas se quedaban
// como estuvieran -normalmente vacias- y el timeline salia en blanco aunque el
// audio sonara. Ahora esto se llama tambien despues de cargar.
void VisualizerEditor::refreshAudioPeaks(VisualizerHost& host) {
    const std::size_t detail = static_cast<std::size_t>(
        std::clamp(m_waveDetail, 200.0f, 6000.0f));
    const double before = m_audioDurationMs;
    m_audioDurationMs = host.durationMs ? std::max(0.0, host.durationMs()) : 0.0;
    // El audio se descodifica en segundo plano: un clip creado antes de que
    // termine nacio midiendo lo que se sabia entonces -diez segundos-. En
    // cuanto se sabe lo que dura de verdad, los que siguen midiendo aquello y
    // nadie ha tocado se estiran. Uno recortado a mano no se toca: la
    // comparacion es contra la duracion vieja, no contra «parece corto».
    if (m_audioDurationMs > before + 0.5) {
        const double stale = before > 1.0 ? before : 10000.0;
        for (Layer& layer : m_layers) {
            if (layer.type != LayerType::Audio) continue;
            if (std::abs(static_cast<double>(layer.endMs - layer.startMs) - stale) > 0.5)
                continue;
            // Hasta el final de SU pista, no del banco: el banco puede haber
            // crecido por el sonido de un video mas largo que la cancion.
            double own = m_audioDurationMs;
            if (host.trackDurationMs && layer.audioTrack >= 0) {
                const double track = host.trackDurationMs(layer.audioTrack);
                if (track > 1.0) own = std::min(own, track);
            }
            layer.endMs = layer.startMs + static_cast<float>(own);
        }
    }
    m_audioTrackNames = host.audioTracks ? host.audioTracks()
                                         : std::vector<std::string>{};
    m_trackWaveforms.clear();
    if (host.trackWaveformPeaks)
        for (std::size_t track = 0; track < m_audioTrackNames.size(); ++track)
            m_trackWaveforms.push_back(
                host.trackWaveformPeaks(detail, static_cast<int>(track)));
    m_masterWaveformDirty = true;
    rebuildMasterWaveform();
}

// El fundido del SONIDO de un clip, desde sus bordes, como el de la imagen
// pero con sus propios milisegundos.
float VisualizerEditor::audioFade(const Layer& layer, float atMs) {
    const float begin=layer.audioFadeClock.fixed?layer.audioFadeClock.start:layer.compoundFixedEnvelope ? layer.compoundEnvelopeStartMs : layer.startMs;
    const float end=layer.audioFadeClock.fixed?layer.audioFadeClock.end:layer.compoundFixedEnvelope ? layer.compoundEnvelopeEndMs : layer.endMs;
    const float span = std::max(0.001f, end - begin);
    const float in = std::clamp(layer.audioFadeInMs, 0.0f, span);
    const float out = std::clamp(layer.audioFadeOutMs, 0.0f, span);
    float fade = 1.0f;
    if (in > 0.0f && atMs < begin + in)
        fade = std::min(fade, viz::editorFadeCurve((atMs - begin) / in,layer.audioFadeInCurve));
    if (out > 0.0f && atMs > end - out)
        fade = std::min(fade, viz::editorFadeCurve((end - atMs) / out,layer.audioFadeOutCurve));
    return fade;
}

float VisualizerEditor::audioTrackGainAt(int track, float atMs) const {
    float gain = 0.0f;
    for (const Layer& clip : m_layers) {
        if (!feedsAudio(clip) || clip.audioTrack != track ||
            !clip.visible || clip.audioMuted ||
            atMs < clip.startMs || atMs >= clip.endMs)
            continue;
        // Dos fragmentos de una misma fuente que se solapan no duplican el
        // PCM: gana el mas alto. Inst y Voices, en cambio, son indices
        // distintos y el motor si los mezcla entre si.
        // El volumen tambien escucha patterns: bajar la musica en cada golpe
        // es el uso mas comun de un vinculo de audio.
        float volume = sampleProperty(clip, LayerProperty::Volume, atMs);
        if (!clip.patternLinks.empty())
            volume += patternModulation(clip.patternLinks,
                                        static_cast<int>(LayerProperty::Volume), atMs);
        gain = std::max(gain, std::clamp(volume, 0.0f, 2.0f) * audioFade(clip, atMs) * ancestorAudioGain(clip,atMs));
    }
    return gain;
}

// El panorama de la pista en este instante: el del clip que suena mas alto.
// Dos clips de la misma pista no suenan a la vez, asi que no hay que mezclar
// panoramas; solo elegir el que manda.
float VisualizerEditor::audioTrackPanAt(int track, float atMs) const {
    float pan = 0.0f;
    float loudest = -1.0f;
    for (const Layer& clip : m_layers) {
        if (!feedsAudio(clip) || clip.audioTrack != track ||
            !clip.visible || clip.audioMuted ||
            atMs < clip.startMs || atMs >= clip.endMs)
            continue;
        float volume=sampleProperty(clip,LayerProperty::Volume,atMs);
        if(!clip.patternLinks.empty()) volume+=patternModulation(clip.patternLinks,int(LayerProperty::Volume),atMs);
        const float gain=std::clamp(volume,0.f,2.f)*audioFade(clip,atMs)*ancestorAudioGain(clip,atMs);
        if (gain > loudest) {
            loudest = gain;
            pan = std::clamp(clip.audioPan, -1.0f, 1.0f);
            int parent=clip.parentGroupId;
            for(int depth=0;parent>=0 && depth<16;++depth) {
                const int i=layerIndexById(parent);if(i<0) break;
                if(m_layers[i].audioGroup) pan+=m_layers[i].audioPan;
                parent=m_layers[i].parentGroupId;
            }
            pan=std::clamp(pan,-1.f,1.f);
        }
    }
    return pan;
}

float VisualizerEditor::layerActiveEndMs(const Layer& layer) const {
    // Una capa apagada no alarga el documento: silenciar una pista tiene que
    // acortar el final igual que borrarla, y volver a encenderla devolverlo.
    if (!layer.visible) return 0.0f;
    if (layer.type != LayerType::Audio) return std::max(0.0f, layer.endMs);
    if (layer.audioMuted) return 0.0f;
    // El volumen puede estar automatizado hasta cero antes del borde del
    // recorte. Se recorre la automatizacion de atras hacia delante en vez de
    // creerse el final del clip.
    const auto index = static_cast<std::size_t>(LayerProperty::Volume);
    if (index >= layer.tracks.size() || layer.tracks[index].keys.empty())
        return staticProperty(layer, LayerProperty::Volume) > 0.0f
             ? std::max(0.0f, layer.endMs) : 0.0f;
    const std::vector<PropertyKey>& keys = layer.tracks[index].keys;
    for (std::size_t i = keys.size(); i-- > 0;) {
        if (keys[i].value <= 0.0f) continue;
        // La cola de un fundido que baja a cero SI suena: el final es la clave
        // siguiente, donde el silencio se completa, no la ultima audible.
        const float audibleUntil = i + 1 < keys.size() ? keys[i + 1].atMs
                                                       : layer.endMs;
        return std::clamp(audibleUntil, layer.startMs, layer.endMs);
    }
    return 0.0f;
}

double VisualizerEditor::contentEndMs() const {
    double end = 0.0;
    for (const Layer& layer : m_layers) {
        double active=layerActiveEndMs(layer);
        for(int id=layer.parentGroupId,depth=0;id>=0 && depth<16;++depth) {
            const int i=layerIndexById(id);if(i<0) break;
            active=std::min(active,double(m_layers[i].endMs));id=m_layers[i].parentGroupId;
        }
        end=std::max(end,active);
    }
    return end;
}

void VisualizerEditor::refreshEffectiveDuration() {
    if (!m_fitDurationToContent) return;
    const double content = contentEndMs();
    // Un documento vacio no mide cero: mide lo que dure el audio cargado, que
    // es el lienzo natural sobre el que se empieza a colocar cosas. Sin audio
    // quedan los diez segundos de siempre.
    // Manda el CONTENIDO: recortar un clip de audio tiene que acortar tambien
    // lo que se exporta. Antes se tomaba el maximo con la duracion del audio y
    // eso devolvia el silencio que el recorte acababa de quitar.
    double wanted = content > 1.0 ? content
                                  : std::max(10000.0, m_audioDurationMs);
    // Un `Out` manual manda por encima del contenido: existe justamente para
    // conservar silencio o imagen despues del ultimo clip.
    if (m_exportRangeSet)
        wanted = std::max(wanted, static_cast<double>(m_exportOutMs));
    if (std::abs(m_durationMs - wanted) <= 0.5) return;
    m_durationMs = wanted;
    // La onda del Audio Master se dibuja sobre la duracion del documento, asi
    // que cambiarla la invalida.
    m_masterWaveformDirty = true;
}

double VisualizerEditor::exportRangeStartMs() const {
    return m_exportRangeSet
        ? std::clamp(static_cast<double>(m_exportInMs), 0.0, m_durationMs)
        : 0.0;
}

double VisualizerEditor::exportRangeEndMs() const {
    const double end = m_exportRangeSet
        ? std::clamp(static_cast<double>(m_exportOutMs), 0.0, m_durationMs)
        : m_durationMs;
    return std::max(end, exportRangeStartMs() + 100.0);
}

// El montaje que oye el motor. Las ganancias dicen CUANTO suena cada pista en
// este instante; esto dice QUE trozo suena, que es lo que faltaba: sin el, un
// clip de audio era una ventana de ganancia sobre la cancion y cortar solo
// callaba. Se manda cuando cambia, no en cada frame: el otro extremo es el
// hilo de audio.
void VisualizerEditor::publishAudioClips(VisualizerHost& host) {
    if (!host.setAudioClips) return;
    std::vector<VisualizerHost::AudioClip> clips;
    for (const Layer& layer : m_layers) {
        if (!feedsAudio(layer)) continue;
        if (!layer.visible || layer.endMs <= layer.startMs) continue;
        VisualizerHost::AudioClip clip;
        clip.track = layer.audioTrack;
        clip.startMs = layer.startMs;
        clip.endMs = layer.endMs;
        clip.sourceStartMs = layer.audioSourceMs;
        bool audible=!layer.audioMuted;
        for(int id=layer.parentGroupId,depth=0;id>=0 && depth<16;++depth) {
            const int i=layerIndexById(id);if(i<0) {audible=false;break;}
            const auto& parent=m_layers[i];
            audible=audible && parent.visible && !parent.audioMuted;
            clip.startMs=std::max(clip.startMs,double(parent.startMs));
            clip.endMs=std::min(clip.endMs,double(parent.endMs));id=parent.parentGroupId;
        }
        if(!audible || clip.endMs<=clip.startMs) continue;
        clip.sourceStartMs+=clip.startMs-layer.startMs;
        clips.push_back(clip);
    }
    bool same = clips.size() == m_publishedAudioClips.size();
    for (std::size_t i = 0; same && i < clips.size(); ++i) {
        const VisualizerHost::AudioClip& a = clips[i];
        const VisualizerHost::AudioClip& b = m_publishedAudioClips[i];
        same = a.track == b.track && std::abs(a.startMs - b.startMs) < 0.01 &&
               std::abs(a.endMs - b.endMs) < 0.01 &&
               std::abs(a.sourceStartMs - b.sourceStartMs) < 0.01;
    }
    if (same) return;
    m_publishedAudioClips = clips;
    host.setAudioClips(clips);
}

void VisualizerEditor::applyAudioMix(VisualizerHost& host, float atMs) const {
    if (!host.setTrackGain) return;
    // Se escribe CADA pista, incluso si ya no tiene clips. Dejar fuera la
    // pista borrada conservaba la ultima ganancia del callback y por eso
    // Voices (o Inst) seguia sonando despues de eliminar su seccion.
    for (int track = 0; track < static_cast<int>(m_audioTrackNames.size()); ++track) {
        host.setTrackGain(track, audioTrackGainAt(track, atMs));
        if (host.setTrackPan) host.setTrackPan(track, audioTrackPanAt(track, atMs));
    }
}

void VisualizerEditor::rebuildMasterWaveform() {
    if (!m_masterWaveformDirty) return;
    m_masterWaveformDirty = false;
    std::size_t columns = 0;
    for (const std::vector<float>& track : m_trackWaveforms)
        columns = std::max(columns, track.size());
    if (columns < 2 || m_audioDurationMs <= 0.0 || m_durationMs <= 0.0) {
        m_waveform.clear();
        return;
    }
    m_waveform.assign(columns, 0.0f);
    for (std::size_t column = 0; column < columns; ++column) {
        const float atMs = static_cast<float>(m_durationMs *
            static_cast<double>(column) / static_cast<double>(columns - 1));
        float mixed = 0.0f;
        for (int track = 0; track < static_cast<int>(m_trackWaveforms.size()); ++track) {
            const float gain = audioTrackGainAt(track, atMs);
            const std::vector<float>& source =
                m_trackWaveforms[static_cast<std::size_t>(track)];
            if (gain <= 0.0f || source.size() < 2) continue;
            const double ratio = std::clamp(
                static_cast<double>(atMs) / m_audioDurationMs, 0.0, 1.0);
            const std::size_t sourceColumn = static_cast<std::size_t>(
                ratio * static_cast<double>(source.size() - 1));
            mixed = std::max(mixed, std::abs(source[sourceColumn]) * gain);
        }
        m_waveform[column] = mixed;
    }
}

void VisualizerEditor::tagSourceAssets() {
    const std::set<std::string> characters(m_sourceCharacters.begin(),
                                            m_sourceCharacters.end());
    for (VisualizerAsset& asset : m_modAssets) {
        asset.inSourceSong =
            (asset.kind == VisualizerAssetKind::Stage && asset.id == m_sourceStageId) ||
            (asset.kind == VisualizerAssetKind::Character &&
             characters.count(asset.id) != 0) ||
            (asset.kind == VisualizerAssetKind::Image &&
             !m_sourceStageId.empty() && asset.group == m_sourceStageId);
    }
}

bool VisualizerEditor::applyDocumentSongContext(VisualizerHost& host) {
    m_eventMarkers.clear();
    m_strumLines.clear();
    m_noteMarkers.clear();
    m_tempo.clear();
    m_sourceCharacters.clear();
    m_sourceStageId.clear();
    m_sourceStepsPerBeat = 4;
    if (m_audioSongId.empty()) {
        tagSourceAssets();
        return true;
    }
    if (!host.resolveSongContext) {
        m_status = uiText("The visualizer source resolver is unavailable");
        tagSourceAssets();
        return false;
    }
    VisualizerSongContext context;
    std::string error;
    if (!host.resolveSongContext(m_audioSongId, m_audioDifficulty, context, error)) {
        m_status = std::string(uiText("Could not load the FNF source")) +
                   (error.empty() ? std::string() : ": " + error);
        tagSourceAssets();
        return false;
    }
    m_songName = context.songId;
    m_difficulty = context.difficulty;
    m_sourceStageId = context.stageId;
    m_sourceCharacters = std::move(context.characterIds);
    m_sourceStepsPerBeat = std::max(1, context.stepsPerBeat);
    m_tempo = std::move(context.tempo);
    m_eventMarkers = std::move(context.events);
    m_strumLines = std::move(context.strumLines);
    m_noteMarkers = std::move(context.notes);
    if (m_tempo.empty()) m_tempo.push_back({0.0, 100.0f});
    std::sort(m_tempo.begin(), m_tempo.end(),
              [](const VisualizerTempoChange& a, const VisualizerTempoChange& b) {
                  return a.timeMs < b.timeMs;
              });
    std::sort(m_eventMarkers.begin(), m_eventMarkers.end(),
              [](const VisualizerEventMarker& a, const VisualizerEventMarker& b) {
                  return a.timeMs < b.timeMs;
              });
    std::sort(m_noteMarkers.begin(), m_noteMarkers.end(),
              [](const VisualizerNoteMarker& a, const VisualizerNoteMarker& b) {
                  return a.timeMs < b.timeMs;
              });
    tagSourceAssets();
    return true;
}

float VisualizerEditor::tempoBpmAt(double ms) const {
    if (m_tempoManual) return std::max(1.0f, m_tempoManualBpm);
    float bpm = 100.0f;
    for (const VisualizerTempoChange& change : m_tempo) {
        if (change.timeMs > ms + 0.0001) break;
        if (change.bpm > 0.0f) bpm = change.bpm;
    }
    return std::max(1.0f, bpm);
}

double VisualizerEditor::sourceBeatLengthMs(double ms) const {
    if (m_tempoManual) return 60000.0 / std::max(1.0f, m_tempoManualBpm);
    float bpm = 100.0f;
    for (const VisualizerTempoChange& change : m_tempo) {
        if (change.timeMs > ms + 0.0001) break;
        if (change.bpm > 0.0f) bpm = change.bpm;
    }
    return 60000.0 / std::max(1.0f, bpm);
}

double VisualizerEditor::sourceBeatAtMs(double ms) const {
    // A mano: una recta desde el desfase. Antes del desfase sale negativo, y
    // eso es correcto: el compas se cuenta desde el primer tiempo fuerte.
    if (m_tempoManual)
        return (ms - m_tempoManualOffsetMs) * std::max(1.0f, m_tempoManualBpm) / 60000.0;
    if (ms <= 0.0) return 0.0;
    if (m_tempo.empty()) return ms / 600.0; // 100 BPM por defecto
    double beat = 0.0;
    double segmentStart = 0.0;
    float bpm = 100.0f;
    for (const VisualizerTempoChange& change : m_tempo) {
        if (change.timeMs <= 0.0001) {
            if (change.bpm > 0.0f) bpm = change.bpm;
            segmentStart = std::max(0.0, change.timeMs);
            continue;
        }
        if (change.timeMs >= ms) break;
        beat += (change.timeMs - segmentStart) *
                std::max(1.0f, bpm) / 60000.0;
        segmentStart = change.timeMs;
        if (change.bpm > 0.0f) bpm = change.bpm;
    }
    return beat + (ms - segmentStart) * std::max(1.0f, bpm) / 60000.0;
}

double VisualizerEditor::snapToSourceGrid(double ms) const {
    if (m_tempoManual) {
        const double step = 60000.0 / std::max(1.0f, m_tempoManualBpm) /
                            static_cast<double>(std::max(1, m_sourceStepsPerBeat));
        return m_tempoManualOffsetMs + std::round((ms - m_tempoManualOffsetMs) / step) * step;
    }
    if (m_tempo.empty()) return ms;
    VisualizerTempoChange anchor = m_tempo.front();
    for (const VisualizerTempoChange& change : m_tempo) {
        if (change.timeMs > ms + 0.0001) break;
        anchor = change;
    }
    const double step = 60000.0 / std::max(1.0f, anchor.bpm) /
                        static_cast<double>(std::max(1, m_sourceStepsPerBeat));
    if (step <= 0.0) return ms;
    return anchor.timeMs + std::round((ms - anchor.timeMs) / step) * step;
}

double VisualizerEditor::timelineGridTime(double ms) const {
    if (m_timelineGrid == TimelineGrid::Frames) {
        const double frame = 1000.0 / std::max(1.0f, m_timelineFps);
        return std::round(ms / frame) * frame;
    }
    if (m_timelineGrid == TimelineGrid::Seconds)
        return std::round(ms / 1000.0) * 1000.0;

    // Las rejillas musicales se anclan a cada cambio de tempo. Asi un cambio
    // de BPM no hereda el desfase de la seccion anterior.
    VisualizerTempoChange anchor{static_cast<double>(m_tempoManualOffsetMs), m_tempoManualBpm};
    if (!m_tempoManual) {
        if (m_tempo.empty()) return ms;
        anchor = m_tempo.front();
    }
    if (!m_tempoManual)
        for (const VisualizerTempoChange& change : m_tempo) {
            if (change.timeMs > ms + 0.0001) break;
            anchor = change;
        }
    int divisions = 1;
    switch (m_timelineGrid) {
        case TimelineGrid::Beat:        divisions = 1; break;
        case TimelineGrid::HalfBeat:    divisions = 2; break;
        case TimelineGrid::QuarterBeat: divisions = 4; break;
        case TimelineGrid::Step:        divisions = std::max(1, m_sourceStepsPerBeat); break;
        case TimelineGrid::Frames:
        case TimelineGrid::Seconds:     break;
    }
    const double step = 60000.0 / std::max(1.0f, anchor.bpm) /
                        static_cast<double>(divisions);
    return anchor.timeMs + std::round((ms - anchor.timeMs) / step) * step;
}

const char* VisualizerEditor::snapTargetName(SnapTarget target) const {
    switch (target) {
        case SnapTarget::Grid:          return uiText("grid");
        case SnapTarget::ClipEdge:      return uiText("clip edge");
        case SnapTarget::Marker:        return uiText("marker");
        case SnapTarget::Event:         return uiText("FNF event");
        case SnapTarget::Playhead:      return uiText("playhead");
        case SnapTarget::Keyframe:      return uiText("keyframe");
        case SnapTarget::RangeIn:       return uiText("export In");
        case SnapTarget::RangeOut:      return uiText("export Out");
        case SnapTarget::DocumentStart: return uiText("start");
        case SnapTarget::DocumentEnd:   return uiText("end");
        case SnapTarget::None:          break;
    }
    return "";
}

double VisualizerEditor::snapTimelineTime(double ms, int ignoreLayer,
                                          double thresholdMs,
                                          int ignoreMarker,
                                          SnapHit* hit) const {
    if (hit) *hit = SnapHit();
    if (!m_snapToGrid) return std::clamp(ms, 0.0, m_durationMs);
    double best = ms;
    double bestDistance = std::numeric_limits<double>::max();
    int bestPriority = -1;
    SnapTarget bestTarget = SnapTarget::None;
    int nearby = 0;
    // La prioridad decide cuando dos objetivos caen a la MISMA distancia. Sin
    // ella gana el que se mirase antes, y el clip se va a la rejilla justo
    // cuando lo estabas alineando con el cabezal, sin forma de saber por que.
    // Lo intencional -lo que el usuario coloco a proposito- manda sobre lo
    // automatico.
    const auto consider = [&](double candidate, SnapTarget target,
                              int priority, bool always) {
        const double distance = std::abs(candidate - ms);
        if (!always && distance > thresholdMs) return;
        if (!always) ++nearby;
        // Un milisegundo de margen: dos objetivos practicamente a la misma
        // distancia no pueden depender del orden en que se recorrieron.
        if (distance > bestDistance + 1.0) return;
        if (distance > bestDistance - 1.0 && priority <= bestPriority) return;
        best = candidate;
        bestDistance = distance;
        bestPriority = priority;
        bestTarget = target;
    };
    if (m_snapToTimeGrid) consider(timelineGridTime(ms), SnapTarget::Grid, 0, true);
    if (m_snapToClipEdges)
        for (int index = 0; index < static_cast<int>(m_layers.size()); ++index) {
            if (index == ignoreLayer) continue;
            const Layer& layer = m_layers[static_cast<std::size_t>(index)];
            consider(layer.startMs, SnapTarget::ClipEdge, 3, false);
            consider(layer.endMs, SnapTarget::ClipEdge, 3, false);
    }
    if (m_snapToMarkers) {
        for (int index = 0; index < static_cast<int>(m_markers.size()); ++index)
            if (index != ignoreMarker)
                consider(m_markers[static_cast<std::size_t>(index)].atMs,
                         SnapTarget::Marker, 4, false);
        for (const VisualizerEventMarker& marker : m_eventMarkers)
            consider(marker.timeMs, SnapTarget::Event, 4, false);
    }
    // Los keyframes tambien son sitios a los que alinear: colocar un clip donde
    // empieza un movimiento es exactamente lo que se hace al montar.
    if (m_snapToKeyframes)
        for (int index = 0; index < static_cast<int>(m_layers.size()); ++index) {
            const Layer& layer = m_layers[static_cast<std::size_t>(index)];
            for (const PropertyTrack& track : layer.tracks)
                for (const PropertyKey& key : track.keys)
                    consider(key.atMs, SnapTarget::Keyframe, 2, false);
        }
    if (m_snapToPlayhead) consider(m_playheadMs, SnapTarget::Playhead, 5, false);
    // Los limites de exportacion y los del documento: son bordes reales del
    // resultado, asi que hay que poder pegarse a ellos.
    if (m_exportRangeSet) {
        consider(m_exportInMs, SnapTarget::RangeIn, 5, false);
        consider(m_exportOutMs, SnapTarget::RangeOut, 5, false);
    }
    consider(0.0, SnapTarget::DocumentStart, 3, false);
    consider(m_durationMs, SnapTarget::DocumentEnd, 3, false);
    if (hit && bestTarget != SnapTarget::None) {
        hit->target = bestTarget;
        hit->atMs = best;
        hit->others = std::max(0, nearby - 1);
    }
    return std::clamp(best, 0.0, m_durationMs);
}

void VisualizerEditor::resetHistory() {
    m_undoStack.clear();
    m_redoStack.clear();
    m_undoBaseline = serializeDocumentText();
    m_changedSinceSnapshot = false;
}

std::vector<fs::path> VisualizerEditor::listDocuments() const {
    std::vector<fs::path> found;
    if (m_storageRoot.empty()) return found;
    std::error_code ec;
    for (const fs::directory_entry& entry :
             fs::directory_iterator(m_storageRoot, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        if (entry.path().extension() != ".fmlviz") continue;
        found.push_back(entry.path());
    }
    std::sort(found.begin(), found.end());
    return found;
}

void VisualizerEditor::newDocument(VisualizerHost& host) {
    if(m_loaded && m_dirty && !writeAutosave())return;
    ++m_documentSerial;m_cutAudition={};m_fadeDragLayer=-1;
    releaseLayerResources(host.renderer);
    resetProject(10000, false);
    m_hasActiveDocument=true; m_welcomeVisible=false; m_resourceReviewOpen=false;
    // Un documento nuevo nace en basico: es el editor de video sencillo. El
    // avanzado se pide expresamente -«Nuevo / avanzado» o el interruptor-.
    m_advancedView=false;
    saveWorkspacePreference();
    if (host.clearOwnAudio) host.clearOwnAudio();
    m_audioBankPaths.clear();
    m_transportRestart = true;
    m_audioSongId.clear();
    m_audioDifficulty.clear();
    m_audioLabel.clear();
    // Tambien lo importado: un documento nuevo heredaba el audio del anterior
    // porque esta lista no se limpiaba con las demas.
    m_audioImported.clear();
    m_audioAttempted = false;
    m_songName.clear();
    m_difficulty.clear();
    m_eventMarkers.clear();
    m_strumLines.clear();
    m_noteMarkers.clear();
    m_tempo.clear();
    m_sourceCharacters.clear();
    m_sourceStageId.clear();
    tagSourceAssets();
    // Un documento nuevo empieza VACIO. Antes se colaba una capa de espectro
    // sin pedirla, y una decision de composicion que el programa toma por ti
    // es justo lo que hace que no parezca tuyo.
    m_documentName = uiText("Untitled visualizer");
    const auto stamp=std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    m_projectPath = m_storageRoot / (safeStem(m_documentName)+"-"+std::to_string(stamp)+".fmlviz");
    m_diskRevisionPath=m_projectPath;m_diskRevision={};
    m_autosaveRevisionPath=autosavePath();m_autosaveRevision={};
    m_dirty = true;
    m_status = uiText("New visualizer document");
    resetHistory();
}

bool VisualizerEditor::openDocument(const fs::path& path) {
    // Cambiar de documento no guarda el anterior por su cuenta: deja su copia
    // de recuperacion, y al volver a el se te ofrece recuperarla.
    if(m_loaded && m_dirty && !writeAutosave())return false;
    const fs::path previous = m_projectPath;
    const std::string previousDocument=serializeDocumentText();
    const bool previousDirty=m_dirty;
    m_projectPath = path;
    if (!loadProject()) {
        const auto error=m_status;
        m_projectPath = previous;
        m_dirty=previousDirty;
        m_status=error;
        return false;
    }
    ++m_documentSerial;m_cutAudition={};m_fadeDragLayer=-1;
    // Otro documento, otro audio: lo que suene tiene que ser lo que este
    // documento eligio, no lo que quedara sonando del anterior. Y empieza por
    // el principio y parado, como cualquier documento que se abre.
    m_audioAttempted = false;
    m_transportRestart = true;
    m_loaded=true; m_hasActiveDocument=true; m_welcomeVisible=false; m_resourceReviewOpen=true;
    if (m_advancedView) m_advancedIntroSeen=true;
    m_recoveryOffered=false; m_recoveryPending=autosaveIsNewer();
    resetHistory();
    return true;
}

void VisualizerEditor::syncContext(VisualizerHost& host) {
    const double audioDuration = host.durationMs ? host.durationMs() : 0.0;

    // First open prepares the library, not a document chosen by Song Lab.
    if (!m_loaded) {
        m_loaded = true;
        bindSongSources(host);
        loadWorkspacePreference();
        m_durationMs = std::max(10000.0, audioDuration);
        m_masterWaveformDirty = true;
        m_projectPath.clear();
        m_recoveryOffered = false;
        resetProject(m_durationMs, false);
        m_documentName = uiText("Untitled visualizer");
        m_dirty = false; m_hasActiveDocument=false; m_welcomeVisible=true;
        m_recoveryPending = false;
        resetHistory();
        return;
    }

    // Cambio de proyecto/mod. La clave del host ya no contiene la cancion de
    // Song Lab: abrir otra cancion alli no entra por este camino ni toca una
    // sola fuente del visualizador.
    if (host.contextKey != m_contextKey) {
        if (host.renderer) {
            // Las texturas de video y texto son del contexto de render, no del
            // documento: se sueltan y las vuelven a crear syncVideoLayers y
            // syncTextLayers en cuanto haga falta.
            releaseLayerResources(host.renderer);
        }
        if (m_video) {
            m_video->native.clear();
            m_video->backend.shutdown();
            m_video->root.clear();
            m_video->error.clear();
        }
        bindSongSources(host);
        applyDocumentSongContext(host);
        m_status = uiText("Mod library reconnected");
        m_resourceReviewOpen=m_hasActiveDocument;
        return;
    }
    if (m_welcomeVisible) return;

    // El audio se descodifica en SEGUNDO PLANO: su duracion puede llegar
    // despues de abrir el visualizador. Los picos solo se leian al cambiar de
    // cancion o al cargar audio propio, asi que abrir esta ventana mientras la
    // cancion todavia descodifica dejaba el documento con diez segundos y las
    // ondas vacias, para siempre.
    const double known = host.durationMs ? host.durationMs() : 0.0;
    if (known > m_audioDurationMs + 0.5) refreshAudioPeaks(host);

    // Y por el mismo motivo se publica aqui el montaje de audio: cada edicion
    // que mueva, corte o recorte un clip tiene que llegar al motor, y
    // engancharse a cada una por separado seria olvidarse de alguna.
    publishAudioClips(host);

    // El final efectivo se recalcula cada frame. Recorrer las capas cuesta
    // menos que enganchar por separado cada edicion, cada deshacer, cada carga
    // y cada cambio de mute -y asi no se puede olvidar ninguno-.
    refreshEffectiveDuration();
}

std::string VisualizerEditor::applyTextCase(const std::string& text, int mode) {
    if (mode <= 0 || mode > 3) return text;
    std::string out;
    out.reserve(text.size());
    bool wordStart = true;
    std::size_t i = 0;
    while (i < text.size()) {
        const unsigned char lead = static_cast<unsigned char>(text[i]);
        unsigned code = lead;
        std::size_t length = 1;
        if (lead >= 0xC0 && lead < 0xE0 && i + 1 < text.size()) {
            code = ((lead & 0x1Fu) << 6) | (static_cast<unsigned char>(text[i + 1]) & 0x3Fu);
            length = 2;
        } else if (lead >= 0xE0) {
            // Mas alla del latin extendido no se toca: se copia tal cual.
            length = lead >= 0xF0 ? 4 : 3;
            out.append(text, i, std::min(length, text.size() - i));
            i += length;
            wordStart = false;
            continue;
        }
        const bool letter = code < 0x180 && std::iswalpha(static_cast<wint_t>(code));
        unsigned changed = code;
        if (letter) {
            const bool upper = mode == 1 || (mode == 3 && wordStart);
            const bool lower = mode == 2 || (mode == 3 && !wordStart);
            if (upper) changed = static_cast<unsigned>(std::towupper(static_cast<wint_t>(code)));
            else if (lower) changed = static_cast<unsigned>(std::towlower(static_cast<wint_t>(code)));
        }
        wordStart = !letter;
        if (changed < 0x80) out.push_back(static_cast<char>(changed));
        else {
            out.push_back(static_cast<char>(0xC0 | (changed >> 6)));
            out.push_back(static_cast<char>(0x80 | (changed & 0x3F)));
        }
        i += length;
    }
    return out;
}

std::vector<unsigned char> VisualizerEditor::readFontBytes(
        VisualizerHost& host, const std::string& source) const {
    if (source.empty()) return {};
    const std::filesystem::path path = std::filesystem::u8path(source);
    if (path.is_absolute()) {
        std::ifstream file(path, std::ios::binary);
        if (!file) return {};
        std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(file)),
                                         std::istreambuf_iterator<char>());
        // Tope: una fuente no pesa 64 MB, y algo que lo pese no es una fuente.
        if (bytes.size() > 64u * 1024u * 1024u) return {};
        return bytes;
    }
    if (!host.readAssetBytes) return {};
    return host.readAssetBytes(source);
}

// La tabla `name` de un TrueType/OpenType: registros de (plataforma,
// codificacion, idioma, id, longitud, desplazamiento) sobre un almacen de
// cadenas. Se busca el id 1 -la familia- en la plataforma Windows (3), que va
// en UTF-16BE, y si no esta, en la Macintosh (1), que va en ASCII. Con eso
// «segoeuib.ttf» se ensena como «Segoe UI», que es lo que se busca en la lista.
std::string VisualizerEditor::fontFamilyName(const std::vector<unsigned char>& bytes) {
    auto u16 = [&](std::size_t at) -> unsigned {
        return at + 1 < bytes.size() ? (bytes[at] << 8) | bytes[at + 1] : 0u;
    };
    auto u32 = [&](std::size_t at) -> unsigned {
        return at + 3 < bytes.size() ? (u16(at) << 16) | u16(at + 2) : 0u;
    };
    if (bytes.size() < 12) return {};
    std::size_t base = 0;
    // Una coleccion (.ttc) empieza por «ttcf»: se lee la primera fuente.
    if (bytes[0] == 't' && bytes[1] == 't' && bytes[2] == 'c' && bytes[3] == 'f')
        base = u32(12);
    const unsigned tables = u16(base + 4);
    std::size_t nameAt = 0, nameLength = 0;
    for (unsigned t = 0; t < tables && t < 64; ++t) {
        const std::size_t record = base + 12 + t * 16;
        if (record + 16 > bytes.size()) break;
        if (bytes[record] == 'n' && bytes[record + 1] == 'a' &&
            bytes[record + 2] == 'm' && bytes[record + 3] == 'e') {
            nameAt = u32(record + 8);
            nameLength = u32(record + 12);
            break;
        }
    }
    if (nameAt == 0 || nameAt + 6 > bytes.size()) return {};
    const unsigned count = u16(nameAt + 2);
    const std::size_t storage = nameAt + u16(nameAt + 4);
    std::string windows, macintosh;
    for (unsigned r = 0; r < count && r < 512; ++r) {
        const std::size_t record = nameAt + 6 + r * 12;
        if (record + 12 > bytes.size()) break;
        const unsigned platform = u16(record), nameId = u16(record + 6);
        const unsigned length = u16(record + 8), offset = u16(record + 10);
        if (nameId != 1) continue;
        const std::size_t from = storage + offset;
        if (from + length > bytes.size() || from + length > nameAt + nameLength + 4096) continue;
        if (platform == 3 && windows.empty()) {
            for (unsigned i = 0; i + 1 < length; i += 2) {
                const unsigned code = (bytes[from + i] << 8) | bytes[from + i + 1];
                if (code < 0x80) windows.push_back(static_cast<char>(code));
                else if (code < 0x800) {
                    windows.push_back(static_cast<char>(0xC0 | (code >> 6)));
                    windows.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                } else {
                    windows.push_back(static_cast<char>(0xE0 | (code >> 12)));
                    windows.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                    windows.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                }
            }
        } else if (platform == 1 && macintosh.empty()) {
            macintosh.assign(reinterpret_cast<const char*>(bytes.data() + from), length);
        }
    }
    return !windows.empty() ? windows : macintosh;
}

void VisualizerEditor::scanFontsUnder(const std::string& folder, const std::string& group,
                                      std::vector<FontChoice>& out, int depthLeft) {
    std::error_code ec;
    const std::filesystem::path base = std::filesystem::u8path(folder);
    if (!std::filesystem::is_directory(base, ec)) return;
    for (const auto& entry : std::filesystem::directory_iterator(
             base, std::filesystem::directory_options::skip_permission_denied, ec)) {
        if (entry.is_directory(ec)) {
            if (depthLeft > 0)
                scanFontsUnder(entry.path().u8string(), group, out, depthLeft - 1);
            continue;
        }
        if (!entry.is_regular_file(ec)) continue;
        std::string ext = entry.path().extension().u8string();
        for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (ext != ".ttf" && ext != ".otf" && ext != ".ttc") continue;
        FontChoice choice;
        choice.source = entry.path().u8string();
        choice.group = group;
        // Solo la cabecera y la tabla de nombres: no hace falta la fuente
        // entera para saber como se llama, y en la carpeta del sistema hay
        // cientos.
        std::ifstream file(entry.path(), std::ios::binary);
        std::vector<unsigned char> head(64u * 1024u);
        file.read(reinterpret_cast<char*>(head.data()),
                  static_cast<std::streamsize>(head.size()));
        head.resize(static_cast<std::size_t>(std::max<std::streamsize>(0, file.gcount())));
        choice.label = fontFamilyName(head);
        if (choice.label.empty()) choice.label = entry.path().stem().u8string();
        out.push_back(std::move(choice));
    }
}

void VisualizerEditor::scanSystemFonts() {
    if (m_systemFontsScanned) return;
    m_systemFontsScanned = true;
    m_systemFonts.clear();
#ifdef _WIN32
    // Las de Windows y las que el usuario instalo «solo para mi», que van a
    // su perfil y no a la carpeta del sistema.
    const auto windir=environmentPath("WINDIR"),local=environmentPath("LOCALAPPDATA");
    if(!windir.empty())scanFontsUnder((windir/"Fonts").u8string(),"system",m_systemFonts,0);
    if(!local.empty())scanFontsUnder((local/"Microsoft"/"Windows"/"Fonts").u8string(),"system",m_systemFonts,0);
#endif
    std::sort(m_systemFonts.begin(), m_systemFonts.end(),
              [](const FontChoice& a, const FontChoice& b) {
                  return a.label < b.label || (a.label == b.label && a.source < b.source);
              });
}

void VisualizerEditor::scanSavedFonts() {
    if (m_savedFontsScanned) return;
    m_savedFontsScanned = true;
    m_savedFonts.clear();
    std::error_code ec;
    const std::filesystem::path base = savedFontsRoot();
    if (!std::filesystem::is_directory(base, ec)) return;
    // Un grupo por carpeta traida: el nombre de la carpeta original.
    for (const auto& entry : std::filesystem::directory_iterator(base, ec)) {
        if (!entry.is_directory(ec)) continue;
        scanFontsUnder(entry.path().u8string(), entry.path().filename().u8string(),
                       m_savedFonts, 1);
    }
    std::sort(m_savedFonts.begin(), m_savedFonts.end(),
              [](const FontChoice& a, const FontChoice& b) {
                  return a.group < b.group ||
                         (a.group == b.group && a.label < b.label);
              });
}

void VisualizerEditor::addFontFolder(const std::string& path) {
    if (path.empty() || m_storageRoot.empty()) return;
    // Se rastrea hasta cuatro niveles: un mod tiene `assets/fonts` o
    // `fonts` cerca de la raiz, y mas hondo ya no es una carpeta de fuentes,
    // es un disco entero.
    std::vector<FontChoice> found;
    const std::string group = std::filesystem::u8path(path).filename().u8string();
    scanFontsUnder(path, group.empty() ? "fonts" : group, found, 4);
    if (found.empty()) {
        m_status = uiText("No .ttf/.otf fonts in that folder");
        return;
    }
    // Y SE COPIAN al almacen. Enlazar la carpeta la dejaba como dependencia:
    // habia que volver a elegirla en cada documento, y si se movia, el rotulo
    // se quedaba sin letra. Copiadas, valen para siempre y para todos.
    std::error_code ec;
    const std::filesystem::path target = savedFontsRoot() /
                                         std::filesystem::u8path(found.front().group);
    std::filesystem::create_directories(target, ec);
    std::size_t copied = 0;
    for (const FontChoice& choice : found) {
        const std::filesystem::path from = std::filesystem::u8path(choice.source);
        const std::filesystem::path to = target / from.filename();
        // Una fuente que ya esta, con el mismo tamano, no se vuelve a copiar.
        if (std::filesystem::is_regular_file(to, ec) &&
            std::filesystem::file_size(to, ec) == std::filesystem::file_size(from, ec)) {
            ++copied;
            continue;
        }
        if (std::filesystem::copy_file(from, to,
                                       std::filesystem::copy_options::overwrite_existing, ec))
            ++copied;
    }
    m_savedFontsScanned = false;
    scanSavedFonts();
    m_status = std::string(uiText("Fonts saved")) + ": " + std::to_string(copied) +
               "  (" + savedFontsRoot().u8string() + ")";
}

void VisualizerEditor::syncTextLayers(VisualizerHost& host) {
    if (!host.renderer) return;
    for (Layer& layer : m_layers) {
        if (layer.type != LayerType::Text) continue;
        if (layer.fontSource.empty()) layer.fontSource = m_defaultFont;
        std::ostringstream signature;
        // TODO campo que cambie el dibujo entra en la firma. Si uno falta, se
        // toca la opcion y no pasa nada -la textura vieja sigue siendo
        // «valida»- y parece que el control esta roto.
        signature << layer.text << '\x1f' << layer.fontSource << '\x1f'
                  << std::fixed << std::setprecision(2) << layer.fontSize
                  << '\x1f' << layer.textLetterSpacing
                  << '\x1f' << layer.textAlign
                  << '\x1f' << layer.textFieldWidth
                  << '\x1f' << (layer.textWordWrap ? 1 : 0)
                  << '\x1f' << layer.textBorderStyle
                  << '\x1f' << layer.textBorderSize
                  << '\x1f' << layer.textBorderQuality
                  << '\x1f' << layer.textBorderColor[0]
                  << '\x1f' << layer.textBorderColor[1]
                  << '\x1f' << layer.textBorderColor[2]
                  << '\x1f' << layer.textBorderColor[3]
                  << '\x1f' << layer.textLineHeight << '\x1f' << layer.textBold
                  << '\x1f' << layer.textItalic << '\x1f' << layer.textCase
                  << '\x1f' << (layer.textShadow ? 1 : 0)
                  << '\x1f' << layer.textShadowX << '\x1f' << layer.textShadowY
                  << '\x1f' << layer.textShadowBlur
                  << '\x1f' << layer.textShadowColor[0] << '\x1f' << layer.textShadowColor[1]
                  << '\x1f' << layer.textShadowColor[2] << '\x1f' << layer.textShadowColor[3];
        if (layer.textSignature == signature.str() &&
            host.renderer->dynamicFrameReady(layer.textTexture)) continue;
        if (layer.text.empty() || layer.fontSource.empty()) {
            layer.textSignature = signature.str();
            continue;
        }
        const std::vector<unsigned char> bytes = readFontBytes(host, layer.fontSource);
        if (bytes.empty()) continue;
        TextRasterRequest request;
        request.fontData = bytes.data();
        request.fontSize = bytes.size();
        request.text = applyTextCase(layer.text, layer.textCase);
        request.size = std::clamp(layer.fontSize, 4.0f, 512.0f);
        request.lineHeightScale = std::clamp(layer.textLineHeight, 0.25f, 4.0f);
        request.fauxBoldPx = std::clamp(layer.textBold, 0.0f, 32.0f);
        request.italicShear = std::clamp(layer.textItalic, -0.5f, 0.5f);
        request.dropShadow = layer.textShadow;
        request.shadowX = layer.textShadowX;
        request.shadowY = layer.textShadowY;
        request.shadowBlurPx = std::max(0.0f, layer.textShadowBlur);
        request.shadowColor = argbFromColor(layer.textShadowColor);
        // El relleno se queda BLANCO a proposito: el color del rotulo es el
        // de la capa, que se aplica al dibujar y por eso se puede animar con
        // claves. Teñir aqui lo congelaria en la textura.
        request.fillColor = 0xFFFFFFFFu;
        request.letterSpacing = layer.textLetterSpacing;
        request.align = std::clamp(layer.textAlign, 0, 2);
        request.fieldWidth = std::max(0.0f, layer.textFieldWidth);
        request.wordWrap = layer.textWordWrap;
        request.borderStyle = std::clamp(layer.textBorderStyle, 0, 2);
        // Cero sigue significando «automatico», que es el grosor que llevaba
        // cableado: proporcional al cuerpo, para que un rotulo grande no salga
        // con un filo de pelo.
        request.borderSize = layer.textBorderSize > 0.001f
            ? layer.textBorderSize
            : std::max(1.0f, request.size / 28.0f);
        request.borderQuality = std::max(0.1f, layer.textBorderQuality);
        request.borderColor = argbFromColor(layer.textBorderColor);
        const TextRasterResult raster = rasterizeText(request);
        if (!raster.ok) {
            m_status = uiText("The selected mod font could not rasterize this text");
            continue;
        }
        if (layer.textTexture.empty())
            layer.textTexture = "fml-visualizer-text://" + std::to_string(layer.id);
        if (host.renderer->uploadDynamicFrame(layer.textTexture, raster.bgra.data(),
                                              raster.width, raster.height)) {
            layer.textTextureWidth = raster.width;
            layer.textTextureHeight = raster.height;
            layer.naturalWidth = raster.width;
            layer.naturalHeight = raster.height;
            layer.textSignature = signature.str();
        }
    }
}

void VisualizerEditor::drawToolbar(VisualizerHost& host) {
    if (ImGui::BeginMenuBar()) {
        if (ImGui::BeginMenu(uiText("File"))) {
            if (ImGui::MenuItem(uiText("New visualizer document")))
                newDocument(host);
            // Abrir es lo que convierte esto en un editor de documentos. Antes
            // el unico modo de "cambiar de proyecto" era cambiar de cancion, y
            // eso no es abrir un documento: es perder el que tenias.
            if (ImGui::MenuItem("Inicio / recientes",nullptr,false,!m_export.running)) m_welcomeVisible=true;
            if (ImGui::MenuItem("Abrir archivo .fmlviz...")) requestDocumentOpen();
            if (ImGui::BeginMenu(uiText("Open document"))) {
                const std::vector<fs::path> documents = listDocuments();
                if (documents.empty())
                    ImGui::TextDisabled("%s", uiText("No saved documents yet"));
                for (const fs::path& path : documents) {
                    const std::string name = path.stem().u8string();
                    const bool current = path == m_projectPath;
                    if (ImGui::MenuItem(name.c_str(), nullptr, current) && !current)
                        openDocument(path);
                }
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem(uiText("Audio source..."))) {
                m_pickerInstrumental = m_audioWantsInstrumental;
                m_pickerVocals = m_audioWantsVocals;
                m_audioPickerOpen = true;
            }
            ImGui::Separator();
            if (ImGui::MenuItem(uiText("Save"), "Ctrl+S")) saveProject();
            if (ImGui::MenuItem("Guardar como...", "Ctrl+Shift+S")) requestDocumentSaveAs();
            if (ImGui::MenuItem("Ver carpeta del proyecto",nullptr,false,static_cast<bool>(host.revealPath) && !m_projectPath.empty())) host.revealPath(m_projectPath.parent_path().u8string());
            ImGui::TextDisabled("%s",m_projectPath.u8string().c_str());
            ImGui::Separator();
            if (ImGui::MenuItem(uiText("Export video...")))
                m_exportDialogOpen = true;
            // Directo al mod: el fotograma del cabezal como sprite del stage.
            if (ImGui::MenuItem(uiText("Save frame into the stage..."), nullptr, false,
                                static_cast<bool>(host.saveFrameToStage))) {
                const std::string stem = safeStem(m_documentName);
                std::snprintf(m_stageSaveName.data(), m_stageSaveName.size(), "%s", stem.c_str());
                m_stageSaveOpen = true;
            }
            if (ImGui::MenuItem(uiText("Save a copy"))) {
                // Una copia con sello de tiempo. Es la red de seguridad que se
                // pone A MANO antes de probar algo gordo, y no depende de que
                // el guardado automatico haya pasado por ahi.
                try {
                    static std::atomic<unsigned long long> copySerial{0};
                    const auto keep=viz::persist::suffix(m_projectPath,"."+std::to_string(GetCurrentProcessId())+"-"+
                        std::to_string(GetTickCount64())+"-"+std::to_string(++copySerial)+".copy");
                    const viz::persist::Revision absent;std::string error;
                    if(viz::persist::atomicWrite(keep,serializeDocumentText()+"\n",&absent,error))
                        m_status=uiText("Copy saved next to the document");
                    else m_status=std::string(uiText("Could not save the visualizer project"))+": "+uiText(error.c_str());
                }catch(const std::exception& e){m_status=e.what();}
            }
            if (ImGui::BeginMenu(uiText("Restore a previous save"))) {
                bool any = false;
                for (int slot = 1; slot <= kBackupSlots; ++slot) {
                    const fs::path candidate = backupPath(slot);
                    if (!fs::is_regular_file(candidate)) continue;
                    any = true;
                    char entry[64];
                    std::snprintf(entry, sizeof entry, "%s %d",
                                  uiText("Save before the last"), slot);
                    if (ImGui::MenuItem(entry)) restoreFrom(candidate);
                }
                if (!any)
                    ImGui::TextDisabled("%s", uiText("No previous saves yet"));
                ImGui::EndMenu();
            }
            ImGui::Separator();
            ImGui::TextDisabled("%s", m_projectPath.filename().u8string().c_str());
            ImGui::TextDisabled("%s", m_dirty ? uiText("Unsaved changes")
                                              : uiText("Saved"));
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu(uiText("Edit"))) {
            drawHistoryControls();
            // Con nombre: un paso anonimo obliga a deshacerlo para saber
            // que era, que es justo lo que no quieres cuando dudas.
            const auto named = [](const char* verb,
                                  const std::vector<UndoStep>& stack) {
                std::string out = uiText(verb);
                if (!stack.empty() && !stack.back().label.empty())
                    out += ": " + stack.back().label;
                return out;
            };
            if (ImGui::MenuItem(named("Undo", m_undoStack).c_str(), "Ctrl+Z",
                                false, !m_undoStack.empty())) undo();
            if (ImGui::MenuItem(named("Redo", m_redoStack).c_str(), "Ctrl+Y",
                                false, !m_redoStack.empty())) redo();
            ImGui::Separator();
            const bool layerSelected = m_selected >= 0 &&
                m_selected < static_cast<int>(m_layers.size());
            const bool effectSelected = selectedEffect() != nullptr;
            const bool selected = layerSelected || effectSelected;
            if (ImGui::MenuItem(uiText("Cut"), "Ctrl+X", false, selected)) {
                if (effectSelected) { copySelectedEffect(); deleteSelectedEffect(); }
                else cutSelected();
            }
            if (ImGui::MenuItem(uiText("Copy"), "Ctrl+C", false, selected)) {
                if (effectSelected) copySelectedEffect(); else copySelected();
            }
            if (ImGui::MenuItem(uiText("Paste effect at playhead"), "Ctrl+V",
                                false, m_hasClipboardEffect))
                pasteEffectAt(m_playheadMs);
            if (ImGui::MenuItem(uiText("Paste layer at playhead"), nullptr,
                                false, m_hasClipboardLayer))
                pasteCopiedAt(m_playheadMs);
            if (ImGui::MenuItem(uiText("Duplicate"), "Ctrl+D", false, selected)) {
                if (effectSelected) duplicateSelectedEffect();
                else duplicateSelected();
            }
            if (ImGui::MenuItem(uiText("Delete"), "Supr", false, selected)) {
                if (effectSelected) deleteSelectedEffect(); else removeSelected();
            }
            ImGui::Separator();
            if (ImGui::MenuItem(uiText("Add marker"), "M"))
                addMarker(m_playheadMs);
            if (ImGui::MenuItem(uiText("Import markers from labels...")) &&
                host.requestLabelImport)
                host.requestLabelImport();
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu(uiText("Add"))) {
            if (ImGui::MenuItem(uiText("Video preset wizard"))) {m_presetWizardStep=0;m_presetWizardOpen=true;}
            if (ImGui::MenuItem(uiText("Effects"))) requestEffectBrowser(m_selected<0);
            if (ImGui::MenuItem(uiText("Image...")) && host.requestImageImport)
                host.requestImageImport();
            if (ImGui::MenuItem(uiText("Video...")) && host.requestVideoImport)
                host.requestVideoImport();
            if (ImGui::MenuItem(uiText("Text"))) addText();
            if (ImGui::BeginMenu(uiText("Audio visualizer"))) {
                if (ImGui::MenuItem(uiText("Custom / basic spectrum"))) addSpectrum(0);
                if (ImGui::MenuItem(uiText("CRT oscilloscope"))) addOscilloscope();
                if (ImGui::MenuItem(uiText("Gradient background"))) addGradient();
                ImGui::SeparatorText(uiText("New presets"));
                if (ImGui::MenuItem(uiText("Orbit pulse ring"))) addSpectrum(1);
                if (ImGui::MenuItem(uiText("Neon arc"))) addSpectrum(2);
                if (ImGui::MenuItem(uiText("Mirror ribbon"))) addSpectrum(3);
                if (ImGui::MenuItem(uiText("Double wave"))) addSpectrum(4);
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem(uiText("Note Field"))) addNoteField();
            if (ImGui::MenuItem(uiText("Gameplay source"))) addGameplay();
            if (ImGui::BeginMenu(uiText("Audio track"))) {
                if (m_audioTrackNames.empty())
                    ImGui::TextDisabled("%s", uiText("No audio source connected"));
                for (std::size_t track = 0; track < m_audioTrackNames.size(); ++track) {
                    const std::string& name = m_audioTrackNames[track];
                    if (ImGui::MenuItem(name.c_str()))
                        addAudioTrack(static_cast<int>(track), name);
                }
                ImGui::EndMenu();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Componer")) { drawCompositionActions(); ImGui::EndMenu(); }
        if (ImGui::BeginMenu("Espacio")) {
            if (ImGui::MenuItem("Recursos del documento...")) m_resourceReviewOpen=true;
            if (ImGui::MenuItem("Basico",nullptr,!m_advancedView)) requestAdvancedView(false);
            if (ImGui::MenuItem("Avanzado",nullptr,m_advancedView)) requestAdvancedView(true);
            if (m_advancedView) {
                ImGui::Separator();
                if (ImGui::MenuItem("Piano roll","F7")) m_advancedPane=0;
                if (ImGui::MenuItem("Clips / FX","F8")) m_advancedPane=1;
                if (ImGui::MenuItem("Curvas","F10")) m_advancedPane=2;
                if (ImGui::MenuItem(uiText("Mixer"),"F9")) m_advancedPane=3;
            }
            ImGui::Separator();
            ImGui::MenuItem("Monitor separado",nullptr,&m_detachedMonitor);
            if(!m_advancedView){ImGui::Separator();drawWorkspaceLayouts();}
            ImGui::EndMenu();
        }
        if (m_advancedView && ImGui::BeginMenu("Patterns")) {
            drawPatternActions(host);
            ImGui::EndMenu();
        }
        // EL INTERRUPTOR DE MODO AVANZADO. Lo que habia aqui era un letrero
        // que decia «no es un interruptor», y el usuario pregunto donde estaba
        // el interruptor. Con razon: la vista avanzada se enciende y se apaga.
        // Lo que no cambia es el documento: encenderla no crea nada y
        // apagarla no borra nada -los carriles siguen guardados, solo dejan de
        // dibujarse-.
        {
            const int lanes = static_cast<int>(m_automationClips.size());
            char badge[96];
            if (m_advancedView && lanes > 0)
                std::snprintf(badge, sizeof badge, "%s  %d", uiText("Advanced"), lanes);
            else
                std::snprintf(badge, sizeof badge, "%s",
                              m_advancedView ? uiText("Advanced") : uiText("Basic"));
            const float width = ImGui::CalcTextSize(badge).x + 18.0f;
            ImGui::SameLine(std::max(ImGui::GetCursorPosX() + 8.0f,
                                     ImGui::GetWindowContentRegionMax().x - width));
            if (m_advancedView)
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.55f, 0.88f, 1.0f, 1.0f));
            else
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.62f, 0.66f, 0.74f, 1.0f));
            if (ImGui::SmallButton(badge)) {
                requestAdvancedView(!m_advancedView);
            }
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered()) {
                ImGui::BeginTooltip();
                if (m_advancedView) {
                    ImGui::TextWrapped("Espacio avanzado: playlist, piano roll, curvas y monitor independiente.");
                    ImGui::Text("%s: %d", uiText("Automation lanes"), lanes);
                    if (!m_triggerLanes.empty())
                        ImGui::Text("%s: %d", uiText("Trigger lanes"),
                                    static_cast<int>(m_triggerLanes.size()));
                    ImGui::Separator();
                    ImGui::TextDisabled("%s", uiText(
                        "Click to go back to basic. The lanes stay in the document; "
                        "they just stop being drawn."));
                } else {
                    ImGui::Text("%s", uiText("Basic mode."));
                    if (lanes > 0)
                        ImGui::Text("%s: %d", uiText("Automation lanes hidden"), lanes);
                    ImGui::Separator();
                    ImGui::TextWrapped("Cambiar al espacio avanzado. Tus clips y recursos permanecen; aparecen herramientas de patterns y automatizacion.");
                }
                ImGui::EndTooltip();
            }
        }
        ImGui::EndMenuBar();
    }

    // Identidad del documento, primero: saber que estas editando es lo primero
    // que un editor tiene que decirte.
    ImGui::SetNextItemWidth(std::clamp(ImGui::GetContentRegionAvail().x*.22f,120.0f,210.0f));
    std::string documentName = inputBuffer(m_documentName, 128);
    if (ImGui::InputText("##document-name", documentName.data(), documentName.size())) {
        m_documentName.assign(documentName.c_str());
        markDirty();
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", uiText("Visualizer document name"));
    ImGui::SameLine();
    const std::string audioButton=m_audioLabel.empty() ? uiText("+ Audio") : m_audioLabel;
    if (ImGui::Button((audioButton+"###viz-audio-picker").c_str(),ImVec2(130,0))) {
        m_pickerInstrumental = m_audioWantsInstrumental;
        m_pickerVocals = m_audioWantsVocals;
        m_audioPickerOpen = true;
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s\n%s",m_audioLabel.c_str(),uiText(
            "The audio belongs to this document and plays on the visualizer's "
            "own player. Choosing it here does not change what the rest of FML "
            "has open."));
    const auto divider = [](float requiredWidth) {
        const float right=ImGui::GetCursorScreenPos().x+ImGui::GetContentRegionAvail().x;
        if(right-ImGui::GetItemRectMax().x>=requiredWidth+24) {
            ImGui::SameLine(); ImGui::TextDisabled("|"); ImGui::SameLine();
        }
    };
    divider(310);

    // --- transporte ---------------------------------------------------------
    const bool isPlaying = host.playing && host.playing();
    if (ImGui::Button(uiText("|<"))) { if (host.seek) seekTimeline(host,0.0); }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", uiText("Back to start"));
    ImGui::SameLine();
    if (ImGui::Button(isPlaying ? uiText("Pause") : uiText("Play"))) {
        if (host.togglePlay) host.togglePlay();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", uiText("Space"));
    ImGui::SameLine();
    const double current = host.positionMs ? host.positionMs() : 0.0;
    ImGui::Text("%s / %s", formatTime(current).c_str(), formatTime(m_durationMs).c_str());

    // --- herramientas -------------------------------------------------------
    ImGui::Separator();
    if (toolButton("V", m_tool == Tool::Select,
                   uiText("Select and move  (V)"))) m_tool = Tool::Select;
    ImGui::SameLine();
    if (toolButton("C", m_tool == Tool::Cut,
                   uiText("Scissors: click a clip to split it there  (C)")))
        m_tool = Tool::Cut;
    ImGui::SameLine();
    if (toolButton("H", m_tool == Tool::Hand,
                   uiText("Hand: drag the timeline horizontally  (H)")))
        m_tool = Tool::Hand;
    ImGui::SameLine();
    if (toolButton("Z", m_tool == Tool::Zoom,
                   uiText("Zoom: click to zoom in; Alt+click to zoom out  (Z)")))
        m_tool = Tool::Zoom;
    ImGui::SameLine();
    if(toolButton("SLIP",m_tool==Tool::Slip,uiText("Slip: drag source content without moving the clip window (Y)")))m_tool=Tool::Slip;
    ImGui::SameLine();
    if(toolButton("ROLL",m_tool==Tool::Roll,uiText("Roll: drag the shared cut between adjacent clips (R)")))m_tool=Tool::Roll;
    ImGui::SameLine();
    const bool hasLayer = m_selected >= 0 &&
                          m_selected < static_cast<int>(m_layers.size());
    ImGui::BeginDisabled(!hasLayer);
    if (toolButton("S", false, uiText("Split the selection at the playhead  (S)")))
        splitLayerAt(m_selected, static_cast<float>(current));
    ImGui::SameLine();
    if (toolButton("[", false, uiText("Trim the start to the playhead  (Q)")))
        trimSelectedTo(static_cast<float>(current), true);
    ImGui::SameLine();
    if (toolButton("]", false, uiText("Trim the end to the playhead  (W)")))
        trimSelectedTo(static_cast<float>(current), false);
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (toolButton("+M", false, uiText("Add a document marker  (M)")))
        addMarker(static_cast<float>(current));

    // --- historial ----------------------------------------------------------
    divider(120);
    ImGui::BeginDisabled(m_undoStack.empty());
    if (ImGui::Button(uiText("Undo"))) undo();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Ctrl+Z%s", m_undoStack.empty() ||
            m_undoStack.back().label.empty() ? ""
            : ("  -  " + std::string(uiText(m_undoStack.back().label))).c_str());
    ImGui::SameLine();
    ImGui::BeginDisabled(m_redoStack.empty());
    if (ImGui::Button(uiText("Redo"))) redo();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Ctrl+Y");

    // --- vista --------------------------------------------------------------
    // Lo que se toca una vez y se olvida no merece sitio fijo en la barra.
    divider(60);
    if (ImGui::Button(uiText("View"))) ImGui::OpenPopup("##view-settings");
    anchorNextPopup();
    if (ImGui::BeginPopup("##view-settings")) {
        ImGui::SetNextItemWidth(190.0f);
        ImGui::SliderFloat(uiText("Timeline zoom"), &m_timelineZoom,
                           minTimelineZoom(), 24.0f, "%.3fx",ImGuiSliderFlags_Logarithmic);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText("Ctrl + wheel over the timeline"));
        ImGui::Checkbox(uiText("Follow playhead"), &m_followPlayhead);
        ImGui::SeparatorText(uiText("Timeline snapping"));
        ImGui::Checkbox(uiText("Enable timeline snap"), &m_snapToGrid);
        if (m_snapToGrid) {
            // Los elementos de un Combo no pasan por el wrapper: uno a uno.
            const char* grids[] = {uiText("Frames"), uiText("Seconds"), uiText("Beat"), uiText("1/2 beat"),
                                   uiText("1/4 beat"), uiText("FNF step")};
            int grid = static_cast<int>(m_timelineGrid);
            ImGui::SetNextItemWidth(150.0f);
            if (ImGui::Combo(uiText("Grid"), &grid, grids, 6))
                m_timelineGrid = static_cast<TimelineGrid>(std::clamp(grid, 0, 5));
            if (m_timelineGrid == TimelineGrid::Frames) {
                ImGui::SetNextItemWidth(120.0f);
                ImGui::DragFloat(uiText("Frame rate"), &m_timelineFps,
                                 1.0f, 1.0f, 240.0f, "%.2f fps");
            }
            ImGui::Checkbox(uiText("Time grid"), &m_snapToTimeGrid);
            ImGui::Checkbox(uiText("Clip edges"), &m_snapToClipEdges);
            ImGui::Checkbox(uiText("Markers and FNF events"), &m_snapToMarkers);
            ImGui::Checkbox(uiText("Playhead"), &m_snapToPlayhead);
            ImGui::Checkbox(uiText("Keyframes"), &m_snapToKeyframes);
            ImGui::TextDisabled("%s", uiText(
                "Export In/Out and the document edges always attract."));
            ImGui::SetNextItemWidth(120.0f);
            ImGui::SliderFloat(uiText("Magnet distance"), &m_snapPixels,
                               3.0f, 24.0f, "%.0f px");
        }
        ImGui::Checkbox(uiText("Ripple edit (same track)"), &m_rippleEditing);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "When a clip is removed or its end is trimmed, later clips on the same channel close or open the gap."));
        ImGui::SeparatorText(uiText("Canvas snapping"));
        ImGui::Checkbox(uiText("Snap on canvas"), &m_canvasSnap);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "Independent from the beat snap. Hold Alt to bypass it while dragging."));
        if (m_canvasSnap) {
            ImGui::SetNextItemWidth(120.0f);
            ImGui::SliderFloat("Atraccion de guias",&m_canvasSnapDistance,1.0f,12.0f,"%.0f px pantalla");
            ImGui::Checkbox("Ajustar tambien a rejilla",&m_canvasGridSnap);
            ImGui::SetNextItemWidth(120.0f);
            ImGui::DragFloat(uiText("Grid"), &m_canvasSnapStep, 1.0f, 1.0f,
                             256.0f, "%.0f px");
        }
        ImGui::SeparatorText(uiText("Waveform"));
        ImGui::Checkbox(uiText("Show waveform"), &m_waveVisible);
        int style = static_cast<int>(m_waveStyle);
        const char* styles[] = {uiText("Mirror"), uiText("Bars"), uiText("Filled"), uiText("Line")};
        ImGui::SetNextItemWidth(150.0f);
        if (ImGui::Combo(uiText("Style"), &style, styles, 4))
            m_waveStyle = static_cast<WaveStyle>(std::clamp(style, 0, 3));
        ImGui::SetNextItemWidth(150.0f);
        ImGui::SliderFloat(uiText("Gain"), &m_waveGain, 0.2f, 4.0f, "%.2fx");
        // El detalle cambia cuantos picos se piden al audio, no como se dibujan:
        // subirlo en una cancion larga cuesta memoria y no siempre se ve mejor.
        ImGui::SetNextItemWidth(150.0f);
        if (ImGui::SliderFloat(uiText("Detail"), &m_waveDetail,
                               200.0f, 6000.0f, "%.0f"))
            refreshAudioPeaks(host);
        ImGui::ColorEdit3(uiText("Color"), m_waveColor.data());
        ImGui::EndPopup();
    }
    divider(60);
    if (ImGui::Button(uiText("Save"))) saveProject();
    divider(220);
    if(ImGui::Button("Guardar como...")) requestDocumentSaveAs();
    ImGui::SameLine();
    ImGui::BeginDisabled(!host.revealPath || m_projectPath.empty());
    if(ImGui::Button("Ver carpeta")) host.revealPath(m_projectPath.parent_path().u8string());
    ImGui::EndDisabled();
    if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s",m_projectPath.u8string().c_str());
    divider(180);
    const float statusWidth=std::max(40.0f,ImGui::GetContentRegionAvail().x);
    const ImVec2 statusAt=ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##viz-toolbar-status",ImVec2(statusWidth,ImGui::GetFrameHeight()));
    auto* statusDraw=ImGui::GetWindowDrawList();
    statusDraw->PushClipRect(statusAt,ImVec2(statusAt.x+statusWidth,statusAt.y+ImGui::GetFrameHeight()),true);
    statusDraw->AddText(ImVec2(statusAt.x,statusAt.y+ImGui::GetStyle().FramePadding.y),
        m_dirty ? IM_COL32(255,190,65,255) : IM_COL32(150,155,165,255),
        ((m_dirty ? "* " : "")+std::string(uiText(m_status))).c_str());
    statusDraw->PopClipRect();
    if(ImGui::IsItemHovered()) ImGui::SetTooltip("%s",uiText(m_status));
    ImGui::Separator();
}

// Un solo menu contextual para la capa, usado desde la jerarquia y desde el
// timeline. Que el click derecho haga lo mismo en los dos sitios es la mitad de
// la sensacion de que el programa responde igual en todas partes.
void VisualizerEditor::drawLayerContextMenu(int index) {
    if (index < 0 || index >= static_cast<int>(m_layers.size())) return;
    Layer& layer = m_layers[static_cast<std::size_t>(index)];
    if(m_multiLayers.size()>1 && isLayerIdMultiSelected(layer.id)) {drawMultiLayerContextMenu();return;}
    if (m_selected != index) selectLayer(index);
    if(layerEditingLocked(layer.id)) {
        ImGui::TextDisabled("%s",uiText("This layer is locked, directly or by its parent group."));
        if(!layerEditingLocked(layer.parentGroupId) && ImGui::MenuItem(uiText("Unlock"))) {layer.locked=false;markDirty();}
        return;
    }
    drawEditorClipActions(layer.id);
    if(ImGui::MenuItem(uiText("Rename..."),"F2")) requestLayerRename(layer.id);
    if(drawCompoundActions(layer.id)) return;
    if(ImGui::MenuItem(uiText("Create group..."))) requestGroupDialog(true);
    if(ImGui::MenuItem(uiText("Move to group..."))) requestGroupDialog(false);
    drawLayerKeyActions(layer.id);
    if(layer.type==LayerType::Group && !layer.compound && ImGui::MenuItem(uiText("Ungroup"))) {ungroupSelected();return;}
    if (ImGui::MenuItem(uiText("Split at playhead"), "S")) {
        splitLayerAt(index, m_playheadMs); return;
    }
    if (ImGui::MenuItem(uiText("Cut"), "Ctrl+X")) { cutSelected(); return; }
    if (ImGui::MenuItem(uiText("Copy"), "Ctrl+C")) copySelected();
    if (ImGui::MenuItem(uiText("Paste at playhead"), "Ctrl+V", false,
                        m_hasClipboardLayer))
        { pasteCopiedAt(m_playheadMs); return; }
    if (ImGui::MenuItem(uiText("Duplicate"), "Ctrl+D")) { duplicateSelected(); return; }
    if (ImGui::MenuItem(uiText("Delete"), "Supr")) { removeSelected(); return; }
    // Las claves del clip: las seleccionadas, o todas. Solo cuando las hay.
    if (keyCountOf(layer.id, -1) > 0) {
        ImGui::Separator();
        if (!m_selectedKeys.empty() &&
            ImGui::MenuItem(uiText("Delete selected keyframes")))
            deleteSelectedKeys();
        char all[96];
        std::snprintf(all, sizeof all, "%s (%d)", uiText("Delete all keyframes"),
                      keyCountOf(layer.id, -1));
        if (ImGui::MenuItem(all)) deleteAllKeysOf(layer.id, -1);
    }
    ImGui::Separator();
    if (ImGui::MenuItem(uiText("Bring forward"))) { moveSelected(1); return; }
    if (ImGui::MenuItem(uiText("Send backward"))) { moveSelected(-1); return; }
    if (ImGui::BeginMenu("Alinear / distribuir")) { drawCompositionActions(); ImGui::EndMenu(); }
    ImGui::Separator();
    if (ImGui::MenuItem(uiText("Visible"), nullptr, layer.visible)) {
        layer.visible = !layer.visible;
        markDirty();
    }
    if (ImGui::MenuItem(uiText("Locked"), nullptr, layer.locked)) {
        layer.locked = !layer.locked;
        markDirty();
    }
    ImGui::Separator();
    // Recortar al cabezal: el gesto con el que se ajusta la entrada y la
    // salida de un clip sin tocar numeros.
    if (ImGui::MenuItem(uiText("Trim start to playhead"), "Q"))
        trimSelectedTo(m_playheadMs, true);
    if (ImGui::MenuItem(uiText("Trim end to playhead"), "W"))
        trimSelectedTo(m_playheadMs, false);
    if (ImGui::MenuItem(uiText("Span the whole document"))) {
        setLayerStart(layer, 0.0f);
        layer.endMs = static_cast<float>(m_durationMs);
        markDirty();
    }
    ImGui::Separator();
    if (ImGui::MenuItem(uiText("Center on canvas"))) {
        placeLayerPosition(layer,m_canvasWidth*.5f,m_canvasHeight*.5f,m_playheadMs);
    }
    if (ImGui::BeginMenu(uiText("Move to channel"))) {
        for (int channel = 0; channel < static_cast<int>(m_channels.size()); ++channel) {
            if (ImGui::MenuItem(m_channels[static_cast<std::size_t>(channel)].name.c_str(),
                                nullptr, layer.channel == channel)) {
                layer.channel = channel;
                markDirty();
            }
        }
        ImGui::EndMenu();
    }
    ImGui::Separator();
    if (ImGui::MenuItem(uiText("Add marker at playhead"), "M"))
        addMarker(m_playheadMs);
    if (ImGui::MenuItem(uiText("Open keyframe editor")))
        m_keyframeEditorOpen = true;
}


void VisualizerEditor::drawHierarchy(VisualizerHost& host) {
    const auto addDroppedEffect = [&](EffectType type, int targetLayer,
                                      float requestedAt) {
        const bool master = targetLayer < 0 || effectMasterOnly(type);
        float start = std::clamp(requestedAt, 0.0f,
                                 static_cast<float>(m_durationMs));
        float endLimit = static_cast<float>(m_durationMs);
        if (!master) {
            if (targetLayer >= static_cast<int>(m_layers.size())) return;
            Layer& owner = m_layers[static_cast<std::size_t>(targetLayer)];
            if (owner.locked) {
                m_status = uiText("Unlock the layer before adding an effect");
                return;
            }
            start = std::clamp(start, owner.startMs,
                               std::max(owner.startMs, owner.endMs - kMinimumClipMs));
            endLimit = owner.endMs;
        }
        const float beat = static_cast<float>(std::max(1.0,
            sourceBeatLengthMs(start)));
        (void)beat;
        const float end = std::min(endLimit, start + kDefaultEffectMs);
        if (master) {
            m_selected = -1;
            m_selectedChannel = -1;
            m_selectedMarker = -1;
            m_masterTimelineExpanded = true;
            addEffectTo(m_masterEffects, type, start,
                        std::max(start + kMinimumClipMs, end));
            if (targetLayer >= 0 && effectMasterOnly(type))
                m_status = uiText("Post effect routed to MASTER");
        } else {
            selectLayer(targetLayer);
            Layer& owner = m_layers[static_cast<std::size_t>(targetLayer)];
            owner.timelineExpanded = true;
            addEffectTo(owner.effects, type, start,
                        std::min(endLimit,
                            std::max(start + kMinimumClipMs, end)));
        }
    };
    if (ImGui::BeginTabBar("##visualizer-left-tabs")) {
        // En avanzado, la lista de patterns es la primera pestana y se pide
        // al entrar: es el pincel de la playlist, no un menu escondido.
        if (m_advancedView) {
            const bool requested=m_patternsTabRequested;
            m_patternsTabRequested=false;
            if (ImGui::BeginTabItem("Patterns",nullptr,requested ? ImGuiTabItemFlags_SetSelected : 0)) {
                drawPatternList(host); ImGui::EndTabItem();
            }
        }
        if(ImGui::BeginTabItem("Medios")) { drawMediaLibrary(host); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem(uiText("Mod Library"))) {
            // DOS BOTONES DONDE HABIA OCHO, y no por contarlos: los ocho
            // mezclaban dos cosas que no son la misma. «Importar imagen» trae
            // un fichero de tu disco; «Anadir espectro» crea una capa que no
            // existe en ninguna parte. Tenerlos en la misma fila obliga a leer
            // los ocho para encontrar el que hace lo que quieres.
            //
            // Ahora: TRAER esta a la izquierda y CREAR a la derecha.
            if (ImGui::Button(uiText("Import")) && host.requestMediaImport)
                host.requestMediaImport();
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", uiText(
                    "Video, audio and images. Each file goes where it belongs; "
                    "anything else is named instead of dropped."));
            ImGui::SameLine(0.0f, 1.0f);
            // La flecha, como en cualquier editor: el boton hace lo normal y
            // la flecha ofrece lo concreto. Quien ya sabe que busca un video no
            // tiene que ver imagenes en el dialogo.
            // La flecha es un GLIFO, no prosa: no pasa por el traductor.
            if (ImGui::SmallButton("v##import-kind"))
                ImGui::OpenPopup("##visualizer-import-kind");
            anchorNextPopup();
            if (ImGui::BeginPopup("##visualizer-import-kind")) {
                if (ImGui::MenuItem(uiText("Video...")) && host.requestVideoImport)
                    host.requestVideoImport();
                if (ImGui::MenuItem(uiText("Image...")) && host.requestImageImport)
                    host.requestImageImport();
                if (ImGui::MenuItem(uiText("Audio...")) && host.requestAudioImport)
                    host.requestAudioImport();
                if (ImGui::MenuItem(uiText("DAW labels...")) && host.requestLabelImport)
                    host.requestLabelImport();
                ImGui::EndPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button(uiText("Add")))
                ImGui::OpenPopup("##visualizer-add-layer");
            anchorNextPopup();
            if (ImGui::BeginPopup("##visualizer-add-layer")) {
                if (ImGui::MenuItem(uiText("Effects"))) requestEffectBrowser(m_selected<0);
                if (ImGui::MenuItem(uiText("Text"))) addText();
                if (ImGui::MenuItem(uiText("Gradient background"))) addGradient();
                ImGui::Separator();
                if (ImGui::MenuItem(uiText("Audio spectrum"))) addSpectrum();
                if (ImGui::MenuItem(uiText("CRT oscilloscope"))) addOscilloscope();
                if (ImGui::MenuItem(uiText("Note field"))) addNoteField();
                ImGui::Separator();
                if (ImGui::MenuItem(uiText("Link Song Lab output"))) addGameplay();
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("%s", uiText(
                        "Optional external link. The visualizer document and its FNF source do not follow Song Lab."));
                ImGui::EndPopup();
            }
            ImGui::Separator();

            const VisualizerAssetKind kinds[] = {
                VisualizerAssetKind::Stage, VisualizerAssetKind::Character,
                VisualizerAssetKind::Image, VisualizerAssetKind::Font,
                VisualizerAssetKind::Effect,
            };
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::InputTextWithHint("##mod-library-search", uiText("Search the whole mod..."),
                                     m_librarySearch.data(), m_librarySearch.size());
            const char* kindPreview = m_libraryKindFilter < 0
                ? uiText("All asset types")
                : assetKindName(kinds[static_cast<std::size_t>(
                    std::clamp(m_libraryKindFilter, 0, 4))]);
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::BeginCombo("##mod-library-kind", kindPreview)) {
                if (ImGui::Selectable(uiText("All asset types"),
                                      m_libraryKindFilter < 0))
                    m_libraryKindFilter = -1;
                for (int kind = 0; kind < 5; ++kind) {
                    const bool selected = m_libraryKindFilter == kind;
                    if (ImGui::Selectable(assetKindName(kinds[kind]), selected))
                        m_libraryKindFilter = kind;
                    if (selected) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
            ImGui::BeginDisabled(m_audioSongId.empty());
            ImGui::Checkbox(uiText("Only assets used by this source"),
                            &m_librarySourceOnly);
            ImGui::EndDisabled();
            if (m_audioSongId.empty()) m_librarySourceOnly = false;
            const std::string libraryQuery = lowerAscii(m_librarySearch.data());
            const auto passesLibraryFilter = [&](const VisualizerAsset& asset) {
                if (m_librarySourceOnly && !asset.inSourceSong) return false;
                if (m_libraryKindFilter >= 0 &&
                    asset.kind != kinds[static_cast<std::size_t>(
                        std::clamp(m_libraryKindFilter, 0, 4))]) return false;
                if (libraryQuery.empty()) return true;
                const std::string haystack = lowerAscii(
                    asset.label + "\n" + asset.id + "\n" + asset.group + "\n" + asset.source);
                return haystack.find(libraryQuery) != std::string::npos;
            };
            int visibleAssets = 0;
            for (const VisualizerAsset& asset : m_modAssets)
                if (passesLibraryFilter(asset)) ++visibleAssets;
            ImGui::TextDisabled("%d / %zu %s", visibleAssets, m_modAssets.size(),
                                uiText("assets"));
            ImGui::Separator();
            for (const VisualizerAssetKind kind : kinds) {
                int count = 0;
                for (const VisualizerAsset& asset : m_modAssets)
                    if (asset.kind == kind && passesLibraryFilter(asset)) ++count;
                if (count == 0) continue;
                char heading[96];
                std::snprintf(heading, sizeof heading, "%s (%d)", assetKindName(kind), count);
                if (!ImGui::TreeNode(heading)) continue;
                for (std::size_t index = 0; index < m_modAssets.size(); ++index) {
                    const VisualizerAsset& asset = m_modAssets[index];
                    if (asset.kind != kind || !passesLibraryFilter(asset)) continue;
                    ImGui::PushID(static_cast<int>(index));
                    const bool activated = ImGui::Selectable(
                        asset.label.c_str(), m_libraryAsset == static_cast<int>(index),
                        ImGuiSelectableFlags_AllowDoubleClick);
                    // Arrastrar desde la lista. El doble clic sigue anadiendo
                    // al centro, que es lo rapido cuando no te importa donde.
                    if (ImGui::BeginPopupContextItem("##asset-context")) {
                        ImGui::TextDisabled("%s", asset.label.c_str());
                        ImGui::Separator();
                        if (ImGui::MenuItem(uiText("Add to canvas")))
                            addModAsset(asset);
                        if (asset.kind == VisualizerAssetKind::Character &&
                            ImGui::MenuItem(uiText("Add and link to notes"))) {
                            addModAsset(asset);
                            if (m_selected >= 0) {
                                m_layers[static_cast<std::size_t>(m_selected)]
                                    .noteLinked = true;
                                markDirty();
                            }
                        }
                        ImGui::Separator();
                        for (int channelIndex = 0; channelIndex < 4; ++channelIndex) {
                            char entry[64];
                            std::snprintf(entry, sizeof entry, "%s %s",
                                          uiText("Add to"),
                                          m_channels[static_cast<std::size_t>(
                                              channelIndex)].name.c_str());
                            if (ImGui::MenuItem(entry))
                                dropModAsset(host, asset, -1.0f, -1.0f, channelIndex);
                        }
                        ImGui::EndPopup();
                    }
                    if (ImGui::BeginDragDropSource()) {
                        const int payload = static_cast<int>(index);
                        ImGui::SetDragDropPayload(kAssetPayload, &payload,
                                                  sizeof payload);
                        ImGui::TextUnformatted(asset.label.c_str());
                        ImGui::TextDisabled("%s", uiText(
                            "Drop on the canvas to place it, or on a channel"));
                        ImGui::EndDragDropSource();
                    }
                    if (activated) {
                        if (m_libraryAsset != static_cast<int>(index)) {
                            m_libraryAsset = static_cast<int>(index);
                            m_libraryAnimation = 0;
                        }
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                            addModAsset(asset);
                    }
                    if (ImGui::IsItemHovered()) {
                        ImGui::BeginTooltip();
                        ImGui::TextUnformatted(asset.label.c_str());
                        if (!asset.source.empty()) ImGui::TextDisabled("%s", asset.source.c_str());
                        ImGui::TextDisabled("%s", uiText("Double-click to add or assign"));
                        ImGui::EndTooltip();
                    }
                    ImGui::PopID();
                }
                ImGui::TreePop();
            }
            if (m_libraryAsset >= 0 &&
                m_libraryAsset < static_cast<int>(m_modAssets.size())) {
                const VisualizerAsset& asset =
                    m_modAssets[static_cast<std::size_t>(m_libraryAsset)];
                ImGui::SeparatorText(uiText("Asset preview"));
                ImGui::TextUnformatted(asset.label.c_str());
                if (asset.kind == VisualizerAssetKind::Character) {
                    if (!asset.animations.empty()) {
                        m_libraryAnimation = std::clamp(m_libraryAnimation, 0,
                            static_cast<int>(asset.animations.size()) - 1);
                        const char* preview =
                            asset.animations[static_cast<std::size_t>(m_libraryAnimation)]
                                .name.c_str();
                        if (ImGui::BeginCombo(uiText("Animation"), preview)) {
                            for (int animation = 0;
                                 animation < static_cast<int>(asset.animations.size());
                                 ++animation) {
                                const bool selected = animation == m_libraryAnimation;
                                if (ImGui::Selectable(
                                        asset.animations[static_cast<std::size_t>(animation)]
                                            .name.c_str(), selected))
                                    m_libraryAnimation = animation;
                                if (selected) ImGui::SetItemDefaultFocus();
                            }
                            ImGui::EndCombo();
                        }
                        const VisualizerAnimation& animation =
                            asset.animations[static_cast<std::size_t>(m_libraryAnimation)];
                        const int frameCount = std::max(1, animation.frameCount);
                        const int frame = static_cast<int>(ImGui::GetTime() *
                            std::max(1, animation.fps)) % frameCount;
                        const VisualizerFrame shown = host.characterFrame
                            ? host.characterFrame(asset.id, animation.name, frame)
                            : VisualizerFrame{};
                        const ImVec2 previewAt = ImGui::GetCursorScreenPos();
                        const ImVec2 previewSize(
                            std::max(80.0f, ImGui::GetContentRegionAvail().x), 150.0f);
                        ImGui::InvisibleButton("##character-library-preview", previewSize);
                        ImDrawList* draw = ImGui::GetWindowDrawList();
                        draw->AddRectFilled(previewAt,
                            ImVec2(previewAt.x + previewSize.x, previewAt.y + previewSize.y),
                            IM_COL32(20, 23, 30, 255), 4.0f);
                        if (shown.valid && host.renderer) {
                            const GlRenderer::PreviewImage texture =
                                host.renderer->previewImage(shown.source);
                            if (texture.ok) {
                                const float fit = std::min(
                                    (previewSize.x - 18.0f) / std::max(1.0f, shown.width),
                                    (previewSize.y - 18.0f) / std::max(1.0f, shown.height));
                                const ImVec2 half(shown.width * fit * 0.5f,
                                                  shown.height * fit * 0.5f);
                                const ImVec2 center(previewAt.x + previewSize.x * 0.5f +
                                                    shown.offsetX * fit,
                                                    previewAt.y + previewSize.y * 0.5f +
                                                    shown.offsetY * fit);
                                ImVec2 tl(shown.uv0x, shown.uv0y), tr(shown.uv1x, shown.uv0y);
                                ImVec2 br(shown.uv1x, shown.uv1y), bl(shown.uv0x, shown.uv1y);
                                if (shown.rotated) {
                                    tl = {shown.uv1x, shown.uv0y};
                                    tr = {shown.uv1x, shown.uv1y};
                                    br = {shown.uv0x, shown.uv1y};
                                    bl = {shown.uv0x, shown.uv0y};
                                }
                                if (shown.flipX) { std::swap(tl, tr); std::swap(bl, br); }
                                if (shown.flipY) { std::swap(tl, bl); std::swap(tr, br); }
                                draw->AddImageQuad(
                                    ImTextureRef(static_cast<ImTextureID>(texture.texture)),
                                    {center.x - half.x, center.y - half.y},
                                    {center.x + half.x, center.y - half.y},
                                    {center.x + half.x, center.y + half.y},
                                    {center.x - half.x, center.y + half.y}, tl, tr, br, bl);
                            }
                        } else {
                            draw->AddText({previewAt.x + 10.0f, previewAt.y + 10.0f},
                                IM_COL32(190, 196, 210, 255),
                                uiText("This animation format needs the live gameplay source."));
                        }
                        if (ImGui::Button(uiText("Add character clip"))) addModAsset(asset);
                        ImGui::SameLine();
                        if (ImGui::Button(uiText("Add and link to notes"))) {
                            addModAsset(asset);
                            if (m_selected >= 0) {
                                m_layers[static_cast<std::size_t>(m_selected)].noteLinked = true;
                                markDirty();
                            }
                        }
                    } else {
                        ImGui::TextDisabled("%s", uiText("No declared animations"));
                    }
                } else if (asset.kind == VisualizerAssetKind::Stage) {
                    ImGui::TextWrapped("%s", uiText(
                        "This stage is indexed and rendered independently from Song Lab, with its declarative camera, order and sprites."));
                    if (ImGui::Button(uiText("Add stage scene"))) addModAsset(asset);
                } else if (ImGui::Button(uiText("Add selected asset"))) {
                    addModAsset(asset);
                }
            }
            if (!m_eventMarkers.empty() && ImGui::TreeNode(uiText("Song events (read-only)"))) {
                for (std::size_t index = 0; index < m_eventMarkers.size(); ++index) {
                    const VisualizerEventMarker& marker = m_eventMarkers[index];
                    ImGui::PushID(static_cast<int>(index));
                    const std::string label = formatTime(marker.timeMs) + "  " + marker.name;
                    if (ImGui::Selectable(label.c_str())) {
                        if (host.seek) seekTimeline(host,marker.timeMs);
                    }
                    if (ImGui::IsItemHovered()) {
                        ImGui::BeginTooltip();
                        ImGui::Text("%s", marker.name.c_str());
                        ImGui::TextDisabled("%s", marker.global ? uiText("Global event")
                                                               : uiText("Local event"));
                        if (!marker.source.empty()) ImGui::TextDisabled("%s", marker.source.c_str());
                        ImGui::EndTooltip();
                    }
                    ImGui::PopID();
                }
                ImGui::TreePop();
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(uiText("Effects"),nullptr,m_effectTabRequested ? ImGuiTabItemFlags_SetSelected : 0)) {
            m_effectTabRequested=false;
            drawEffectLibrary(host);
            ImGui::EndTabItem();
        }
        const ImGuiTabItemFlags layerTabFlags = !m_leftTabInitialized
            ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
        if (ImGui::BeginTabItem(uiText("Layers"), nullptr, layerTabFlags)) {
            m_leftTabInitialized = true;
            drawLayerPanel(host);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

void VisualizerEditor::drawInspector(VisualizerHost& host) {
    captureKeyboardArea(viz::VisualKeyArea::Inspector);
    drawAnimationStateLegend();
    bool forceInspectorTab=false;
    const int owner=m_selected>=0 && m_selected<static_cast<int>(m_layers.size()) ? m_layers[m_selected].id : -1;
    if (owner!=m_inspectorOwner) {
        m_inspectorOwner=owner; m_inspectorTab=0; forceInspectorTab=true;
        // Un personaje, un rotulo o un espectro se eligen para tocar SU
        // panel, no el transform: la pestana de su tipo se abre sola.
        if (owner>=0) switch (m_layers[m_selected].type) {
            case LayerType::Character: case LayerType::Text: case LayerType::Spectrum:
            case LayerType::NoteField: case LayerType::Stage: case LayerType::Gradient:
            case LayerType::Oscilloscope: m_inspectorTab=5; break;
            default: break;
        }
        if(owner>=0 && (m_layers[m_selected].audioGroup || m_layers[m_selected].type==LayerType::Audio)) m_inspectorTab=2;
        else if(owner>=0 && m_layers[m_selected].mask.mode)m_inspectorTab=6;
    }
    if (m_selectedEffectId!=m_inspectorEffect) {
        m_inspectorEffect=m_selectedEffectId;
        if (m_selectedEffectId>=0) { m_inspectorTab=4; forceInspectorTab=true; }
    }
    if (m_keyframeEditorOpen) { m_inspectorTab=3; forceInspectorTab=true; }
    ImGui::TextUnformatted(uiText("Inspector"));
    ImGui::Separator();
    if (m_selected < 0 || m_selected >= static_cast<int>(m_layers.size())) {
        if (m_selectedMarker >= 0 &&
            m_selectedMarker < static_cast<int>(m_markers.size())) {
            TimelineMarker& marker =
                m_markers[static_cast<std::size_t>(m_selectedMarker)];
            ImGui::TextUnformatted(uiText("Document marker"));
            std::string markerName = inputBuffer(marker.name, 256);
            if (ImGui::InputText(uiText("Name"), markerName.data(), markerName.size())) {
                marker.name.assign(markerName.c_str());
                markDirty();
            }
            float seconds = marker.atMs / 1000.0f;
            if (ImGui::DragFloat(uiText("Time"), &seconds, 0.01f, 0.0f,
                                 static_cast<float>(m_durationMs / 1000.0), "%.3f s")) {
                marker.atMs = std::clamp(seconds * 1000.0f, 0.0f,
                                         static_cast<float>(m_durationMs));
                markDirty();
            }
            if (ImGui::ColorEdit4(uiText("Color"), marker.color.data())) markDirty();
            if (ImGui::Button(uiText("Move to playhead"))) {
                marker.atMs = m_playheadMs;
                markDirty();
            }
            ImGui::SameLine();
            if (ImGui::Button(uiText("Delete marker"))) {
                m_markers.erase(m_markers.begin() + m_selectedMarker);
                m_selectedMarker = -1;
                markDirty();
            }
            return;
        }
        if (m_selectedChannel >= 0 &&
            m_selectedChannel < static_cast<int>(m_channels.size())) {
            Channel& channel =
                m_channels[static_cast<std::size_t>(m_selectedChannel)];
            ImGui::TextUnformatted(uiText("Shared layer bus"));
            ImGui::TextWrapped("%s", uiText(
                "A bus does not decide render order. It controls visibility and opacity for every layer assigned to it."));
            std::string busName = inputBuffer(channel.name, 128);
            if (ImGui::InputText(uiText("Bus name"), busName.data(), busName.size())) {
                channel.name.assign(busName.c_str());
                markDirty();
            }
            if (ImGui::Checkbox(uiText("Enabled"), &channel.enabled)) markDirty();
            if (ImGui::SliderFloat(uiText("Bus opacity"), &channel.opacity,
                                   0.0f, 1.0f, "%.2f")) markDirty();
            int members = 0;
            for (const Layer& layer : m_layers)
                if (layer.channel == m_selectedChannel) ++members;
            ImGui::TextDisabled("%d %s", members, uiText("assigned layers"));
            if (ImGui::Button(uiText("Enable every bus"))) {
                for (Channel& item : m_channels) item.enabled = true;
                markDirty();
            }
            return;
        }
        if (ImGui::BeginTabBar("##master-inspector-tabs")) {
            if (ImGui::BeginTabItem("Documento",nullptr,forceInspectorTab && m_inspectorTab!=4 ? ImGuiTabItemFlags_SetSelected : 0)) { m_inspectorTab=0; ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Master FX",nullptr,forceInspectorTab && m_inspectorTab==4 ? ImGuiTabItemFlags_SetSelected : 0)) { m_inspectorTab=4; ImGui::EndTabItem(); }
            ImGui::EndTabBar();
        }
        if (m_inspectorTab==4) {
            drawEffectStack(host,m_masterEffects,0,static_cast<float>(m_durationMs),true);
            return;
        }
        ImGui::TextWrapped("%s", uiText("Select a layer on the canvas or timeline."));
        ImGui::Separator();
        ImGui::TextUnformatted(uiText("Master"));
        if (ImGui::SliderFloat(uiText("Master opacity"), &m_masterOpacity,
                               0.0f, 1.0f, "%.2f")) markDirty();
        {
            // La distancia de la camara 3D: cuanta perspectiva hay. Cero es
            // automatica (1.4 alturas de lienzo, unos 40 grados).
            float distance = m_cameraDistance;
            if (ImGui::DragFloat(uiText("3D camera distance"), &distance, 4.0f, 0.0f, 20000.0f,
                                 distance > 0.0f ? "%.0f px" : "auto")) {
                m_cameraDistance = std::clamp(distance, 0.0f, 20000.0f);
                markDirty();
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", uiText("How far the 3D camera sits from the canvas. Closer means stronger perspective on tilted or deep layers; 0 picks a natural distance (1.4 canvas heights)."));
        }
        // `AlphaBar` para que el alfa se vea y se arrastre: en un ColorEdit4 a
        // secas hay que saber que el cuarto numero existe.
        if (ImGui::ColorEdit4(uiText("Background"), m_background.data(),
                              ImGuiColorEditFlags_AlphaBar |
                              ImGuiColorEditFlags_AlphaPreviewHalf)) markDirty();
        ImGui::SameLine();
        if (ImGui::SmallButton(uiText("Transparent"))) {
            m_background[3] = 0.0f;
            markDirty();
        }
        if (m_background[3] < 0.999f)
            ImGui::TextDisabled("%s", uiText(
                "Transparent background: the PNG sequence keeps it. MP4 cannot "
                "-H.264 has no alpha channel- and flattens it onto the colour "
                "below."));
        // El lienzo se guardaba con tamano propio pero no habia forma de
        // cambiarlo: 1280x720 estaba fijado a mano en el rotulo y en ningun
        // sitio mas. Un visualizador para vertical o para miniatura necesita
        // decidir su encuadre, asi que aqui se decide.
        // Un visualizador puede durar mas o menos que la cancion -una intro,
        // un corte para redes-, asi que la duracion es del documento. Mientras
        // no la fijes termina donde termina el contenido, que es lo que se oye
        // y lo que se exporta.
        if (ImGui::Checkbox(uiText("Fit to content"),
                            &m_fitDurationToContent)) markDirty();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "The project ends at the last active clip, after cuts, trims, "
                "moves and mutes. Turn it off to fix a length by hand."));
        if (!m_fitDurationToContent) {
            float seconds = static_cast<float>(m_durationMs / 1000.0);
            if (ImGui::DragFloat(uiText("Duration (s)"), &seconds, 0.25f, 1.0f,
                                 3600.0f, "%.2f")) {
                m_durationMs = std::max(1000.0, static_cast<double>(seconds) * 1000.0);
                markDirty();
            }
        } else {
            ImGui::TextDisabled("%s %s", uiText("Ends at"),
                                formatTime(m_durationMs).c_str());
        }
        // EL TEMPO. Todo lo que «sigue el compas» -pulsos, rejilla musical,
        // presets de pattern- necesita un BPM. Con cancion fuente lo trae el
        // chart; con audio importado no lo traia nadie y se asumian 100.
        ImGui::SeparatorText(uiText("Tempo"));
        {
            const bool fromSong = !m_tempo.empty();
            if (ImGui::RadioButton(uiText("From the song"), !m_tempoManual)) {
                if (m_tempoManual) { m_tempoManual = false; markDirty(); }
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", fromSong
                    ? uiText("The tempo map of the source chart.")
                    : uiText("No source song: the beat assumes 100 BPM until you set one."));
            ImGui::SameLine();
            if (ImGui::RadioButton(uiText("Manual"), m_tempoManual)) {
                if (!m_tempoManual) {
                    m_tempoManual = true;
                    // Arranca con lo que sonaba, no con un numero de fabrica.
                    m_tempoManualBpm = tempoBpmAt(m_playheadMs);
                    markDirty();
                }
            }
            if (m_tempoManual) {
                if (ImGui::DragFloat(uiText("BPM"), &m_tempoManualBpm, 0.05f, 20.0f, 400.0f, "%.2f")) {
                    m_tempoManualBpm = std::clamp(m_tempoManualBpm, 20.0f, 400.0f);
                    markDirty();
                }
                if (ImGui::DragFloat(uiText("First beat (ms)"), &m_tempoManualOffsetMs, 1.0f,
                                     -60000.0f, 600000.0f, "%.0f")) markDirty();
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("%s", uiText("Where beat one falls. Put the playhead on the first downbeat and press Set."));
                ImGui::SameLine();
                if (ImGui::SmallButton(uiText("Set"))) {
                    m_tempoManualOffsetMs = m_playheadMs;
                    markDirty();
                }
                // TAP. Se marca el pulso con el boton y el BPM sale de la media
                // de los ultimos golpes; una pausa larga empieza de nuevo.
                if (ImGui::Button(uiText("Tap tempo"), ImVec2(110.0f, 0.0f))) {
                    const double now = ImGui::GetTime();
                    if (!m_tempoTaps.empty() && now - m_tempoTaps.back() > 2.0) m_tempoTaps.clear();
                    m_tempoTaps.push_back(now);
                    if (m_tempoTaps.size() > 9) m_tempoTaps.erase(m_tempoTaps.begin());
                    if (m_tempoTaps.size() >= 2) {
                        const double span = m_tempoTaps.back() - m_tempoTaps.front();
                        const double beats = static_cast<double>(m_tempoTaps.size() - 1);
                        if (span > 0.05)
                            m_tempoManualBpm = std::clamp(static_cast<float>(60.0 * beats / span), 20.0f, 400.0f);
                        markDirty();
                    }
                }
                ImGui::SameLine();
                ImGui::TextDisabled("%d %s", static_cast<int>(m_tempoTaps.size()), uiText("taps"));
                ImGui::SameLine();
                if (ImGui::SmallButton(uiText("x2"))) { m_tempoManualBpm = std::min(400.0f, m_tempoManualBpm * 2.0f); markDirty(); }
                ImGui::SameLine();
                if (ImGui::SmallButton(uiText("/2"))) { m_tempoManualBpm = std::max(20.0f, m_tempoManualBpm * 0.5f); markDirty(); }
            } else {
                ImGui::TextDisabled("%.2f BPM %s", tempoBpmAt(m_playheadMs),
                                    fromSong ? uiText("from the chart") : uiText("assumed"));
            }
        }
        // El rango de exportacion vive aqui tambien, no solo en el dialogo:
        // saber que trozo va a salir no deberia exigir abrir la exportacion.
        if (m_exportRangeSet) {
            ImGui::TextDisabled("%s %s - %s", uiText("Export range"),
                                formatTime(m_exportInMs).c_str(),
                                formatTime(m_exportOutMs).c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton(uiText("Clear range"))) {
                m_exportRangeSet = false;
                markDirty();
            }
        } else {
            ImGui::TextDisabled("%s", uiText(
                "Export range: whole document (I / O set one)"));
        }
        int canvas[2] = {m_canvasWidth, m_canvasHeight};
        if (ImGui::DragInt2(uiText("Canvas size"), canvas, 1.0f, 64, 7680)) {
            m_canvasWidth = std::max(64, canvas[0]);
            m_canvasHeight = std::max(64, canvas[1]);
            markDirty();
        }
        struct ResolutionPreset { const char* name; int width; int height; };
        const ResolutionPreset presets[] = {
            {"HD 16:9  -  1280 x 720", 1280, 720},
            {"Full HD 16:9  -  1920 x 1080", 1920, 1080},
            {"4K 16:9  -  3840 x 2160", 3840, 2160},
            {"Vertical HD 9:16  -  720 x 1280", 720, 1280},
            {"Vertical Full HD 9:16  -  1080 x 1920", 1080, 1920},
            {"Square 1:1  -  1080 x 1080", 1080, 1080},
            {"Square 1:1  -  2160 x 2160", 2160, 2160},
        };
        const char* resolutionPreview = uiText("Custom resolution");
        for (const ResolutionPreset& preset : presets)
            if (m_canvasWidth == preset.width && m_canvasHeight == preset.height) {
                resolutionPreview = preset.name;
                break;
            }
        if (ImGui::BeginCombo(uiText("Resolution preset"), resolutionPreview)) {
            for (const ResolutionPreset& preset : presets) {
                const bool selected = m_canvasWidth == preset.width &&
                                      m_canvasHeight == preset.height;
                if (ImGui::Selectable(preset.name, selected)) {
                    m_canvasWidth = preset.width;
                    m_canvasHeight = preset.height;
                    markDirty();
                }
                if (selected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        return;
    }
    Layer& layer = m_layers[static_cast<std::size_t>(m_selected)];
    ImGui::PushID(layer.id);
    // Las etiquetas de ImGui van a la DERECHA del control, asi que un ancho de
    // control que no les deje sitio las corta: se veia «Start / end (» y
    // «Position» a medias. Un ancho negativo significa «hasta el borde menos
    // esto», que es lo que reserva ese sitio y aguanta que el panel cambie de
    // tamano o que la etiqueta se traduzca mas larga.
    ImGui::PushItemWidth(-118.0f);

    ImGui::TextWrapped("%s",layer.name.c_str());
    ImGui::BeginDisabled(layerEditingLocked(layer.id));
    if(ImGui::SmallButton(uiText("Rename..."))) requestLayerRename(layer.id);
    ImGui::TextDisabled("%s", layer.compound ? uiText(layer.audioGroup ? "Audio compound" : "Video compound") : layerTypeName(static_cast<int>(layer.type)));
    if(layer.compound && ImGui::SmallButton(uiText("Edit compound contents"))) openCompound(layer.id);
    if (ImGui::Checkbox(uiText("Visible"), &layer.visible)) markDirty();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(layerEditingLocked(layer.parentGroupId));
    if (ImGui::Checkbox(uiText("Locked"), &layer.locked)) markDirty();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(layerEditingLocked(layer.id));
    if (ImGui::Checkbox(uiText("Fit to canvas"), &layer.autoFit)) markDirty();

    if (ImGui::BeginTabBar("##layer-inspector-tabs",ImGuiTabBarFlags_FittingPolicyScroll)) {
        // La pestana del tipo lleva el nombre del tipo: «Fuente» no decia
        // que ahi vive la animacion del personaje o el estilo del espectro.
        const char* typeTab="Fuente";
        switch (layer.type) {
            case LayerType::Character:    typeTab="Personaje"; break;
            case LayerType::Text:         typeTab="Texto"; break;
            case LayerType::Spectrum:     typeTab="Espectro"; break;
            case LayerType::NoteField:    typeTab="Notas"; break;
            case LayerType::Stage:        typeTab="Stage"; break;
            case LayerType::Gradient:     typeTab="Fondo"; break;
            case LayerType::Oscilloscope: typeTab="Osciloscopio"; break;
            case LayerType::Video:        typeTab="Video"; break;
            case LayerType::Image:        typeTab="Imagen"; break;
            case LayerType::Gameplay:     typeTab="Gameplay"; break;
            default: break;
        }
        const char* names[]={"Objeto","Color","Audio","Keyframes","FX",typeTab,uiText("Mask"),uiText("Motion")};
        const int requested=m_inspectorTab;
        for (int tab=0;tab<8;++tab) {
            if (tab==2 && layer.type!=LayerType::Audio && layer.type!=LayerType::Video && !layer.audioGroup) continue;
            if ((tab==1 || tab==4 || tab==5 || tab==6 || tab==7) && (layer.type==LayerType::Audio || layer.audioGroup)) continue;
            if (tab==5 && layer.type==LayerType::Audio) continue;
            if (ImGui::BeginTabItem(names[tab],nullptr,forceInspectorTab && tab==requested ? ImGuiTabItemFlags_SetSelected : 0)) {
                m_inspectorTab=tab; ImGui::EndTabItem();
            }
        }
        ImGui::EndTabBar();
    }

    int channel = layer.channel;
    if(m_inspectorTab==7 && layer.type!=LayerType::Audio && !layer.audioGroup)drawClipMotionInspector(layer,host);
    if(m_inspectorTab==0 && layer.type!=LayerType::Audio && !layer.audioGroup)
        drawParameterAudio(layer.parameterAudio,&layer,nullptr);
    std::array<const char*, 4> channelNames{};
    for (std::size_t index = 0; index < m_channels.size(); ++index)
        channelNames[index] = m_channels[index].name.c_str();
    if (m_inspectorTab==0 && ImGui::Combo(uiText("Bus"), &channel, channelNames.data(),
                     static_cast<int>(channelNames.size()))) {
        layer.channel = channel;
        markDirty();
    }

    if ((m_inspectorTab==0 || m_inspectorTab==1) && layer.type != LayerType::Audio && !layer.audioGroup) {
        int blend = static_cast<int>(layer.blend);
        // Copias, no punteros: `uiText` devuelve punteros a un anillo de
        // ranuras cuando traduce por heuristica, y guardarlos para usarlos
        // despues solo funciona mientras nadie llame en medio. Es una trampa
        // que no compensa dejar puesta.
        const std::string blendText[] = {blendModeName(0), blendModeName(1),
                                         blendModeName(2), blendModeName(3)};
        const char* blendNames[] = {blendText[0].c_str(), blendText[1].c_str(),
                                    blendText[2].c_str(), blendText[3].c_str()};
        if (ImGui::Combo(uiText("Blend"), &blend, blendNames, 4)) {
            layer.blend = static_cast<BlendMode>(std::clamp(blend, 0, 3));
            markDirty();
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "Add is the one that makes light look like light."));
    }

    if (m_inspectorTab==0 && ImGui::CollapsingHeader(uiText("Clip"), ImGuiTreeNodeFlags_DefaultOpen)) {
        float range[2] = {layer.startMs / 1000.0f, layer.endMs / 1000.0f};
        if (ImGui::DragFloat2(uiText("In / out (s)"), range, 0.05f, 0.0f,
                              static_cast<float>(m_durationMs / 1000.0), "%.3f")) {
            const TimeRange typed{range[0] * 1000.0f, range[1] * 1000.0f};
            const TimeEdit moved =
                std::abs(typed.startMs - layer.startMs) > 0.0001f
                    ? TimeEdit::Start : TimeEdit::End;
            const TimeRange now = clampTimeRange(typed, moved);
            applyClipWindow(layer.id,now.startMs,now.endMs,false);
        }
        // La transicion, en el mismo sitio que el rango: es lo mismo -cuando
        // empieza y cuando acaba-, solo que con cuanto tarda en hacerlo.
        const float span = (layer.endMs - layer.startMs) / 1000.0f;
        float fade[2] = {layer.fadeInMs / 1000.0f, layer.fadeOutMs / 1000.0f};
        if (ImGui::DragFloat2(uiText("Fade in / out (s)"), fade, 0.01f, 0.0f,
                              std::max(0.01f, span), "%.2f")) {
            layer.fadeInMs = std::max(0.0f, fade[0]) * 1000.0f;
            layer.fadeOutMs = std::max(0.0f, fade[1]) * 1000.0f;
            layer.videoFadeClock={};
            layer.compoundFixedEnvelope=false;
            markDirty();
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "Measured from the clip edges: moving the clip carries its "
                "fade with it. It multiplies the animated opacity instead of "
                "replacing it."));
        // El color del clip en el timeline, a mano. Hasta ahora el color era
        // el del canal, y con varios clips por canal no habia forma de
        // distinguir de un vistazo el video de la cancion o del rotulo.
        if (ImGui::Checkbox(uiText("Clip colour"), &layer.clipColorSet)) markDirty();
        if (layer.clipColorSet) {
            ImGui::SameLine();
            if (ImGui::ColorEdit4("##clip-colour", layer.clipColor.data(),
                                  ImGuiColorEditFlags_NoInputs)) markDirty();
        }
    }

    const float atMs = static_cast<float>(host.positionMs ? host.positionMs() : 0.0);
    // LA PESTANA DE VOLUMEN. Todo lo que suena la tiene igual: una pista
    // propia y un video con su sonido. Antes solo la capa de audio ensenaba
    // el volumen; un video con pista no ensenaba nada, y subirlo o callarlo
    // era imposible desde el panel.
    if (m_inspectorTab==2 && (layer.type == LayerType::Audio || layer.type == LayerType::Video || layer.audioGroup) &&
        ImGui::CollapsingHeader(uiText("Volume"), ImGuiTreeNodeFlags_DefaultOpen)) {
        if(layer.audioGroup) ImGui::TextDisabled("%s",uiText("Group volume controls all nested audio layers."));
        else if (layer.type == LayerType::Audio)
            ImGui::TextDisabled("%s", layer.audioTrack >= 0 &&
                static_cast<std::size_t>(layer.audioTrack) < m_audioTrackNames.size()
                    ? m_audioTrackNames[static_cast<std::size_t>(layer.audioTrack)].c_str()
                    : uiText("Track not present in the current audio source"));
        else
            ImGui::TextDisabled("%s",
                layer.videoAudioState == VisualizerVideoAudio::State::Ready
                    ? uiText("Audio: in the mix, follows this clip")
                : layer.videoAudioState == VisualizerVideoAudio::State::Pending
                    ? uiText("Audio: extracting...")
                : layer.videoAudioState == VisualizerVideoAudio::State::Silent
                    ? uiText("Audio: this video has no sound")
                : layer.videoAudioState == VisualizerVideoAudio::State::Failed
                    ? uiText("Audio: could not be extracted")
                    : uiText("Audio: needs ffmpeg on the PATH"));
        // El rombo del volumen es el mismo de las demas propiedades, asi que
        // un fundido se hace como cualquier otra animacion y no con un
        // control especial que hay que aprender aparte.
        if(m_audioGainDb) {
            propertyDiamond(layer,LayerProperty::Volume,atMs); ImGui::SameLine();
            const float gain=sampleProperty(layer,LayerProperty::Volume,atMs);
            float db=viz::visualGainDb(gain);
            if(ImGui::DragFloat("Nivel (dB)",&db,.1f,-96,6.0206f,"%+.1f dB"))
                applyPropertyEdit(layer,LayerProperty::Volume,viz::visualGainFromDb(db),atMs);
            if(gain<=0) ImGui::TextDisabled("Silencio (-infinito dB)");
        } else propertySlider(layer, LayerProperty::Volume, uiText("Volume"), atMs,0.0f,2.0f,"%.2fx");
        ImGui::Checkbox("Mostrar nivel en dB",&m_audioGainDb);
        if(ImGui::SmallButton("Nivel original (0 dB)")) applyPropertyEdit(layer,LayerProperty::Volume,1,atMs);
        if (ImGui::Checkbox(uiText("Mute"), &layer.audioMuted)) markDirty();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "Silences the clip without touching its volume automation."));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(150.0f);
        if (ImGui::SliderFloat(uiText("Pan"), &layer.audioPan, -1.0f, 1.0f, "%.2f"))
            markDirty();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText("-1 left, 0 centre, +1 right."));
        // El fundido del SONIDO, aparte del de la imagen: un video puede cortar
        // la imagen a saco y dejar que el sonido se vaya, o al reves.
        const float span = (layer.endMs - layer.startMs) / 1000.0f;
        float fade[2] = {layer.audioFadeInMs / 1000.0f, layer.audioFadeOutMs / 1000.0f};
        if (ImGui::DragFloat2(uiText("Audio fade in / out (s)"), fade, 0.01f, 0.0f,
                              std::max(0.01f, span), "%.2f")) {
            layer.audioFadeInMs = std::max(0.0f, fade[0]) * 1000.0f;
            layer.audioFadeOutMs = std::max(0.0f, fade[1]) * 1000.0f;
            layer.audioFadeClock={};
            layer.compoundFixedEnvelope=false;
            markDirty();
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "Measured from the clip edges, independent of the picture fade."));
        ImGui::TextWrapped("%s", uiText(
            "This drives the real mixer gain, so the automation is what you hear."));
    }
    // Una pista de audio no tiene posicion ni escala. Ensenar los controles
    // igualmente seria prometer algo que no ocurre.
    if (m_inspectorTab==0 && layer.type != LayerType::Audio && !layer.audioGroup &&
        ImGui::CollapsingHeader(uiText("Transform"), ImGuiTreeNodeFlags_DefaultOpen)) {
        // Cada valor con su rombo. Editar sin rombo cambia el clip entero;
        // con rombo, pone o mueve una clave SOLO de esa propiedad. Antes
        // cualquier cambio creaba una foto de todo y dejaba la capa animada
        // sin querer.
        int anchor=layer.canvasAnchor;
        const char* anchors[]={uiText("Free"),uiText("Top left"),uiText("Top centre"),uiText("Top right"),
            uiText("Centre left"),uiText("Centre"),uiText("Centre right"),uiText("Bottom left"),uiText("Bottom centre"),uiText("Bottom right")};
        if(ImGui::Combo("Anclaje al lienzo",&anchor,anchors,10)) setCanvasAnchor(layer,anchor);
        if(ImGui::IsItemHovered()) ImGui::SetTooltip("Vincula la posicion al tamano del lienzo. Cambiar anclaje conserva la posicion y todas sus claves; no cambia el pivote de giro.");
        const auto anchorOffset=viz::canvasAnchorOffset(layer.canvasAnchor,static_cast<float>(m_canvasWidth),static_cast<float>(m_canvasHeight));
        if(layer.canvasAnchor && ImGui::SmallButton("Colocar exactamente en el anclaje")) {
            applyPropertyEdit(layer,LayerProperty::X,0,atMs); applyPropertyEdit(layer,LayerProperty::Y,0,atMs);
        }
        propertyDrag(layer, LayerProperty::X, uiText(layer.canvasAnchor ? "Offset X" : "Position X"), atMs,
                     1.0f, -20000.0f, 20000.0f, "%.1f");
        propertyDrag(layer, LayerProperty::Y, uiText(layer.canvasAnchor ? "Offset Y" : "Position Y"), atMs,
                     1.0f, -20000.0f, 20000.0f, "%.1f");
        if (ImGui::Button("Alinear / distribuir...")) ImGui::OpenPopup("##composition-inspector");
        if (ImGui::BeginPopup("##composition-inspector")) { drawCompositionActions(); ImGui::EndPopup(); }
        // COLOCAR SIN TECLEAR. Acomodar un personaje era escribir numeros a
        // ojo y volver a mirar el lienzo; estos cuatro cubren lo que se hace
        // el 90 % de las veces, y ademas ponen el numero exacto -centrar «a
        // ojo» deja un pixel de diferencia que se ve al exportar-.
        if (ImGui::Button(uiText("Centre"))) {
            placeLayerPosition(layer,m_canvasWidth*.5f,m_canvasHeight*.5f,atMs);
            markDirty();
        }
        ImGui::SameLine();
        if (ImGui::Button(uiText("Centre X"))) {
            applyPropertyEdit(layer, LayerProperty::X,
                        static_cast<float>(m_canvasWidth) * 0.5f-anchorOffset[0], atMs);
            markDirty();
        }
        ImGui::SameLine();
        // Los dos puestos de un versus, que es donde va un personaje casi
        // siempre. Son los mismos que usa el motor: un cuarto y tres cuartos.
        if (ImGui::Button(uiText("Left side"))) {
            applyPropertyEdit(layer, LayerProperty::X,
                        static_cast<float>(m_canvasWidth) * 0.25f-anchorOffset[0], atMs);
            markDirty();
        }
        ImGui::SameLine();
        if (ImGui::Button(uiText("Right side"))) {
            applyPropertyEdit(layer, LayerProperty::X,
                        static_cast<float>(m_canvasWidth) * 0.75f-anchorOffset[0], atMs);
            markDirty();
        }
        if (ImGui::Checkbox(uiText("Flip X"), &layer.flipX)) markDirty();
        ImGui::SameLine();
        if (ImGui::Checkbox(uiText("Flip Y"), &layer.flipY)) markDirty();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "Flips what is read from the texture, not the geometry: the "
                "selection handles keep working as they did."));
        if (ImGui::Checkbox(uiText("Proportional scale"), &layer.scaleLinked)) {
            if (layer.scaleLinked)
                syncLinkedScale(layer, LayerProperty::ScaleX);
            markDirty();
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "Linked keeps X and Y equal, including their keyframes. Disable it to edit each axis freely."));
        propertyDrag(layer, LayerProperty::ScaleX, uiText("Scale X"), atMs,
                     0.01f, -20.0f, 20.0f, "%.3f");
        propertyDrag(layer, LayerProperty::ScaleY, uiText("Scale Y"), atMs,
                     0.01f, -20.0f, 20.0f, "%.3f");
        propertyDrag(layer, LayerProperty::Rotation, uiText("Rotation"), atMs,
                     0.25f, -3600.0f, 3600.0f, "%.2f");
        propertySlider(layer, LayerProperty::Opacity, uiText("Opacity"), atMs,
                       0.0f, 1.0f, "%.2f");
        // LA TARJETA EN EL ESPACIO. Inclinar gira la capa alrededor de su
        // centro con perspectiva de verdad; la profundidad la aleja y la
        // encoge; con una camara 3D en MASTER, capas a distinta profundidad
        // se mueven a distinto ritmo.
        ImGui::SeparatorText(uiText("3D"));
        propertyDrag(layer, LayerProperty::TiltX, uiText("Tilt X"), atMs,
                     0.5f, -89.0f, 89.0f, "%.1f deg");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText("Rotates the layer around its own horizontal axis, with perspective: positive leans it back (the top goes away), negative brings the top closer."));
        propertyDrag(layer, LayerProperty::TiltY, uiText("Tilt Y"), atMs,
                     0.5f, -89.0f, 89.0f, "%.1f deg");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText("Rotates the layer around its own vertical axis, like a card turning."));
        propertyDrag(layer, LayerProperty::Depth, uiText("Depth"), atMs,
                     2.0f, -1500.0f, 8000.0f, "%+.0f px");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText("Positive moves the layer away from the camera and makes it smaller; negative brings it closer. Add a 3D Camera effect on MASTER and layers at different depths slide at different speeds: parallax."));
        if (sampleProperty(layer, LayerProperty::Depth, atMs) != 0.0f &&
            std::none_of(m_masterEffects.begin(), m_masterEffects.end(),
                         [](const Effect& e) { return e.type == EffectType::Camera3D; })) {
            ImGui::TextDisabled("%s", uiText("No 3D Camera on MASTER yet: depth only scales."));
            ImGui::SameLine();
            if (ImGui::SmallButton(uiText("Add 3D Camera"))) {
                addEffectTo(m_masterEffects, EffectType::Camera3D, 0.0f, static_cast<float>(m_durationMs));
                m_pendingLabel = uiText("Add effect");
            }
        }
    }

    // --- Color ---------------------------------------------------------------
    //
    // El color estaba repartido: el tinte escondido al final de Transform, la
    // opacidad arriba, y los efectos que tinen -grade, vineta, aberracion- en
    // otra lista sin decir que son de color. Aqui esta junto, con su clave por
    // canal, porque colorear es un trabajo y no un ajuste suelto.
    if (m_inspectorTab==1 && layer.type != LayerType::Audio &&
        ImGui::CollapsingHeader(uiText("Color"), ImGuiTreeNodeFlags_DefaultOpen)) {
        float tint[4] = {sampleProperty(layer, LayerProperty::ColorR, atMs),
                         sampleProperty(layer, LayerProperty::ColorG, atMs),
                         sampleProperty(layer, LayerProperty::ColorB, atMs),
                         sampleProperty(layer, LayerProperty::ColorA, atMs)};
        if (ImGui::ColorEdit4(uiText("Tint"), tint,
                              ImGuiColorEditFlags_AlphaBar |
                              ImGuiColorEditFlags_AlphaPreviewHalf)) {
            applyPropertyEdit(layer, LayerProperty::ColorR, tint[0], atMs);
            applyPropertyEdit(layer, LayerProperty::ColorG, tint[1], atMs);
            applyPropertyEdit(layer, LayerProperty::ColorB, tint[2], atMs);
            applyPropertyEdit(layer, LayerProperty::ColorA, tint[3], atMs);
        }
        // Cada canal con su rombo: un fundido de alfa no tiene por que arrastrar
        // el tono, y tenir de rojo no tiene por que tocar la transparencia.
        propertySlider(layer, LayerProperty::ColorR, uiText("Red"), atMs,
                       0.0f, 1.0f, "%.3f");
        propertySlider(layer, LayerProperty::ColorG, uiText("Green"), atMs,
                       0.0f, 1.0f, "%.3f");
        propertySlider(layer, LayerProperty::ColorB, uiText("Blue"), atMs,
                       0.0f, 1.0f, "%.3f");
        propertySlider(layer, LayerProperty::ColorA, uiText("Alpha"), atMs,
                       0.0f, 1.0f, "%.3f");

        // Poner las cuatro claves de golpe: es lo que se quiere al empezar un
        // cambio de color, y hacerlo canal a canal son cuatro clics y un olvido.
        if (ImGui::Button(uiText("Key the colour here"))) {
            for (LayerProperty channel : {LayerProperty::ColorR, LayerProperty::ColorG,
                                          LayerProperty::ColorB, LayerProperty::ColorA})
                if (!propertyHasKeyAt(layer,channel,atMs)) toggleProperty(layer,channel,atMs);
            m_keyframeProperty=static_cast<int>(LayerProperty::ColorR);
            m_keyframeEditorOpen=true;
        }
        ImGui::SameLine();
        const bool animated = propertyAnimated(layer, LayerProperty::ColorR) ||
                              propertyAnimated(layer, LayerProperty::ColorG) ||
                              propertyAnimated(layer, LayerProperty::ColorB) ||
                              propertyAnimated(layer, LayerProperty::ColorA);
        ImGui::BeginDisabled(!animated);
        if (ImGui::Button(uiText("Clear the colour animation"))) {
            for (LayerProperty channel : {LayerProperty::ColorR, LayerProperty::ColorG,
                                          LayerProperty::ColorB, LayerProperty::ColorA})
                layer.tracks[static_cast<std::size_t>(channel)].keys.clear();
            markDirty();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button(uiText("Fade in"))) {
            // Entra desde transparente en medio segundo. Dos claves, no un
            // control aparte: asi se retimea como cualquier otra animacion.
            const float from = std::max(layer.startMs, atMs);
            applyPropertyEdit(layer, LayerProperty::ColorA, 0.0f, from);
            applyPropertyEdit(layer, LayerProperty::ColorA, 1.0f,
                              std::min(layer.endMs, from + 500.0f));
        }
        ImGui::SameLine();
        if (ImGui::Button(uiText("Fade out"))) {
            const float from = std::max(layer.startMs, atMs);
            applyPropertyEdit(layer, LayerProperty::ColorA, 1.0f, from);
            applyPropertyEdit(layer, LayerProperty::ColorA, 0.0f,
                              std::min(layer.endMs, from + 500.0f));
        }

        ImGui::SeparatorText(uiText("Colour effects"));
        if(ImGui::Button(uiText("Browse effects..."))) requestEffectBrowser(false);
        ImGui::TextWrapped("%s",uiText("Choose Layer, Group or MASTER in the left effects catalog. The ordered renderer also supports grading and Bloom on individual objects."));
    }

    if (m_inspectorTab==5 && layer.type == LayerType::Text &&
        ImGui::CollapsingHeader(uiText("Text"), ImGuiTreeNodeFlags_DefaultOpen))
        drawTextInspector(layer,atMs,host);
    if(m_inspectorTab==0 && layer.compound) drawCompoundTiming(layer);
    if(m_inspectorTab==6 && layer.type!=LayerType::Audio && !layer.audioGroup)drawMaskInspector(layer,atMs);
    if(m_inspectorTab==5 && (layer.type==LayerType::Spectrum || layer.type==LayerType::Oscilloscope)) drawSpectrumSources(layer,host);
    if (m_inspectorTab==5 && layer.type == LayerType::Spectrum &&
        ImGui::CollapsingHeader(uiText("Audio analysis"),
                               ImGuiTreeNodeFlags_DefaultOpen)) {
        int style = static_cast<int>(layer.spectrumStyle);
        const std::string styleText[] = {
            uiText("Bars"), uiText("Segments"), uiText("Line"),
            uiText("Area"), uiText("Dots"), uiText("Radial"),
            uiText("Orbit pulse ring"), uiText("Neon arc"),
            uiText("Mirror ribbon"),uiText("Double wave"),
        };
        const char* styleNames[] = {
            styleText[0].c_str(), styleText[1].c_str(), styleText[2].c_str(),
            styleText[3].c_str(), styleText[4].c_str(), styleText[5].c_str(),
            styleText[6].c_str(), styleText[7].c_str(), styleText[8].c_str(),styleText[9].c_str(),
        };
        if (ImGui::Combo(uiText("Style"), &style, styleNames, 10)) {
            layer.spectrumStyle = static_cast<SpectrumStyle>(std::clamp(style, 0, 9));
            markDirty();
        }

        // UN PRESET ES UNA PRESENTACION, NO UNA CONFIGURACION.
        //
        // Cada boton reescribia bandas, radio, grosor, brillo, degradado,
        // picos y rotacion. O sea que mirar como queda otro dibujo te borraba
        // lo que hubieras ajustado, sin avisar y sin vuelta atras.
        //
        // Los numeros solo se escriben mientras la capa siga como nacio. En
        // cuanto tocas cualquier control, el boton cambia el DIBUJO y nada
        // mas. Los numeros siguen a un clic de distancia, pero hay que
        // pedirlos.
        if(ImGui::Checkbox(uiText("Timeline-stable response"),&layer.spectrumTimelineResponse)) spectrumTouched(layer);
        if(layer.spectrumTimelineResponse) {
            if(vizui::fullWidthSlider(uiText("Noise floor"),&layer.spectrumNoiseFloor,0,.5f)) spectrumTouched(layer);
            if(vizui::fullWidthSlider(uiText("First frequency band"),&layer.spectrumLowBand,0,layer.spectrumHighBand-.01f)) spectrumTouched(layer);
            if(vizui::fullWidthSlider(uiText("Last frequency band"),&layer.spectrumHighBand,layer.spectrumLowBand+.01f,1)) spectrumTouched(layer);
        }
        ImGui::TextDisabled("%s", uiText("Editable presets"));
        if (layer.spectrumTuned) {
            ImGui::SameLine();
            ImGui::Checkbox(uiText("with their values"),
                            &m_spectrumPresetResetsValues);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", uiText(
                    "Off, a preset only changes the drawing and keeps what you "
                    "tuned. On, it also overwrites bands, width, glow and the "
                    "rest."));
        }
        const bool presetWritesValues =
            !layer.spectrumTuned || m_spectrumPresetResetsValues;
        if (ImGui::SmallButton(uiText("Orbit ring"))) {
            layer.spectrumStyle = SpectrumStyle::OrbitPulseRing;
            if (presetWritesValues) {
                layer.spectrumBandCount = 72;
                layer.spectrumRadius = 0.58f;
                layer.spectrumLineWidth = 5.0f;
                layer.spectrumMinimum = 0.16f;
                layer.spectrumGlow = 9.0f;
                layer.spectrumGradient = false;
                layer.spectrumPeakHold = false;
                layer.spectrumAutoRotate = true;
                layer.spectrumRotateSpeed = 12.0f;
            }
            markDirty();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton(uiText("Neon arc"))) {
            layer.spectrumStyle = SpectrumStyle::NeonArc;
            if (presetWritesValues) {
                layer.spectrumBandCount = 64;
                layer.spectrumRadius = 0.52f;
                layer.spectrumLineWidth = 6.0f;
                layer.spectrumMinimum = 0.08f;
                layer.spectrumArcDegrees = 280.0f;
                layer.spectrumGlow = 7.0f;
                layer.spectrumGradient = true;
                layer.spectrumAutoRotate = false;
            }
            markDirty();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton(uiText("Ribbon"))) {
            layer.spectrumStyle = SpectrumStyle::MirrorRibbon;
            if (presetWritesValues) {
                layer.spectrumBandCount = 96;
                layer.spectrumLineWidth = 4.0f;
                layer.spectrumMinimum = 0.02f;
                layer.spectrumGlow = 4.0f;
                layer.spectrumMirror = true;
                layer.spectrumAutoRotate = false;
            }
            markDirty();
        }

        const bool circular = layer.spectrumStyle == SpectrumStyle::Radial ||
                              layer.spectrumStyle == SpectrumStyle::OrbitPulseRing ||
                              layer.spectrumStyle == SpectrumStyle::NeonArc;
        ImGui::SeparatorText(uiText("Geometry"));
        if (circular && ImGui::SliderFloat(uiText("Inner radius"),
                                           &layer.spectrumRadius,
                                           0.02f, 0.9f, "%.2f")) spectrumTouched(layer);
        if (circular && ImGui::DragFloat(uiText("Start angle"),
                                         &layer.spectrumAngleDeg,
                                         0.25f, -360.0f, 360.0f, "%.1f deg"))
            spectrumTouched(layer);
        if (layer.spectrumStyle == SpectrumStyle::NeonArc &&
            ImGui::SliderFloat(uiText("Arc sweep"), &layer.spectrumArcDegrees,
                               30.0f, 360.0f, "%.0f deg")) spectrumTouched(layer);
        if (circular) {
            if (ImGui::Checkbox(uiText("Auto rotation"),
                                &layer.spectrumAutoRotate)) spectrumTouched(layer);
            if (layer.spectrumAutoRotate) {
                ImGui::SameLine();
                ImGui::SetNextItemWidth(125.0f);
                if (ImGui::DragFloat(uiText("Speed"), &layer.spectrumRotateSpeed,
                                     0.25f, -360.0f, 360.0f, "%.1f deg/s"))
                    spectrumTouched(layer);
            }
        }
        if (ImGui::SliderInt(uiText("Bands"), &layer.spectrumBandCount,
                             8, 128)) spectrumTouched(layer);
        if (ImGui::SliderFloat(uiText("Bar width"), &layer.spectrumBarWidth,
                               0.08f, 1.0f, "%.2f")) spectrumTouched(layer);
        if (ImGui::SliderFloat(uiText("Line thickness"), &layer.spectrumLineWidth,
                               1.0f, 24.0f, "%.1f px")) spectrumTouched(layer);
        if (ImGui::Checkbox(uiText("Reverse frequencies"),
                            &layer.spectrumReverse)) spectrumTouched(layer);

        ImGui::SeparatorText(uiText("Audio response"));
        if (ImGui::SliderFloat(uiText("Sensitivity"), &layer.spectrumSensitivity,
                               0.1f, 5.0f, "%.2fx")) spectrumTouched(layer);
        if (ImGui::SliderFloat(uiText("Minimum level"), &layer.spectrumMinimum,
                               0.0f, 0.8f, "%.2f")) spectrumTouched(layer);
        // La inclinacion no es un adorno: sin ella la mitad derecha del
        // espectro se queda muda. Medido sobre ruido rosa -que en un analizador
        // musical deberia verse plano-, con 0 dB/oct 25 de 48 bandas caen por
        // debajo del 5%; con +3 dB/oct quedan 2.
        if (ImGui::SliderFloat(uiText("Tilt"), &layer.spectrumTilt,
                               0.0f, 9.0f, "%.1f dB/oct")) spectrumTouched(layer);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "Lifts the highs. At 0 the right half of the spectrum stays "
                "silent on almost any song."));
        if (ImGui::SliderFloat(uiText("Smoothing"), &layer.spectrumSmoothing,
                               0.0f, 0.98f, "%.2f")) spectrumTouched(layer);
        ImGui::SeparatorText(uiText("Look"));
        if (ImGui::Checkbox(uiText("Mirror"), &layer.spectrumMirror)) spectrumTouched(layer);
        ImGui::SameLine();
        if (ImGui::Checkbox(uiText("Gradient"), &layer.spectrumGradient)) spectrumTouched(layer);
        if (ImGui::Checkbox(uiText("Peak hold"), &layer.spectrumPeakHold)) spectrumTouched(layer);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "Shows the hit after the hit. A bar that rises and falls in two "
                "frames never gets read."));
        if (layer.spectrumPeakHold) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(120.0f);
            if (ImGui::SliderFloat(uiText("fall"), &layer.spectrumPeakFall,
                                   0.05f, 3.0f, "%.2f/s")) spectrumTouched(layer);
        }
        if (ImGui::ColorEdit4(uiText("Tip color"),
                              layer.spectrumPeakColor.data())) spectrumTouched(layer);
        if (ImGui::SliderFloat(uiText("Glow"), &layer.spectrumGlow,
                               0.0f, 32.0f, "%.1f px")) spectrumTouched(layer);
        float size[2] = {layer.naturalWidth, layer.naturalHeight};
        if (ImGui::DragFloat2(uiText("Size"), size, 2.0f, 8.0f, 4096.0f,
                              "%.0f px")) {
            layer.naturalWidth = std::max(8.0f, size[0]);
            layer.naturalHeight = std::max(8.0f, size[1]);
            spectrumTouched(layer);
        }
        ImGui::TextWrapped("%s", uiText(
            "Every control above can be combined into a custom visualizer. The analysis uses this document's own audio source, never Song Lab's loaded song."));
    }
    if (m_inspectorTab==5 && layer.type == LayerType::Gradient &&
        ImGui::CollapsingHeader(uiText("Gradient background"),
                                ImGuiTreeNodeFlags_DefaultOpen)) {
        // El primer tinte es el color de la capa, que ya tiene su control y su
        // pista de claves; aqui solo el segundo y la forma.
        if (ImGui::ColorEdit4(uiText("Second tint"),
                              layer.gradientColor.data())) markDirty();
        if (ImGui::DragFloat(uiText("Angle"), &layer.gradientAngle, 0.5f,
                             -180.0f, 180.0f, "%.1f deg")) markDirty();
        if (ImGui::DragFloat(uiText("Drift"), &layer.gradientDriftHz, 0.002f,
                             -1.0f, 1.0f, "%.3f Hz")) markDirty();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "The ramp folds as it drifts, so there is no seam where the "
                "last colour meets the first."));
        if (ImGui::DragFloat(uiText("Fog"), &layer.gradientFog, 0.005f, 0.0f,
                             1.0f, "%.3f")) markDirty();
    }

    if (m_inspectorTab==5 && layer.type == LayerType::Oscilloscope &&
        ImGui::CollapsingHeader(uiText("Oscilloscope"),
                               ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped("%s", uiText(
            "Raw signed waveform with CRT-style persistence. It follows this visualizer document's audio mix."));
        if (ImGui::SliderFloat(uiText("Time window"),
                               &layer.oscilloscopeSpanMs,
                               2.0f, 250.0f, "%.1f ms")) markDirty();
        if (ImGui::SliderFloat(uiText("Signal gain"),
                               &layer.oscilloscopeGain,
                               0.05f, 5.0f, "%.2fx")) markDirty();
        if (ImGui::SliderFloat(uiText("Persistence"),
                               &layer.oscilloscopePersistence,
                               0.0f, 1.0f, "%.2f")) markDirty();
        if (ImGui::SliderFloat(uiText("Trace width"),
                               &layer.oscilloscopeLineWidth,
                               0.5f, 10.0f, "%.1f px")) markDirty();
        if (ImGui::Checkbox(uiText("CRT grid"), &layer.oscilloscopeGrid))
            markDirty();
        float size[2] = {layer.naturalWidth, layer.naturalHeight};
        if (ImGui::DragFloat2(uiText("Size"), size, 2.0f, 8.0f, 4096.0f,
                              "%.0f px")) {
            layer.naturalWidth = std::max(8.0f, size[0]);
            layer.naturalHeight = std::max(8.0f, size[1]);
            markDirty();
        }
    }
    if (m_inspectorTab==5 && layer.type == LayerType::Character &&
        ImGui::CollapsingHeader(uiText("Character source"),
                               ImGuiTreeNodeFlags_DefaultOpen)) {
        drawCharacterTimingControls(layer);
        if (ImGui::Checkbox(uiText("Idle on the beat"), &layer.danceOnBeat))
            markDirty();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "In FNF an idle is relaunched every few beats, not looped at "
                "the atlas fps. Off, it runs free."));
        if (layer.danceOnBeat) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(110.0f);
            if (ImGui::SliderInt(uiText("every"), &layer.danceEvery, 1, 8))
                markDirty();
        }
        if (ImGui::SliderFloat(uiText("Beat bounce"), &layer.danceBounce,
                               0.0f, 0.25f, "%.3f")) markDirty();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "The visualizer's own, not the engine's. An FNF idle moves a "
                "few pixels and that does not read in a still shot."));
        if (ImGui::SliderFloat(uiText("Hold"), &layer.holdMs, 0.0f, 1200.0f,
                               "%.0f ms")) markDirty();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "How long a non-looping animation is held before falling back "
                "to the idle."));
        const auto assetFor = [&](const std::string& id) -> const VisualizerAsset* {
            for (const VisualizerAsset& asset : m_modAssets)
                if (asset.kind == VisualizerAssetKind::Character && asset.id == id)
                    return &asset;
            return nullptr;
        };
        const VisualizerAsset* asset = assetFor(layer.modAssetId);
        ImGui::TextDisabled("%s: %s", uiText("Character"), layer.modAssetId.c_str());
        if (asset && !asset->animations.empty()) {
            if (ImGui::BeginCombo(uiText("Base animation"), layer.animation.c_str())) {
                for (const VisualizerAnimation& animation : asset->animations) {
                    const bool selected = animation.name == layer.animation;
                    if (ImGui::Selectable(animation.name.c_str(), selected)) {
                        layer.animation = animation.name;
                        markDirty();
                    }
                    if (selected) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }

            std::string atAnimation = layer.animation;
            int cueAt = -1;
            for (int index = 0; index < static_cast<int>(layer.animationCues.size()); ++index) {
                const AnimationCue& cue = layer.animationCues[static_cast<std::size_t>(index)];
                if (cue.atMs <= atMs + 0.5f) atAnimation = cue.animation;
                if (std::abs(cue.atMs - atMs) <= 0.5f) cueAt = index;
            }
            if (ImGui::BeginCombo(uiText("Animation at playhead"), atAnimation.c_str())) {
                for (const VisualizerAnimation& animation : asset->animations) {
                    const bool selected = animation.name == atAnimation;
                    if (ImGui::Selectable(animation.name.c_str(), selected)) {
                        if (cueAt >= 0) {
                            layer.animationCues[static_cast<std::size_t>(cueAt)].animation =
                                animation.name;
                        } else {
                            layer.animationCues.push_back({atMs, animation.name});
                            std::sort(layer.animationCues.begin(), layer.animationCues.end(),
                                [](const AnimationCue& a, const AnimationCue& b) {
                                    return a.atMs < b.atMs;
                                });
                        }
                        markDirty();
                    }
                    if (selected) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
            if (cueAt >= 0 && ImGui::Button(uiText("Remove animation cut"))) {
                layer.animationCues.erase(layer.animationCues.begin() + cueAt);
                markDirty();
            }
            ImGui::TextDisabled("%zu %s", layer.animationCues.size(),
                                uiText("animation cuts"));
        } else {
            ImGui::TextDisabled("%s", uiText("No declared animations"));
        }

        if (ImGui::Checkbox(uiText("Note-linked character"), &layer.noteLinked))
            markDirty();
        if (layer.noteLinked) {
            const VisualizerStrumLine* bound = nullptr;
            for (const VisualizerStrumLine& line : m_strumLines)
                if (line.index == layer.boundStrumLine) { bound = &line; break; }
            const std::string linePreview = bound ? strumLineLabel(*bound)
                                                  : uiText("Choose a strumline");
            if (ImGui::BeginCombo(uiText("Note strumline"), linePreview.c_str())) {
                for (const VisualizerStrumLine& line : m_strumLines) {
                    if (line.keyCount != 4) continue;
                    const std::string label = strumLineLabel(line);
                    const bool selected = line.index == layer.boundStrumLine;
                    if (ImGui::Selectable(label.c_str(), selected)) {
                        layer.boundStrumLine = line.index;
                        layer.boundCharacter = -1;
                        for (int character = 0;
                             character < static_cast<int>(line.characters.size()); ++character)
                            if (line.characters[static_cast<std::size_t>(character)] ==
                                layer.modAssetId) {
                                layer.boundCharacter = character; break;
                            }
                        markDirty();
                    }
                    if (selected) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
            bound = nullptr;
            for (const VisualizerStrumLine& line : m_strumLines)
                if (line.index == layer.boundStrumLine) { bound = &line; break; }
            if (bound && !bound->characters.empty()) {
                const char* memberPreview = layer.boundCharacter >= 0 &&
                    layer.boundCharacter < static_cast<int>(bound->characters.size())
                    ? bound->characters[static_cast<std::size_t>(layer.boundCharacter)].c_str()
                    : uiText("Choose a character");
                if (ImGui::BeginCombo(uiText("Linked character"), memberPreview)) {
                    for (int character = 0;
                         character < static_cast<int>(bound->characters.size()); ++character) {
                        const std::string& id = bound->characters[static_cast<std::size_t>(character)];
                        const bool selected = character == layer.boundCharacter;
                        if (ImGui::Selectable(id.c_str(), selected)) {
                            layer.boundCharacter = character;
                            if (const VisualizerAsset* replacement = assetFor(id)) {
                                layer.modAssetId = replacement->id;
                                layer.source = replacement->source;
                                layer.naturalWidth = replacement->width;
                                layer.naturalHeight = replacement->height;
                                bool animationExists = false;
                                for (const VisualizerAnimation& animation : replacement->animations)
                                    animationExists = animationExists ||
                                                      animation.name == layer.animation;
                                if (!animationExists && !replacement->animations.empty())
                                    layer.animation = replacement->animations.front().name;
                            }
                            markDirty();
                        }
                        if (selected) ImGui::SetItemDefaultFocus();
                    }
                    ImGui::EndCombo();
                }
                if (bound->characters.size() > 1)
                    ImGui::TextWrapped("%s", uiText(
                        "The chart assigns notes to the whole strumline. Link one clip per member when they sing together."));
            }
            if (ImGui::DragFloat(uiText("Sing hold (ms)"), &layer.noteHoldMs,
                                 5.0f, 0.0f, 4000.0f, "%.0f")) markDirty();
        }
    }
    if (m_inspectorTab==5 && layer.type == LayerType::NoteField &&
        ImGui::CollapsingHeader(uiText("Note source"),
                               ImGuiTreeNodeFlags_DefaultOpen)) {
        const VisualizerStrumLine* bound = nullptr;
        for (const VisualizerStrumLine& line : m_strumLines)
            if (line.index == layer.boundStrumLine) { bound = &line; break; }
        const std::string preview = bound ? strumLineLabel(*bound)
                                          : uiText("Choose a strumline");
        if (ImGui::BeginCombo(uiText("Visible strumline"), preview.c_str())) {
            for (const VisualizerStrumLine& line : m_strumLines) {
                if (line.keyCount != 4) continue;
                const std::string label = strumLineLabel(line);
                const bool selected = line.index == layer.boundStrumLine;
                if (ImGui::Selectable(label.c_str(), selected)) {
                    layer.boundStrumLine = line.index;
                    layer.boundCharacter = -1;
                    markDirty();
                }
                if (selected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        bound = nullptr;
        for (const VisualizerStrumLine& line : m_strumLines)
            if (line.index == layer.boundStrumLine) { bound = &line; break; }
        if (bound && !bound->characters.empty()) {
            const char* characterPreview = layer.boundCharacter >= 0 &&
                layer.boundCharacter < static_cast<int>(bound->characters.size())
                ? bound->characters[static_cast<std::size_t>(layer.boundCharacter)].c_str()
                : uiText("Whole strumline");
            if (ImGui::BeginCombo(uiText("Character association"), characterPreview)) {
                if (ImGui::Selectable(uiText("Whole strumline"),
                                      layer.boundCharacter < 0)) {
                    layer.boundCharacter = -1; markDirty();
                }
                for (int character = 0;
                     character < static_cast<int>(bound->characters.size()); ++character) {
                    const bool selected = character == layer.boundCharacter;
                    if (ImGui::Selectable(
                            bound->characters[static_cast<std::size_t>(character)].c_str(),
                            selected)) {
                        layer.boundCharacter = character; markDirty();
                    }
                }
                ImGui::EndCombo();
            }
            if (bound->characters.size() > 1)
                ImGui::TextWrapped("%s", uiText(
                    "Character association labels the clip; the chart does not identify which member owns each note."));
        }
        // La velocidad manda sobre el espaciado; el look-ahead ya solo es el
        // prefiltro barato, asi que va debajo y con su explicacion.
        if (ImGui::DragFloat(uiText("Scroll speed"), &layer.noteScrollSpeed,
                             0.01f, 0.0f, 8.0f, "%.2f")) markDirty();
        if (ImGui::IsItemHovered()) {
            const VisualizerStrumLine* speedLine = nullptr;
            for (const VisualizerStrumLine& candidate : m_strumLines)
                if (candidate.index == layer.boundStrumLine) {
                    speedLine = &candidate; break;
                }
            ImGui::SetTooltip("%s  (%s: %.2f)", uiText(
                "0 = the chart's own speed, which is what the game does."),
                uiText("chart"), speedLine ? speedLine->scrollSpeed : 1.0f);
        }
        if (ImGui::DragFloat(uiText("Note look-ahead (ms)"), &layer.noteLookAheadMs,
                             25.0f, 100.0f, 10000.0f, "%.0f")) markDirty();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "Only a cheap prefilter: what actually fits in the field is "
                "decided by the scroll speed and the field size."));
        if (ImGui::Checkbox(uiText("Downscroll"), &layer.noteDownscroll)) markDirty();
        float size[2] = {layer.naturalWidth, layer.naturalHeight};
        if (ImGui::DragFloat2(uiText("Note field size"), size, 2.0f,
                              80.0f, 4096.0f, "%.0f px")) {
            layer.naturalWidth = std::max(80.0f, size[0]);
            layer.naturalHeight = std::max(80.0f, size[1]);
            markDirty();
        }
    }
    if (m_inspectorTab==5 && layer.type == LayerType::Stage &&
        ImGui::CollapsingHeader(uiText("Stage source"),
                               ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::Text("%s: %s", uiText("Stage"), layer.modAssetId.c_str());
        ImGui::TextWrapped("%s", uiText(
            "This is the independent declarative Stage scene from the mod index. It does not change when another song or Stage is opened in Song Lab."));
        ImGui::TextDisabled("%s", uiText(
            "Stage-specific composition uses the same transform, clip, effects and keyframe controls below."));
    }

    // Ya no hay aplicacion en bloque: cada control escribe su propiedad al
    // editarse, y decide solo si eso es un valor estatico o una clave.

    // Unico editor de claves. El bloque anterior aun escribia `layer.keys`, el
    // formato de migracion que el render ya no evaluaba: parecia aceptar una
    // clave y luego no ocurria nada. Este panel opera directamente sobre las
    // pistas por propiedad que usa `sampleProperty`.
    if (m_inspectorTab==3) {
        drawKeyframeEditor(host, layer, atMs);
        drawPatternLinks(layer.patternLinks, &layer, nullptr);
    }

    if (m_inspectorTab==4 && ImGui::CollapsingHeader(uiText("Clip effects"),
                                ImGuiTreeNodeFlags_DefaultOpen)) {
        drawEffectStack(host, layer.effects, layer.startMs, layer.endMs, false);
    }

    if(m_inspectorTab==5 && layer.type==LayerType::Video)drawVideoTimeInspector(layer,host);
    if (m_inspectorTab==5 && !layer.source.empty()) {
        ImGui::Separator();
        ImGui::TextWrapped("%s", layer.source.c_str());
    }
    if (m_inspectorTab==5 && layer.type == LayerType::Video &&
        !std::filesystem::is_regular_file(std::filesystem::u8path(layer.source))) {
        // El archivo no esta. Antes esto solo se veia como «Video
        // unavailable» en la barra de estado, cada cuadro, y la unica salida
        // era borrar la capa y volver a montarla.
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s",
                           uiText("The video file is not where it was"));
        if (ImGui::Button(uiText("Locate the file..."))) m_resourceReviewOpen=true;
    }
    if (m_inspectorTab==2 && layer.type == LayerType::Video) {
        // En que esta su sonido. Un video que suena y otro que no se ven
        // iguales; decirlo aqui evita buscar el fallo en el volumen.
        const char* audio = layer.videoTime.enabled
            ? uiText("Video audio muted by visual time remapping") :
            layer.videoAudioState == VisualizerVideoAudio::State::Ready
                ? uiText("Audio: in the mix, follows this clip")
            : layer.videoAudioState == VisualizerVideoAudio::State::Pending
                ? uiText("Audio: extracting...")
            : layer.videoAudioState == VisualizerVideoAudio::State::Silent
                ? uiText("Audio: this video has no sound")
            : layer.videoAudioState == VisualizerVideoAudio::State::Failed
                ? uiText("Audio: could not be extracted")
                : uiText("Audio: needs ffmpeg on the PATH");
        ImGui::TextDisabled("%s", audio);
        if (!layer.videoAudioError.empty())
            ImGui::TextWrapped("%s", layer.videoAudioError.c_str());
    }
    ImGui::Separator();
    if (ImGui::Button(uiText("Delete layer"))) removeSelected();
    ImGui::EndDisabled();
    ImGui::PopItemWidth();
    ImGui::PopID();
}

bool VisualizerEditor::openDocumentFile(const fs::path& path) {
    return openDocument(path);
}


// Las reglas del gesto de tiempo. Cada una esta escrita como frase porque cada
// una se puede romper por separado, y cuando se rompen no dan un numero raro:
// dan un editor que se comporta distinto segun por donde lo toques.
int VisualizerEditor::timeEditSelfCheck(std::string* report) {
    int failures = 0;
    std::string log;
    const auto fail = [&](const std::string& what) {
        log += "  FALLO: " + what + "\n";
        ++failures;
    };

    // Documento sintetico: diez segundos, sin capas ni marcadores, y sin iman.
    // El iman tiene su propio comportamiento y no es lo que 1.2 cambio; lo que
    // se comprueba aqui son los limites y quien cede ante el minimo.
    m_layers.clear();
    m_markers.clear();
    m_masterEffects.clear();
    m_durationMs = 10000.0;
    m_snapToGrid = false;

    const TimeRange base{2000.0f, 6000.0f};
    const auto edit = [&](TimeEdit which, double pointer) {
        return resolveTimeEdit(base, which, pointer, 0.0f, -1, 0.0, false,
                               nullptr);
    };

    // 1. Recortar la entrada NO mueve el final.
    if (edit(TimeEdit::Start, 3000.0).endMs != base.endMs)
        fail("recortar la entrada movio el final");
    // 2. Recortar el final NO mueve la entrada.
    if (edit(TimeEdit::End, 5000.0).startMs != base.startMs)
        fail("recortar el final movio la entrada");
    // 3. Mover conserva la duracion EXACTA.
    const TimeRange moved = edit(TimeEdit::Body, 500.0);
    if (std::abs((moved.endMs - moved.startMs) -
                 (base.endMs - base.startMs)) > 0.001f)
        fail("mover cambio la duracion");
    // 4. Ningun gesto deja el clip por debajo del minimo...
    for (const TimeEdit which : {TimeEdit::Start, TimeEdit::End, TimeEdit::Body})
        for (const double pointer : {-5000.0, 0.0, 5999.0, 6001.0, 15000.0}) {
            const TimeRange out = edit(which, pointer);
            if (out.endMs - out.startMs < kMinimumClipMs - 0.001f)
                fail("un gesto dejo el clip por debajo del minimo");
            // 5. ...ni lo saca del documento.
            if (out.startMs < -0.001f || out.endMs > 10000.001f)
                fail("un gesto saco el clip fuera del documento");
        }
    // 6. Mover contra el borde APOYA el clip, no lo encoge.
    const TimeRange pinned = edit(TimeEdit::Body, 99000.0);
    if (std::abs((pinned.endMs - pinned.startMs) -
                 (base.endMs - base.startMs)) > 0.001f)
        fail("mover contra el borde encogio el clip");
    if (std::abs(pinned.endMs - 10000.0f) > 0.001f)
        fail("mover contra el borde no apoyo el clip en el final");

    // 7. Y LA QUE FALLABA: teclear tiene que dar lo mismo que arrastrar.
    // Una entrada mas alla del final se paraba al arrastrarla y se llevaba el
    // final por delante al teclearla.
    const TimeRange dragged = edit(TimeEdit::Start, 9000.0);
    const TimeRange typed = clampTimeRange({9000.0f, base.endMs}, TimeEdit::Start);
    if (std::abs(dragged.startMs - typed.startMs) > 0.001f ||
        std::abs(dragged.endMs - typed.endMs) > 0.001f)
        fail("teclear un rango no da lo mismo que arrastrarlo");
    if (std::abs(typed.endMs - base.endMs) > 0.001f)
        fail("teclear una entrada pasada de rosca se llevo el final");

    // 8. La transicion se mide desde los BORDES DEL CLIP, no del documento.
    {
        Layer probe;
        probe.startMs = 2000.0f;
        probe.endMs = 6000.0f;
        probe.fadeInMs = 1000.0f;
        probe.fadeOutMs = 1000.0f;
        if (std::abs(clipFade(probe, 2000.0f)) > 0.001f)
            fail("la entrada no empieza cerrada en el borde del clip");
        if (std::abs(clipFade(probe, 2500.0f) - 0.5f) > 0.001f)
            fail("la entrada no sube recta");
        if (std::abs(clipFade(probe, 4000.0f) - 1.0f) > 0.001f)
            fail("en medio del clip la transicion no deja pasar todo");
        if (std::abs(clipFade(probe, 6000.0f)) > 0.001f)
            fail("la salida no acaba cerrada en el borde del clip");
        // Y mover el clip se la lleva: la misma distancia al borde da lo mismo.
        Layer moved = probe;
        moved.startMs += 3000.0f;
        moved.endMs += 3000.0f;
        if (std::abs(clipFade(moved, 5500.0f) - clipFade(probe, 2500.0f)) > 0.001f)
            fail("mover el clip dejo su transicion donde estaba");
        // Sin transicion, un clip deja pasar todo de punta a punta: un
        // documento de antes de esto tiene que verse exactamente igual.
        Layer plain = probe;
        plain.fadeInMs = plain.fadeOutMs = 0.0f;
        if (std::abs(clipFade(plain, 2000.0f) - 1.0f) > 0.001f ||
            std::abs(clipFade(plain, 6000.0f) - 1.0f) > 0.001f)
            fail("sin transicion, el clip no deja pasar todo");
        // Una entrada mas larga que el clip se sujeta en vez de apagarlo.
        Layer huge = probe;
        huge.fadeInMs = 99000.0f;
        huge.fadeOutMs = 0.0f;
        if (clipFade(huge, 6000.0f) < 0.999f)
            fail("una entrada mas larga que el clip lo apago entero");
    }

    if (report) {
        char head[128];
        std::snprintf(head, sizeof head, "time-edit: %s  (%d reglas)\n",
                      failures == 0 ? "OK" : "FALLOS", 8);
        *report = std::string(head) + log;
    }
    return failures;
}


// Las reglas de 1.3. Como las de 1.2, son REGLAS y no numeros: lo que puede
// romperse aqui no es un valor, es que deshacer deje el documento en un estado
// que no existio nunca.
int VisualizerEditor::undoSelfCheck(std::string* report) {
    int failures = 0;
    std::string log;
    const auto fail = [&](const std::string& what) {
        log += "  FALLO: " + what + "\n";
        ++failures;
    };

    m_layers.clear();
    m_markers.clear();
    m_masterEffects.clear();
    m_undoStack.clear();
    m_redoStack.clear();
    m_durationMs = 10000.0;
    m_nextId = 1;

    Effect effect;
    effect.id = m_nextId++;
    effect.type = EffectType::Shake;
    effect.startMs = 2000.0f;
    effect.endMs = 6000.0f;
    EffectKeyframe key;
    key.property = EffectProperty::Amount;
    key.atMs = 3000.0f;
    key.amount = 0.5f;
    effect.keys.push_back(key);
    m_masterEffects.push_back(effect);
    m_undoBaseline = serializeDocumentText();

    // Un movimiento: la barra y sus claves se van juntas mil ms a la derecha.
    m_pendingFx = UndoStep{};
    m_pendingFx.edit = TimeEdit::Body;
    m_pendingFx.layerId = -1;
    m_pendingFx.effectId = m_masterEffects[0].id;
    m_pendingFx.before = {m_masterEffects[0].startMs, m_masterEffects[0].endMs};
    m_masterEffects[0].startMs += 1000.0f;
    m_masterEffects[0].endMs += 1000.0f;
    m_masterEffects[0].keys[0].atMs += 1000.0f;

    if (!pushPendingTimeEdit()) fail("un movimiento real no dejo paso");
    // 1. El paso es una OPERACION, no una foto. Si esto se rompe, el ahorro de
    //    memoria desaparece sin que nada falle.
    if (m_undoStack.size() != 1 ||
        m_undoStack.back().kind != UndoStep::Kind::TimeEdit ||
        !m_undoStack.back().document.empty())
        fail("el paso se guardo como foto en vez de como operacion");

    // 2. Deshacer devuelve EXACTAMENTE donde estaba, claves incluidas.
    undo();
    if (std::abs(m_masterEffects[0].startMs - 2000.0f) > 0.001f ||
        std::abs(m_masterEffects[0].endMs - 6000.0f) > 0.001f)
        fail("deshacer no devolvio la barra a su sitio");
    if (std::abs(m_masterEffects[0].keys[0].atMs - 3000.0f) > 0.001f)
        fail("deshacer movio la barra pero dejo las claves donde estaban");

    // 3. Y rehacer lo vuelve a aplicar igual.
    redo();
    if (std::abs(m_masterEffects[0].startMs - 3000.0f) > 0.001f ||
        std::abs(m_masterEffects[0].keys[0].atMs - 4000.0f) > 0.001f)
        fail("rehacer no volvio a aplicar el movimiento");

    // 4. Recortar NO mueve las claves, ni al hacerlo ni al deshacerlo.
    undo();
    m_pendingFx = UndoStep{};
    m_pendingFx.edit = TimeEdit::End;
    m_pendingFx.layerId = -1;
    m_pendingFx.effectId = m_masterEffects[0].id;
    m_pendingFx.before = {m_masterEffects[0].startMs, m_masterEffects[0].endMs};
    m_masterEffects[0].endMs = 5000.0f;
    pushPendingTimeEdit();
    undo();
    if (std::abs(m_masterEffects[0].keys[0].atMs - 3000.0f) > 0.001f)
        fail("deshacer un recorte movio las claves");
    if (std::abs(m_masterEffects[0].endMs - 6000.0f) > 0.001f)
        fail("deshacer un recorte no devolvio el final");

    // 5. Un gesto que acaba donde empezo no es un paso.
    const std::size_t depth = m_undoStack.size();
    m_pendingFx = UndoStep{};
    m_pendingFx.edit = TimeEdit::Body;
    m_pendingFx.layerId = -1;
    m_pendingFx.effectId = m_masterEffects[0].id;
    m_pendingFx.before = {m_masterEffects[0].startMs, m_masterEffects[0].endMs};
    if (pushPendingTimeEdit() || m_undoStack.size() != depth)
        fail("un gesto que no movio nada dejo un paso");

    // 6. Un paso cuyo efecto ya no existe se descarta, no toca al vecino.
    m_pendingFx = UndoStep{};
    m_pendingFx.edit = TimeEdit::Body;
    m_pendingFx.layerId = -1;
    m_pendingFx.effectId = m_masterEffects[0].id;
    m_pendingFx.before = {m_masterEffects[0].startMs, m_masterEffects[0].endMs};
    m_masterEffects[0].startMs += 500.0f;
    m_masterEffects[0].endMs += 500.0f;
    pushPendingTimeEdit();
    Effect other = m_masterEffects[0];
    other.id = m_nextId++;
    other.startMs = 100.0f;
    other.endMs = 200.0f;
    m_masterEffects.clear();
    m_masterEffects.push_back(other);
    undo();
    if (std::abs(m_masterEffects[0].startMs - 100.0f) > 0.001f ||
        std::abs(m_masterEffects[0].endMs - 200.0f) > 0.001f)
        fail("un paso huerfano se aplico sobre otro efecto");

    // 7. Deshacer no mueve el cabezal. Un documento con un video que ya tiene
    //    su sonido se reconstruye al deshacer, el sincronizador vuelve a ver
    //    el WAV y pide el banco: si es el mismo, no se recarga, y el host -que
    //    pone el reloj a cero al cargar- no llega a tocarlo.
    // 8. Y cuando el banco SI cambia, el cabezal vuelve a donde estaba y la
    //    musica sigue: el reloj es del usuario, no del banco.
    {
        std::error_code ec;
        const fs::path fakeWav = fs::temp_directory_path(ec) / "fml-undo-check-video.wav";
        const fs::path fakeOgg = fs::temp_directory_path(ec) / "fml-undo-check-song.ogg";
        { std::ofstream(fakeWav, std::ios::binary) << "x"; }
        { std::ofstream(fakeOgg, std::ios::binary) << "x"; }
        VisualizerHost host;
        int loads = 0;
        double position = 4321.0;
        bool playing = true;
        bool ready = false;
        std::vector<std::string> loaded;
        host.loadOwnAudio = [&](const std::vector<std::string>& paths, std::string&) {
            // Como el de verdad: cargar limpia el reproductor.
            ++loads;
            loaded = paths;
            ready = true;
            position = 0.0;
            playing = false;
            return true;
        };
        host.ownAudioReady = [&] { return ready; };
        host.positionMs = [&] { return position; };
        host.seek = [&](double ms) { position = ms; };
        host.playing = [&] { return playing; };
        host.togglePlay = [&] { playing = !playing; };
        host.videoAudio = [&](const std::string&) {
            VisualizerVideoAudio audio;
            audio.state = VisualizerVideoAudio::State::Ready;
            audio.wavPath = fakeWav.u8string();
            return audio;
        };
        m_layers.clear();
        m_masterEffects.clear();
        m_undoStack.clear();
        m_redoStack.clear();
        m_audioBankPaths.clear();
        m_audioImported.clear();
        m_audioSongId.clear();
        m_transportRestart = false;
        Layer video;
        video.id = m_nextId++;
        video.type = LayerType::Video;
        video.source = "clip.mp4";
        video.startMs = 0.0f;
        video.endMs = 5000.0f;
        m_layers.push_back(video);
        m_audioAttempted = true;
        syncVideoAudio(host);
        if (m_audioAttempted) fail("el sonido del video no pidio el banco");
        applyDocumentAudio(host);
        if (loads != 1 || loaded.size() != 1) fail("el sonido del video no entro en el banco");
        if (std::abs(position - 4321.0) > 0.001 || !playing)
            fail("cargar el banco movio el cabezal o paro la musica");
        if (m_layers.empty() || m_layers[0].audioTrack != 0)
            fail("el video no quedo apuntando a su pista");
        // Deshacer: una foto, un cambio, y vuelta atras.
        m_undoBaseline = serializeDocumentText();
        m_layers[0].endMs = 4000.0f;
        pushUndoSnapshot("recorte");
        position = 2500.0;
        undo();
        if (m_layers.empty() || std::abs(m_layers[0].endMs - 5000.0f) > 0.001f)
            fail("deshacer no devolvio el clip de video");
        syncVideoAudio(host);
        applyDocumentAudio(host);
        if (loads != 1) fail("deshacer volvio a cargar el mismo banco");
        if (std::abs(position - 2500.0) > 0.001 || !playing)
            fail("deshacer movio el cabezal o paro la musica");
        if (m_layers.empty() || m_layers[0].audioTrack != 0)
            fail("tras deshacer el video no quedo apuntando a su pista");
        // Ahora el banco cambia de verdad: entra una cancion importada.
        m_audioImported = {fakeOgg.u8string()};
        applyDocumentAudio(host);
        if (loads != 2 || loaded.size() != 2) fail("un banco distinto no se cargo");
        if (std::abs(position - 2500.0) > 0.001 || !playing)
            fail("cambiar el banco movio el cabezal o paro la musica");
        if (m_layers.empty() || m_layers[0].audioTrack != 1)
            fail("el video no quedo detras de la cancion importada");
        m_audioImported.clear();
        m_audioBankPaths.clear();
        m_audioAttempted = false;
        m_layers.clear();
        fs::remove(fakeWav, ec);
        fs::remove(fakeOgg, ec);
    }

    if (report) {
        char head[128];
        std::snprintf(head, sizeof head, "undo: %s  (8 reglas)\n",
                      failures == 0 ? "OK" : "FALLOS");
        *report = std::string(head) + log;
    }
    return failures;
}


// Las reglas del sincronizador de video. Se alimenta la funcion pura con lo
// que un reproductor real haria -abrir despacio, perder la busqueda, terminar-
// y se mira que ordena. Cada regla es un fallo que se vio de verdad.
int VisualizerEditor::videoSelfCheck(std::string* report) {
    int failures = 0;
    std::string log;
    auto fail = [&](const char* what) {
        ++failures;
        log += std::string("  FALLO: ") + what + "\n";
    };
    auto view = [](std::uint64_t generation, int state, bool format,
                   double position, double duration) {
        VideoPlayerView v;
        v.loaded = true;
        v.generation = generation;
        v.state = state;
        v.formatReady = format;
        v.positionMs = position;
        v.durationMs = duration;
        return v;
    };
    auto input = [&](const VideoPlayerView& v, double local, double wall,
                     bool playing, bool active = true, bool exporting = false) {
        VideoSyncInput in;
        in.player = v;
        in.localMs = local;
        in.wallMs = wall;
        in.transportPlaying = playing;
        in.active = active;
        in.exporting = exporting;
        return in;
    };

    // 1. ENTRAR EN PAUSA: play primero, y la pausa solo cuando VLC dice que
    //    reproduce. Nunca durante la apertura, que es donde no es fiable.
    {
        VideoSyncMemory memory;
        VideoSyncCommands c = decideVideoSync(memory, input(view(1, 0, false, -1, -1), 0, 0, false));
        if (!c.play) fail("entrar en pausa no arranco el reproductor");
        c = decideVideoSync(memory, input(view(1, 1, false, -1, -1), 0, 16, false));
        if (c.pause) fail("se mando la pausa durante la apertura");
        c = decideVideoSync(memory, input(view(1, 3, true, 0, 10000), 0, 32, false));
        if (!c.pause) fail("VLC reproducia con el transporte parado y no se pauso");
        // Y una vez en pausa, no se insiste.
        c = decideVideoSync(memory, input(view(1, 4, true, 0, 10000), 0, 48, false));
        if (c.pause || c.resume) fail("en pausa y parado se siguio mandando ordenes");
    }

    // 2. REPRODUCTOR NUEVO: la memoria del anterior no vale. Antes esto
    //    dejaba un clip sin `play` para siempre.
    {
        VideoSyncMemory memory;
        decideVideoSync(memory, input(view(1, 0, false, -1, -1), 0, 0, true));
        decideVideoSync(memory, input(view(1, 3, true, 500, 10000), 500, 16, true));
        VideoSyncCommands c = decideVideoSync(memory, input(view(2, 0, false, -1, -1), 2500, 32, true));
        if (!c.play) fail("un reproductor nuevo no recibio play");
        c = decideVideoSync(memory, input(view(2, 3, true, 0, 10000), 2500, 48, true));
        if (std::abs(c.seekMs - 2500.0) > 0.5)
            fail("un reproductor nuevo no se llevo al instante del cabezal");
    }

    // 3. LA BUSQUEDA ESPERA. Sin formato o abriendo se perderia: se guarda y
    //    se manda cuando VLC esta listo.
    {
        VideoSyncMemory memory;
        decideVideoSync(memory, input(view(1, 0, false, -1, -1), 5000, 0, false));
        VideoSyncCommands c = decideVideoSync(memory, input(view(1, 1, false, -1, -1), 5000, 16, false));
        if (c.seekMs >= 0.0) fail("se busco durante la apertura, donde se pierde");
        c = decideVideoSync(memory, input(view(1, 3, false, 0, -1), 5000, 32, false));
        if (c.seekMs >= 0.0) fail("se busco sin formato");
        c = decideVideoSync(memory, input(view(1, 3, true, 0, 10000), 5000, 48, false));
        if (std::abs(c.seekMs - 5000.0) > 0.5) fail("la busqueda pendiente no se mando al estar listo");
    }

    // 4. TERMINADO Y DENTRO: se vuelve a arrancar y se lleva al instante.
    {
        VideoSyncMemory memory;
        decideVideoSync(memory, input(view(1, 0, false, -1, -1), 0, 0, false));
        decideVideoSync(memory, input(view(1, 3, true, 0, 10000), 0, 16, false));
        VideoSyncCommands c = decideVideoSync(memory, input(view(1, 6, true, -1, 10000), 3000, 1000, false));
        if (!c.play) fail("un video terminado no se volvio a arrancar al entrar dentro");
        c = decideVideoSync(memory, input(view(1, 3, true, 0, 10000), 3000, 1016, false));
        if (std::abs(c.seekMs - 3000.0) > 0.5) fail("tras rearrancar no se busco el instante");
        // 5. TERMINADO Y FUERA: nada. El video no tiene ese instante.
        VideoSyncMemory after;
        decideVideoSync(after, input(view(1, 0, false, -1, -1), 0, 0, false));
        c = decideVideoSync(after, input(view(1, 6, true, -1, 10000), 12000, 2000, false));
        if (c.play || c.seekMs >= 0.0) fail("se intento reproducir mas alla del final del medio");
    }

    // 6. DERIVA: reproduciendo, si el reloj de VLC se aleja del pedido, se
    //    corrige; y no se vuelve a medir justo despues de saltar.
    {
        VideoSyncMemory memory;
        decideVideoSync(memory, input(view(1, 0, false, -1, -1), 0, 0, true));
        decideVideoSync(memory, input(view(1, 3, true, 0, 60000), 0, 16, true));
        for (int i = 0; i < 20; ++i)
            decideVideoSync(memory, input(view(1, 3, true, 100.0 * i, 60000), 100.0 * i, 16.0 * i + 32, true));
        VideoSyncCommands c = decideVideoSync(memory, input(view(1, 3, true, 1000, 60000), 2100, 1000, true));
        if (std::abs(c.seekMs - 2100.0) > 0.5) fail("una deriva de mas de un segundo no se corrigio");
        c = decideVideoSync(memory, input(view(1, 3, true, 1000, 60000), 2116, 1016, true));
        if (c.seekMs >= 0.0) fail("se volvio a saltar antes de que VLC pudiera reflejar el salto");
    }

    // 7. EXPORTANDO: cada cuadro se pide, y nunca se reanuda.
    {
        VideoSyncMemory memory;
        decideVideoSync(memory, input(view(1, 0, false, -1, -1), 1000, 0, false, true, true));
        decideVideoSync(memory, input(view(1, 3, true, 0, 60000), 1000, 16, false, true, true));
        VideoSyncCommands c = decideVideoSync(memory, input(view(1, 4, true, 1000, 60000), 1033, 32, false, true, true));
        if (std::abs(c.seekMs - 1033.0) > 0.5) fail("exportando no se pidio el cuadro siguiente");
        if (c.resume) fail("exportando se reanudo la reproduccion");
    }

    // 8. ARRASTRAR EN PAUSA: un movimiento de mas de 8 ms busca; uno menor no.
    {
        VideoSyncMemory memory;
        decideVideoSync(memory, input(view(1, 0, false, -1, -1), 0, 0, false));
        decideVideoSync(memory, input(view(1, 4, true, 0, 60000), 0, 16, false));
        VideoSyncCommands c = decideVideoSync(memory, input(view(1, 4, true, 0, 60000), 5, 32, false));
        if (c.seekMs >= 0.0) fail("un movimiento de 5 ms en pausa disparo una busqueda");
        c = decideVideoSync(memory, input(view(1, 4, true, 0, 60000), 40, 48, false));
        if (std::abs(c.seekMs - 40.0) > 0.5) fail("un movimiento de 35 ms en pausa no busco");
    }

    // 9. MAS ALLA DEL FINAL no se busca: set_time ahi no produce EOF de forma
    //    consistente entre contenedores.
    {
        VideoSyncMemory memory;
        decideVideoSync(memory, input(view(1, 0, false, -1, -1), 0, 0, false));
        decideVideoSync(memory, input(view(1, 4, true, 0, 10000), 0, 16, false));
        VideoSyncCommands c = decideVideoSync(memory, input(view(1, 4, true, 0, 10000), 11000, 32, false));
        if (c.seekMs >= 0.0) fail("se busco mas alla del final del medio");
    }

    if (report) {
        char head[128];
        std::snprintf(head, sizeof head, "video: %s  (9 reglas)\n",
                      failures == 0 ? "OK" : "FALLOS");
        *report = std::string(head) + log;
    }
    return failures;
}

// Las reglas de mover en grupo. Se montan tres capas y dos efectos, se mete
// parte en la seleccion y se mueve al lider: lo que tiene que pasar con los
// demas esta escrito como frase porque cada frase se puede romper sola.
int VisualizerEditor::groupSelfCheck(std::string* report) {
    int failures = 0;
    std::string log;
    auto fail = [&](const char* what) {
        ++failures;
        log += std::string("  FALLO: ") + what + "\n";
    };
    auto make = [&](float start, float end) {
        Layer layer;
        layer.id = m_nextId++;
        layer.type = LayerType::Text;
        layer.startMs = start;
        layer.endMs = end;
        return layer;
    };
    auto fx = [&](float start, float end) {
        Effect effect;
        effect.id = m_nextId++;
        effect.type = EffectType::Blur;
        effect.startMs = start;
        effect.endMs = end;
        EffectKeyframe key;
        key.atMs = start + 100.0f;
        effect.keys.push_back(key);
        return effect;
    };
    m_layers.clear();
    m_masterEffects.clear();
    clearMultiSelection();
    m_layers.push_back(make(1000.0f, 3000.0f));   // A, lider
    m_layers.push_back(make(500.0f, 2000.0f));    // B, seguidor
    m_layers.push_back(make(4000.0f, 5000.0f));   // C, fuera del grupo
    m_layers[0].effects.push_back(fx(1200.0f, 1800.0f));   // efecto de A
    m_layers[1].effects.push_back(fx(600.0f, 900.0f));     // efecto de B, seguidora
    m_masterEffects.push_back(fx(2000.0f, 2500.0f));       // efecto del bus
    const int A = m_layers[0].id, B = m_layers[1].id, C = m_layers[2].id;
    const int fxA = m_layers[0].effects[0].id;
    const int fxB = m_layers[1].effects[0].id;
    const int fxMaster = m_masterEffects[0].id;
    m_multiLayers = {A, B};
    m_multiEffects = {{A, fxA}, {B, fxB}, {-1, fxMaster}};

    // 1. El grupo se mueve el MISMO delta que el lider, y lo de fuera no.
    moveMultiSelectionBy(300.0f, A, -1);
    if (std::abs(m_layers[1].startMs - 800.0f) > 0.001f ||
        std::abs(m_layers[1].endMs - 2300.0f) > 0.001f)
        fail("el seguidor no se movio lo mismo que el lider");
    if (std::abs(m_layers[2].startMs - 4000.0f) > 0.001f)
        fail("una capa fuera del grupo se movio");
    if (std::abs(m_masterEffects[0].startMs - 2300.0f) > 0.001f ||
        std::abs(m_masterEffects[0].keys[0].atMs - 2400.0f) > 0.001f)
        fail("el efecto del bus no viajo con sus claves");

    // 2. Un efecto cuya capa esta en el grupo NO se mueve dos veces: la capa
    //    se lo lleva. Aqui el lider es A y no se mueve en esta llamada, asi
    //    que su efecto tiene que quedarse donde estaba.
    if (std::abs(m_layers[0].effects[0].startMs - 1200.0f) > 0.001f)
        fail("el efecto de la capa lider se movio aparte de su capa");
    //    Y el de una capa SEGUIDORA se mueve una vez -con ella-, no dos.
    if (std::abs(m_layers[1].effects[0].startMs - 900.0f) > 0.001f)
        fail("el efecto de una capa seguidora se movio dos veces, o ninguna");

    // 3. Hacia atras, el grupo se acota por el que menos hueco tiene.
    const float room = multiSelectionLeftRoomMs(A, -1);
    if (std::abs(room - 800.0f) > 0.001f)
        fail("el hueco hacia atras no es el del seguidor mas cercano a cero");

    // 4. Con un efecto de lider cuya capa va en el grupo, la capa manda.
    if (!multiSelectionHasOthers(-1, fxA)) fail("un efecto con grupo no ve a los demas");

    // 5. Borrar el grupo borra a todos y solo a ellos, por identidad aunque
    //    el orden cambie.
    std::swap(m_layers[0], m_layers[2]);   // C pasa delante: los indices ya no valen
    deleteMultiSelection();
    if (m_layers.size() != 1 || m_layers[0].id != C)
        fail("borrar el grupo no dejo exactamente la capa de fuera");
    if (!m_masterEffects.empty()) fail("borrar el grupo no borro el efecto del bus");
    if (!m_multiLayers.empty() || !m_multiEffects.empty())
        fail("borrar el grupo dejo la seleccion viva");

    // Composition uses stable identities, skips locked objects, and maps screen
    // deltas back through Master rather than nudging in the wrong direction.
    m_layers={make(0,10000),make(0,10000),make(0,10000)};
    m_selected=0; m_multiLayers={m_layers[0].id,m_layers[1].id,m_layers[2].id};
    m_layers[2].locked=true;
    for(auto& l:m_layers) { l.x=100; l.y=200; }
    m_playheadMs=1000; m_compositionAtMs=1000; m_compositionScale=2; m_compositionRotation=90;
    nudgeCanvasSelection(10,0,1000);
    if(std::abs(m_layers[0].y-195)>.001f || std::abs(m_layers[1].y-195)>.001f || m_layers[2].y!=200)
        fail("empujar el grupo no respeto zoom/rotacion/bloqueo");
    if(!m_layers[0].tracks[static_cast<int>(LayerProperty::X)].keys.empty()) fail("empujar creo claves sin pedirlas");
    m_compositionBounds={{m_layers[0].id,20,30,60,70},{m_layers[1].id,80,30,120,70},{m_layers[2].id,150,30,170,70}};
    m_alignToSelection=false; alignComposition(viz::VisualAlign::Left);
    if(std::abs(m_layers[0].y-205)>.001f || std::abs(m_layers[1].y-235)>.001f || m_layers[2].y!=200)
        fail("alinear bordes no respeto la transformacion o cambio un bloqueado");
    const float stale=m_layers[0].y; alignComposition(viz::VisualAlign::Right);
    if(m_layers[0].y!=stale) fail("alinear reutilizo limites caducados");
    // 10. Encuadrar: la seleccion cabe en el lienzo con margen, escalada
    //     proporcionalmente alrededor de su centro; el bloqueado no se toca.
    m_compositionScale=1; m_compositionRotation=0; m_compositionAtMs=1000; m_frameMargin=0.05f;
    m_canvasWidth=1280; m_canvasHeight=720;
    for(auto& l:m_layers) { l.x=100; l.y=200; l.scaleX=1; l.scaleY=1; }
    m_compositionBounds={{m_layers[0].id,20,30,60,70},{m_layers[1].id,80,30,120,70},{m_layers[2].id,150,30,170,70}};
    frameComposition(false);
    // Union [20..120]x[30..70]; sitio [64..1216]x[36..684]; k=11.52; el
    // centro (70,50) va a (640,360) y el primer objeto (pivote 40,50) a (294.4,360).
    if(std::abs(m_layers[0].scaleX-11.52f)>.01f || std::abs(m_layers[0].scaleY-11.52f)>.01f ||
       std::abs(m_layers[0].x-354.4f)>.05f || std::abs(m_layers[0].y-510.0f)>.05f)
        fail("encuadrar no escalo y centro la seleccion como debia");
    if(m_layers[2].x!=100 || m_layers[2].scaleX!=1) fail("encuadrar toco un objeto bloqueado");
    if(std::abs(m_compositionAtMs-m_playheadMs)<=.5f) fail("encuadrar no invalido los limites medidos");
    m_compositionBounds.clear(); m_compositionScale=1; m_compositionRotation=0;
    clearMultiSelection(); m_selected=-1;
    m_layers.clear();
    m_masterEffects.clear();
    if (report) {
        char head[128];
        std::snprintf(head, sizeof head, "group/composition: %s  (10 reglas)\n",
                      failures == 0 ? "OK" : "FALLOS");
        *report = std::string(head) + log;
    }
    VisualizerEditor anchored;
    anchored.m_canvasWidth=1280; anchored.m_canvasHeight=720;
    Layer sample=make(0,10000);
    sample.x=100; sample.y=200;
    PropertyKey first; first.atMs=0; first.value=100; first.easing=8;
    first.curve={{.25f,-.5f,.75f,1.5f}};
    PropertyKey last=first; last.atMs=2000; last.value=500;
    sample.tracks[static_cast<int>(LayerProperty::X)].keys={first,last};
    anchored.m_layers={sample};
    std::vector<Keyframe> before;
    for(int instant=0;instant<=2000;instant+=100) before.push_back(anchored.evaluateCanvasLayer(anchored.m_layers[0],static_cast<float>(instant)));
    for(int anchor=0;anchor<=9;++anchor) {
        anchored.setCanvasAnchor(anchored.m_layers[0],anchor);
        for(int instant=0;instant<=2000;instant+=100) {
            const auto now=anchored.evaluateCanvasLayer(anchored.m_layers[0],static_cast<float>(instant));
            if(std::abs(now.x-before[instant/100].x)>.001f || std::abs(now.y-before[instant/100].y)>.001f)
                fail("cambiar anclaje altero la trayectoria Bezier");
        }
    }
    anchored.m_layers[0].locked=true; anchored.setCanvasAnchor(anchored.m_layers[0],5);
    anchored.placeLayerPosition(anchored.m_layers[0],0,0,0);
    if(anchored.m_layers[0].canvasAnchor!=9 || anchored.evaluateCanvasLayer(anchored.m_layers[0],0).x!=100)
        fail("anclaje o centrado modifico objeto bloqueado");
    anchored.m_layers[0].locked=false;
    anchored.resetHistory();
    anchored.setCanvasAnchor(anchored.m_layers[0],5); anchored.pushUndoSnapshot("Anclaje");
    anchored.undo();
    if(anchored.m_layers[0].canvasAnchor!=9) fail("undo perdio anclaje");
    anchored.redo();
    if(anchored.m_layers[0].canvasAnchor!=5) fail("redo perdio anclaje");
    anchored.m_canvasWidth=720; anchored.m_canvasHeight=1280;
    const auto portrait=anchored.evaluateCanvasLayer(anchored.m_layers[0],0);
    if(std::abs(portrait.x+180)>.001f || std::abs(portrait.y-480)>.001f)
        fail("anclaje central no siguio formato vertical");
    anchored.placeLayerPosition(anchored.m_layers[0],360,640,0);
    const auto centered=anchored.evaluateCanvasLayer(anchored.m_layers[0],0);
    if(centered.x!=360 || centered.y!=640) fail("centrado duplico el desplazamiento del anclaje");
    if(!anchored.applyDocumentText(anchored.serializeDocumentText()) || anchored.m_layers[0].canvasAnchor!=5)
        fail("anclaje no persistio");
    auto legacyDocument=nlohmann::json::parse(anchored.serializeDocumentText());
    legacyDocument["layers"][0].erase("canvasAnchor");
    if(!anchored.applyDocumentText(legacyDocument.dump()) || anchored.m_layers[0].canvasAnchor!=0)
        fail("documento antiguo recibio anclaje automatico");
    if(report) *report=std::string("group/composition + anchors: ")+(failures ? "FALLOS\n" : "OK\n")+log;
    return failures;
}

// Las reglas de las claves. Se monta una capa con claves de X e Y en el
// mismo instante y otra mas lejos, y un efecto con dos claves, y se mira que
// hace cada gesto.
int VisualizerEditor::keySelfCheck(std::string* report) {
    int failures = 0;
    std::string log;
    auto fail = [&](const char* what) {
        ++failures;
        log += std::string("  FALLO: ") + what + "\n";
    };
    m_layers.clear();
    m_masterEffects.clear();
    m_selectedKeys.clear();
    Layer layer;
    layer.id = m_nextId++;
    layer.type = LayerType::Text;
    layer.startMs = 0.0f;
    layer.endMs = 5000.0f;
    auto key = [](float at, float value) {
        PropertyKey k;
        k.atMs = at;
        k.value = value;
        return k;
    };
    const auto X = static_cast<std::size_t>(LayerProperty::X);
    const auto Y = static_cast<std::size_t>(LayerProperty::Y);
    layer.tracks[X].keys = {key(1000.0f, 100.0f), key(3000.0f, 300.0f)};
    layer.tracks[Y].keys = {key(1000.0f, 50.0f)};
    m_layers.push_back(layer);
    const int id = m_layers[0].id;
    m_layers[0].tracks[X].keys.insert(m_layers[0].tracks[X].keys.begin()+1,key(1006,101));
    if(keysAt(id,-1,1000).size()!=2 || keysAt(id,-1,1000,8).size()!=3)
        fail("la expansion densa no distinguio claves cercanas del instante exacto");
    m_layers[0].tracks[X].keys.erase(m_layers[0].tracks[X].keys.begin()+1);

    // 1. Un rombo son TODAS las propiedades de su instante.
    selectKeysAt(id, -1, 1000.0f, false);
    if (m_selectedKeys.size() != 2) fail("el rombo de 1000 ms no selecciono X e Y");

    // 2. Ctrl sobre otro rombo suma; Ctrl sobre uno ya dentro lo quita.
    selectKeysAt(id, -1, 3000.0f, true);
    if (m_selectedKeys.size() != 3) fail("Ctrl+clic no sumo el rombo de 3000 ms");
    selectKeysAt(id, -1, 1000.0f, true);
    if (m_selectedKeys.size() != 1 || std::abs(m_selectedKeys[0].atMs - 3000.0f) > 0.5f)
        fail("Ctrl+clic sobre un rombo ya seleccionado no lo quito");

    // 3. Borrar borra SOLO lo seleccionado.
    deleteSelectedKeys();
    if (m_layers[0].tracks[X].keys.size() != 1 || m_layers[0].tracks[Y].keys.size() != 1)
        fail("borrar las seleccionadas se llevo claves que no estaban seleccionadas");
    if (!m_selectedKeys.empty()) fail("borrar dejo la seleccion viva");

    // 4. La curva se aplica al tramo que ENTRA en la clave seleccionada: la
    //    guarda la clave anterior. Elegir la clave de 4000 ms modela el tramo
    //    1000->4000, que vive en la clave de 1000; la de 4000 no cambia. Y
    //    la primera clave de una propiedad -la unica de Y- modela su salida,
    //    que no existe: no se toca.
    m_layers[0].tracks[X].keys.push_back(key(4000.0f, 400.0f));
    selectKeysAt(id, -1, 4000.0f, false);
    applyCurveToSelectedKeys(3, {{0.1f, 0.2f, 0.3f, 0.4f}});
    if (m_layers[0].tracks[X].keys[0].easing != 3)
        fail("la curva no llego al tramo que entra en la clave seleccionada");
    if (m_layers[0].tracks[X].keys[1].easing == 3)
        fail("la curva se guardo en la clave seleccionada en vez de en el tramo que entra");
    if (m_layers[0].tracks[Y].keys[0].easing == 3)
        fail("una clave sola, sin tramo, recibio curva");
    selectKeysAt(id, -1, 1000.0f, false);
    applyCurveToSelectedKeys(5, {{0.1f, 0.2f, 0.3f, 0.4f}});
    if (m_layers[0].tracks[X].keys[0].easing != 5)
        fail("la primera clave no modelo su salida");

    // 5. Quitar toda la animacion CONGELA el valor del instante actual.
    m_playheadMs = 4000.0f;
    deleteAllKeysOf(id, -1);
    if (!m_layers[0].tracks[X].keys.empty() || !m_layers[0].tracks[Y].keys.empty())
        fail("quitar todas las claves dejo alguna");
    if (std::abs(staticProperty(m_layers[0], LayerProperty::X) - 400.0f) > 0.01f)
        fail("quitar la animacion no dejo el valor que habia en el cabezal");

    // 6. Lo mismo con un efecto del bus: identidad, no posicion.
    Effect effect;
    effect.id = m_nextId++;
    effect.type = EffectType::Blur;
    effect.startMs = 0.0f;
    effect.endMs = 5000.0f;
    EffectKeyframe a; a.atMs = 500.0f; a.property = EffectProperty::Amount; a.amount = 2.0f;
    EffectKeyframe b; b.atMs = 500.0f; b.property = EffectProperty::Speed; b.amount = 1.0f;
    EffectKeyframe c; c.atMs = 2500.0f; c.property = EffectProperty::Amount; c.amount = 8.0f;
    effect.keys = {a, b, c};
    m_masterEffects.push_back(effect);
    selectKeysAt(-1, effect.id, 500.0f, false);
    if (m_selectedKeys.size() != 2) fail("el rombo del efecto no selecciono sus dos propiedades");
    deleteSelectedKeys();
    if (m_masterEffects[0].keys.size() != 1 ||
        std::abs(m_masterEffects[0].keys[0].atMs - 2500.0f) > 0.5f)
        fail("borrar las claves del efecto no dejo exactamente la otra");

    m_layers.clear();
    m_masterEffects.clear();
    m_selectedKeys.clear();
    if (report) {
        char head[128];
        std::snprintf(head, sizeof head, "keys: %s  (6 reglas)\n",
                      failures == 0 ? "OK" : "FALLOS");
        *report = std::string(head) + log;
    }
    return failures;
}

// Las reglas del carril de automatizacion (1.4). La primera es la que sostiene
// todo el modo avanzado, y por eso va primera: si dibujar una curva cambiara lo
// que se evalua, el modo avanzado dejaria de ser una VISTA y pasaria a ser una
// forma distinta de sonar segun como tuvieras puesta la interfaz.
int VisualizerEditor::automationSelfCheck(std::string* report) {
    int failures = 0;
    std::string log;
    const auto fail = [&](const std::string& what) {
        log += "  FALLO: " + what + "\n";
        ++failures;
    };

    m_layers.clear();
    m_markers.clear();
    m_masterEffects.clear();
    m_automationClips.clear();
    m_durationMs = 10000.0;
    m_nextId = 1;

    Effect effect;
    effect.id = m_nextId++;
    effect.type = EffectType::Glitch;   // declara Amount y un parametro propio
    effect.startMs = 0.0f;
    effect.endMs = 10000.0f;
    effect.amount = 0.4f;
    for (int step = 0; step < 3; ++step) {
        EffectKeyframe key;
        key.property = EffectProperty::Amount;
        key.atMs = static_cast<float>(step) * 2000.0f;
        key.amount = 0.2f + 0.3f * static_cast<float>(step);
        effect.keys.push_back(key);
    }
    m_masterEffects.push_back(effect);

    const auto sample = [&]() {
        std::string out;
        for (float at = 0.0f; at <= 6000.0f; at += 500.0f) {
            char row[64];
            std::snprintf(row, sizeof row, "%.6f;",
                          evaluateEffectPropertyBase(m_masterEffects[0],
                                                 EffectProperty::Amount, at));
            out += row;
        }
        return out;
    };

    // 1. LA REGLA QUE SOSTIENE EL MODO AVANZADO.
    const std::string before = sample();
    toggleAutomationClip(-1, m_masterEffects[0].id, EffectProperty::Amount);
    if (sample() != before)
        fail("anadir un carril cambio lo que se evalua");
    if (!advancedMode()) fail("con un carril, el documento no esta en avanzado");

    // 2. Silenciar tampoco: el silencio es del DIBUJO.
    if (AutomationClip* clip = automationClipFor(-1, m_masterEffects[0].id,
                                                 EffectProperty::Amount)) {
        clip->muted = true;
        if (sample() != before) fail("silenciar un carril cambio la evaluacion");
        clip->muted = false;
    } else {
        fail("el carril recien creado no se encuentra");
    }

    // 3. Sobrevive a guardar y abrir, CON su parametro. Intensidad es el caso
    //    que se pierde si el numero se recorta contra la serie de parametros
    //    propios, porque vale 0 y no es de la serie.
    const std::string text = serializeDocumentText();
    if (text.find("automationClips") == std::string::npos)
        fail("los carriles no se guardaron");
    m_automationClips.clear();
    if (!applyDocumentText(text)) {
        fail("el documento con carriles no se pudo abrir");
    } else if (m_automationClips.size() != 1 ||
               m_automationClips[0].property != EffectProperty::Amount) {
        fail("el carril de Intensidad se abrio como otro parametro");
    }

    // 3b. El mismo ida y vuelta para el TIPO DE CAPA, que es donde vivia un
    //     recorte escrito a mano: estaba clavado a 9, asi que el tipo 10 se
    //     habria abierto como osciloscopio, sin error y sin aviso. Es el mismo
    //     fallo que dejo mudos dos efectos hasta que `fxLastType()` existio.
    {
        Layer probe;
        probe.id = m_nextId++;
        probe.type = static_cast<LayerType>(
            static_cast<int>(LayerType::Count) - 1);
        probe.startMs = 0.0f;
        probe.endMs = 5000.0f;
        const LayerType wanted = probe.type;
        m_layers.push_back(probe);
        const std::string doc = serializeDocumentText();
        m_layers.clear();
        if (!applyDocumentText(doc))
            fail("el documento con la capa nueva no se pudo abrir");
        else if (m_layers.empty() || m_layers[0].type != wanted)
            fail("el ultimo tipo de capa se abrio recortado al anterior");
        m_layers.clear();
    }

    // 4. Un documento sin carriles no escribe la clave: una version anterior
    //    tiene que abrirlo exactamente igual que antes de que 1.4 existiera.
    m_automationClips.clear();
    if (serializeDocumentText().find("automationClips") != std::string::npos)
        fail("un documento sin carriles escribio la clave igualmente");
    if (advancedMode()) fail("sin carriles, el documento dice estar en avanzado");

    // 5. Pedirlo dos veces lo quita.
    toggleAutomationClip(-1, m_masterEffects[0].id, EffectProperty::Amount);
    toggleAutomationClip(-1, m_masterEffects[0].id, EffectProperty::Amount);
    if (!m_automationClips.empty()) fail("crear el mismo carril dos veces no lo quito");

    // 6. No se ofrece un parametro que el efecto no declara: seria una curva
    //    que no hace nada, y nada avisaria.
    if (fxSpecFor(EffectType::Glitch, EffectProperty::Amount) == nullptr)
        fail("Glitch dice no tener intensidad");
    if (fxSpecFor(EffectType::Spin, paramProperty(5)) != nullptr)
        fail("se ofrece un parametro que el efecto no declara");

    if (report) {
        char head[128];
        std::snprintf(head, sizeof head, "automation: %s  (7 reglas)\n",
                      failures == 0 ? "OK" : "FALLOS");
        *report = std::string(head) + log;
    }
    return failures;
}


// Las reglas del carril de disparos (1.5). La primera es la de siempre en esta
// reforma: lo nuevo no puede cambiar lo viejo.
int VisualizerEditor::triggerSelfCheck(std::string* report) {
    int failures = 0;
    std::string log;
    const auto fail = [&](const std::string& what) {
        log += "  FALLO: " + what + "\n";
        ++failures;
    };

    m_layers.clear();
    m_markers.clear();
    m_masterEffects.clear();
    m_triggerLanes.clear();
    m_tempo.clear();
    m_tempo.push_back({0.0, 120.0f});
    m_durationMs = 10000.0;
    m_nextId = 1;

    VisualizerHost host;   // sin audio: la puerta devuelve neutro a proposito
    Effect effect;
    effect.id = m_nextId++;
    effect.type = EffectType::Pulse;
    effect.beatSync = true;
    effect.audioBand = EffectAudioBand::Off;
    effect.attackMs = 20.0f;
    effect.decayMs = 200.0f;

    // 1. LA GARANTIA: sin carril, exactamente lo de antes.
    std::string before;
    for (float at = 0.0f; at <= 4000.0f; at += 250.0f) {
        char row[48];
        std::snprintf(row, sizeof row, "%.6f;", effectImpulse(host, effect, at));
        before += row;
    }
    TriggerLane lane;
    lane.id = m_nextId++;
    lane.name = "prueba";
    lane.atMs = {1000.0f, 2000.0f, 3500.0f};
    m_triggerLanes.push_back(lane);
    std::string after;
    for (float at = 0.0f; at <= 4000.0f; at += 250.0f) {
        char row[48];
        std::snprintf(row, sizeof row, "%.6f;", effectImpulse(host, effect, at));
        after += row;
    }
    if (after != before)
        fail("un carril que nadie usa cambio como suena un efecto");

    // 2. Antes del primer disparo, reposo. No a mitad de una caida.
    effect.triggerLaneId = lane.id;
    if (effectImpulse(host, effect, 500.0f) != 0.0f)
        fail("el efecto sonaba antes del primer disparo");

    // 3. El disparo arranca la envolvente: en el instante justo esta abajo, y
    //    al cumplirse el ataque esta arriba.
    if (effectImpulse(host, effect, 1000.0f) > 0.001f)
        fail("en el instante del disparo la envolvente no empieza en cero");
    if (effectImpulse(host, effect, 1020.0f) < 0.99f)
        fail("al cumplirse el ataque la envolvente no llego arriba");
    // Y vuelve a arrancar en el disparo siguiente, no sigue cayendo.
    if (effectImpulse(host, effect, 2020.0f) < 0.99f)
        fail("el segundo disparo no reinicio la envolvente");

    // 4. El ultimo disparo es el ANTERIOR, no el siguiente.
    if (lastTriggerAt(lane, 1500.0f) != 1000.0f)
        fail("se tomo un disparo que aun no habia ocurrido");
    if (lastTriggerAt(lane, 999.0f) != -1.0f)
        fail("antes del primero se devolvio un disparo");
    if (lastTriggerAt(lane, 9000.0f) != 3500.0f)
        fail("despues del ultimo no se mantiene el ultimo");

    // 5. Un acorde es UN disparo. Tres notas a la vez reiniciando tres veces
    //    suenan igual y cuestan el triple.
    m_noteMarkers.clear();
    for (int key = 0; key < 3; ++key)
        m_noteMarkers.push_back({1000.0, 0.0, 0, key, key});
    m_noteMarkers.push_back({2000.0, 0.0, 0, 0, 0});
    const int fromChart = addTriggerLaneFromStrum(0);
    const TriggerLane* built = triggerLaneById(fromChart);
    if (!built || built->atMs.size() != 2)
        fail("un acorde no se conto como un solo disparo");

    // 6. Borrar un carril DESATA a quien lo usaba, en vez de dejarlo apuntando
    //    a la nada -que seria un efecto que no vuelve a dispararse y nada lo
    //    explica-.
    m_masterEffects.push_back(effect);
    m_masterEffects[0].triggerLaneId = lane.id;
    removeTriggerLane(lane.id);
    if (m_masterEffects[0].triggerLaneId != -1)
        fail("borrar un carril dejo un efecto atado a la nada");

    // 7. Los carriles sobreviven a guardar y abrir, y salen ordenados.
    m_triggerLanes.clear();
    TriggerLane messy;
    messy.id = m_nextId++;
    messy.name = "desordenado";
    messy.atMs = {900.0f, 100.0f, 500.0f};
    m_triggerLanes.push_back(messy);
    const std::string doc = serializeDocumentText();
    m_triggerLanes.clear();
    if (!applyDocumentText(doc)) {
        fail("el documento con carriles no se pudo abrir");
    } else if (m_triggerLanes.size() != 1 ||
               !std::is_sorted(m_triggerLanes[0].atMs.begin(),
                               m_triggerLanes[0].atMs.end())) {
        fail("los carriles no sobrevivieron ordenados");
    }

    m_patterns={};
    const int patternId=m_patterns.addPattern("Drums",2000);
    const int trackId=m_patterns.addTrack();
    m_patterns.addEvent(patternId,100,0.5f,50,0);
    m_patterns.addEvent(patternId,300,1.0f,50,1);
    m_patterns.place(patternId,trackId,1000);
    effect.patternId=patternId; effect.patternLane=0; effect.triggerLaneId=-1;
    effect.type=EffectType::Blur; effect.amount=10;
    if (std::abs(drivenEffectAmount(host,effect,1120)-5)>0.0001f) fail("pattern no controla Blur / velocity");
    effect.type=EffectType::Pulse;
    const float peak=drivenEffectAmount(host,effect,1120);
    m_advancedView=false;
    if (std::abs(drivenEffectAmount(host,effect,1120)-peak)>0.0001f) fail("basico desactiva patterns");
    m_advancedView=true;
    if (std::abs(drivenEffectAmount(host,effect,1120)-peak)>0.0001f) fail("la UI altera la evaluacion");
    if (drivenEffectAmount(host,effect,1320)>=peak) fail("otra fila disparo Kick");
    effect.patternId=987654;
    if (drivenEffectAmount(host,effect,1120)!=0) fail("pattern ausente sustituido por beats");
    effect.patternId=patternId;
    m_masterEffects={effect};
    m_automationClips={{-1,effect.id,EffectProperty::Speed,false}};
    const std::string patternDoc=serializeDocumentText();
    if (!applyDocumentText(patternDoc) || m_masterEffects[0].patternId!=patternId ||
        m_masterEffects[0].patternLane!=0 || m_patterns.patterns.size()!=1 ||
        m_automationClips[0].property!=EffectProperty::Speed) fail("roundtrip de pattern / Speed");
    resetHistory();
    m_patterns.pattern(patternId)->name="Changed";
    markDirty(); pushUndoSnapshot("Renombrar pattern");
    undo();
    if (!m_patterns.pattern(patternId) || m_patterns.pattern(patternId)->name!="Drums") fail("undo de pattern");
    redo();
    if (!m_patterns.pattern(patternId) || m_patterns.pattern(patternId)->name!="Changed") fail("redo de pattern");
    resetProject(10000,false);
    if (!m_patterns.patterns.empty() || !m_triggerLanes.empty() || !m_automationClips.empty()) fail("nuevo proyecto hereda patterns");

    if (fxCatalog().size()!=50 || fxOf(EffectType::Feedback).type!=EffectType::Feedback ||
        fxOf(EffectType::Perspective).type!=EffectType::Perspective ||
        static_cast<int>(EffectType::Perspective)!=31 ||
        static_cast<int>(EffectType::Camera3D)!=32 ||
        fxOf(EffectType::Camera3D).type!=EffectType::Camera3D)
        fail("catalogo / IDs publicados de efectos");
    int creativeIndex=0;
    for (const auto& spec:fx::creativeCatalog()) {
        const auto type=static_cast<EffectType>(static_cast<int>(EffectType::Bloom)+creativeIndex+(creativeIndex>=13 ? 1 : 0));
        ++creativeIndex;
        Effect e=makeEffect(type,100,2100);
        if (effectMasterOnly(type)) fail("filtro nuevo no disponible en objetos");
        const float first=e.params[0];
        EffectKeyframe a; a.property=paramProperty(0); a.atMs=100; a.amount=first;
        EffectKeyframe b=a; b.atMs=1100; b.amount=first+1;
        e.keys={a,b};
        const auto sample=creativePassFor(host,e,600);
        if (!sample.active() || sample.type!=spec.type || std::abs(sample.params[0]-first-.5f)>.0001f)
            fail("parametro nuevo no interpola");
        if (creativePassFor(host,e,2100).active()) fail("filtro rebasa el extremo exclusivo");
        m_masterEffects.push_back(e);
    }
    const std::string creativeDoc=serializeDocumentText();
    if (!applyDocumentText(creativeDoc) || m_masterEffects.size()!=fx::creativeCatalog().size() ||
        m_masterEffects.back().type!=EffectType::Starburst) fail("roundtrip del bundle");
    const auto passes=masterPostProcess(host,600);
    if (passes.creative.size()!=fx::creativeCatalog().size() || passes.creative.front().type!=fx::CreativeType::Bloom ||
        passes.creative.back().type!=fx::CreativeType::Starburst) fail("orden de filtros en Master");
    m_masterEffects={makeEffect(EffectType::Blur,0,5000),makeEffect(EffectType::Glow,0,5000)};
    const auto softPost=masterPostProcess(host,1000);
    if(softPost.creative.size()!=2 || softPost.creative[0].type!=fx::CreativeType::Blur2D || softPost.blurPx!=0 || masterTransform(host,1000).glow!=0)
        fail("Blur/Glow suaves duplican la aproximacion antigua");
    const auto softDocument=serializeDocumentText();
    if(!applyDocumentText(softDocument) || masterPostProcess(host,1000).creative.size()!=2)
        fail("modos suaves no sobreviven al guardado");
    for(auto& e:m_masterEffects) e.params[5]=0;
    const auto classicPost=masterPostProcess(host,1000);
    if(!classicPost.creative.empty() || classicPost.blurPx<=0 || masterTransform(host,1000).glow<=0)
        fail("modo clasico no conserva Blur/Glow originales");
    auto legacyLights=nlohmann::json::parse(serializeDocumentText());
    for(auto& e:legacyLights["masterEffects"]) e.erase("params");
    if(!applyDocumentText(legacyLights.dump()) || !masterPostProcess(host,1000).creative.empty())
        fail("proyecto sin parametros nuevos se migro a suave sin pedirlo");
    // La rotacion que acompana al zoom y al pulso: un zoom quieto con 30
    // grados gira 30 (la cantidad en cero no la anula), refinado o clasico;
    // sin el parametro no gira nada; y el pulso gira exactamente con el
    // mismo impulso con el que escala.
    {
        Effect zoom=makeEffect(EffectType::CameraZoom,0,5000); zoom.amount=0; zoom.params[2]=30;
        m_masterEffects={zoom};
        if(std::abs(masterTransform(host,1000).rotation-30)>.01f) fail("el zoom no gira lo que dice su rotacion");
        m_masterEffects[0].refined=false;
        if(std::abs(masterTransform(host,1000).rotation-30)>.01f) fail("un zoom clasico ignora su rotacion");
        m_masterEffects[0].params[2]=0;
        if(masterTransform(host,1000).rotation!=0) fail("un zoom sin rotacion gira");
        Effect pulse=makeEffect(EffectType::Pulse,0,5000); pulse.params[10]=20;
        m_masterEffects={pulse};
        bool moved=false;
        for(float at=200;at<3000;at+=37) {
            const auto t=masterTransform(host,at);
            const float impulse=(t.scale-1)/pulse.amount;
            if(std::abs(impulse)>.001f) moved=true;
            if(std::abs(t.rotation-20*impulse)>.01f) { fail("el pulso no gira con el mismo impulso con el que escala"); break; }
        }
        if(!moved) fail("el pulso de la regla nunca late");
        const std::string turnedDoc=serializeDocumentText();
        if(!applyDocumentText(turnedDoc) || m_masterEffects.empty() || m_masterEffects[0].params[10]!=20) fail("la rotacion del pulso no sobrevive al guardado");
    }
    resetProject(10000,false);

    // Exercise real ImGui layout without an OS window, renderer or user files.
    if (!ImGui::GetCurrentContext()) {
        ImGui::CreateContext(); auto& io=ImGui::GetIO();
        io.IniFilename=nullptr; io.LogFilename=nullptr; io.DisplaySize=ImVec2(1440,900); io.DeltaTime=1.0f/60;
        unsigned char* pixels=nullptr; int w=0,h=0; io.Fonts->GetTexDataAsRGBA32(&pixels,&w,&h);
        createPatternPreset(1,host); placeSelectedPattern(0); m_advancedView=true;
        for (int frame=0;frame<6;++frame) {
            ImGui::NewFrame(); ImGui::SetNextWindowSize(frame<3 ? ImVec2(1300,820) : ImVec2(960,650));
            ImGui::Begin("advanced layout regression"); drawAdvancedWorkspace(host); ImGui::End(); ImGui::Render();
            if (!ImGui::GetDrawData() || ImGui::GetDrawData()->TotalVtxCount==0) fail("espacio avanzado no dibujo UI");
        }
        ImGui::DestroyContext();
    }
    failures+=workspaceSelfCheck(log);
    failures+=midiImportSelfCheck(log);
    failures+=patternEditingSelfCheck(log);
    if (report) {
        char head[128];
        std::snprintf(head, sizeof head, "triggers/patterns: %s  (legacy + bindings, undo, layout)\n",
                      failures == 0 ? "OK" : "FALLOS");
        *report = std::string(head) + log;
    }
    return failures;
}

// Las reglas de los vinculos a patterns.
int VisualizerEditor::linkSelfCheck(std::string* report) {
    int failures = 0;
    std::string log;
    const auto fail = [&](const std::string& what) {
        log += "  FALLO: " + what + "\n";
        ++failures;
    };
    const auto close = [](double a, double b) { return std::abs(a - b) < 0.01; };
    resetProject(10000, false);
    // Un pattern con un golpe en 1000 ms a velocity 1 y otro en 3000 a 0.5,
    // colocado en un track desde 0.
    const int patternId = m_patterns.addPattern("Kick", 4000.0);
    m_patterns.addEvent(patternId, 1000.0, 1.0f, 0.0, 0);
    m_patterns.addEvent(patternId, 3000.0, 0.5f, 0.0, 1);
    const int trackId = m_patterns.addTrack();
    m_patterns.place(patternId, trackId, 0.0);

    Layer layer;
    layer.id = m_nextId++;
    layer.type = LayerType::Text;
    layer.startMs = 0.0f;
    layer.endMs = 5000.0f;
    layer.x = 100.0f;
    PatternLink link;
    link.property = static_cast<int>(LayerProperty::X);
    link.patternId = patternId;
    link.amount = 50.0f;
    link.attackMs = 10.0f;
    link.decayMs = 100.0f;
    layer.patternLinks.push_back(link);
    m_layers.push_back(layer);
    const Layer& bound = m_layers.back();

    // 1. Antes del primer golpe, nada; en el golpe, la cantidad entera; y
    //    despues de la caida, otra vez nada.
    if (!close(evaluateLayer(bound, 500.0f).x, 100.0)) fail("antes del primer golpe la propiedad se movio");
    if (!close(evaluateLayer(bound, 1010.0f).x, 150.0)) fail("en el golpe no se sumo la cantidad");
    if (!close(evaluateLayer(bound, 1500.0f).x, 100.0)) fail("tras la caida el golpe no se fue");
    // 2. La velocity escala el golpe.
    if (!close(evaluateLayer(bound, 3010.0f).x, 125.0)) fail("la velocity del golpe no escalo la cantidad");
    // 3. El inspector no ve el golpe: el valor base sigue siendo el suyo.
    if (!close(sampleProperty(bound, LayerProperty::X, 1010.0f), 100.0))
        fail("el valor base de la capa vio el golpe");
    // 4. Una fila concreta: solo sus golpes.
    m_layers.back().patternLinks[0].lane = 1;
    if (!close(evaluateLayer(bound, 1010.0f).x, 100.0) || !close(evaluateLayer(bound, 3010.0f).x, 125.0))
        fail("el vinculo por fila escucho otras filas");
    m_layers.back().patternLinks[0].lane = -1;

    // 5. Un parametro de efecto: el render lo ve, el inspector no.
    Effect effect = makeEffect(EffectType::Blur, 0.0f, 5000.0f);
    effect.id = m_nextId++;
    effect.amount = 2.0f;
    PatternLink fxLink;
    fxLink.property = static_cast<int>(EffectProperty::Amount);
    fxLink.patternId = patternId;
    fxLink.amount = 6.0f;
    fxLink.attackMs = 10.0f;
    fxLink.decayMs = 100.0f;
    effect.patternLinks.push_back(fxLink);
    m_masterEffects.push_back(effect);
    const Effect& fx = m_masterEffects.back();
    if (!close(evaluateEffectProperty(fx, EffectProperty::Amount, 1010.0f), 8.0))
        fail("el parametro del efecto no sumo el golpe");
    if (!close(evaluateEffectPropertyBase(fx, EffectProperty::Amount, 1010.0f), 2.0))
        fail("el valor base del efecto vio el golpe");
    if (!close(evaluateEffectProperty(fx, EffectProperty::Amount, 2000.0f), 2.0))
        fail("el golpe del efecto no se fue");

    // 6. Sobrevive a guardar y abrir; un vinculo roto no entra.
    const std::string doc = serializeDocumentText();
    resetProject(10000, false);
    if (!applyDocumentText(doc) || m_layers.size() != 1 || m_layers[0].patternLinks.size() != 1 ||
        m_masterEffects.size() != 1 || m_masterEffects[0].patternLinks.size() != 1 ||
        !close(m_layers[0].patternLinks[0].amount, 50.0))
        fail("los vinculos no sobrevivieron al guardado");
    else if (!close(evaluateLayer(m_layers[0], 1010.0f).x, 150.0))
        fail("tras abrir, el vinculo dejo de sonar");
    {
        auto broken = nlohmann::json::parse(doc);
        broken["layers"][0]["patternLinks"][0]["property"] = 999;
        if (!applyDocumentText(broken.dump()) || !m_layers[0].patternLinks.empty())
            fail("un vinculo con propiedad fuera de rango entro");
    }
    // 7. Un pattern que ya no existe no suena, y no revienta.
    if (applyDocumentText(doc)) {
        m_patterns.patterns.clear();
        if (!close(evaluateLayer(m_layers[0], 1010.0f).x, 100.0)) fail("un pattern ausente siguio sumando");
    }

    resetProject(10000, false);
    if (report) {
        char head[128];
        std::snprintf(head, sizeof head, "links: %s  (7 reglas)\n",
                      failures == 0 ? "OK" : "FALLOS");
        *report = std::string(head) + log;
    }
    return failures;
}

std::string VisualizerEditor::looseSheetId(const std::string& path) {
    return "sheet:" + looseSheetKey(std::filesystem::u8path(path));
}

// Las hojas que el documento nombra y la biblioteca no tiene se montan
// aqui, cada cuadro: al abrir el documento, al reconectar el mod -que
// vuelve a traer la biblioteca del indice- o al anadir una. Una que falle
// se anota para no insistir, y el estado lo dice una vez.
void VisualizerEditor::syncLooseSheets(VisualizerHost& host) {
    if (!host.mountSheet || m_looseSheets.empty()) return;
    for (const std::string& path : m_looseSheets) {
        if (std::find(m_looseSheetsFailed.begin(), m_looseSheetsFailed.end(), path) != m_looseSheetsFailed.end()) continue;
        VisualizerAsset asset;
        std::string error;
        bool present = false;
        const std::string wantedId = looseSheetId(path);
        for (const VisualizerAsset& known : m_modAssets)
            if (known.id == wantedId) { present = true; break; }
        if (present) continue;
        if (!host.mountSheet(path, asset, error)) {
            m_looseSheetsFailed.push_back(path);
            m_status = std::string(uiText("Could not mount the sprite sheet")) + " " +
                       std::filesystem::u8path(path).filename().u8string() +
                       (error.empty() ? std::string() : std::string(": ") + uiText(error));
            continue;
        }
        // El id lo decide quien describe la hoja; el documento guarda la ruta
        // que eligio el usuario y el id se recalcula de ella.
        if (asset.id != wantedId) asset.id = wantedId;
        m_modAssets.push_back(std::move(asset));
    }
}

void VisualizerEditor::addLooseSheets(const std::vector<std::string>& paths) {
    int added = 0;
    for (const std::string& path : paths) {
        if (path.empty()) continue;
        if (std::find(m_looseSheets.begin(), m_looseSheets.end(), path) != m_looseSheets.end()) continue;
        if (m_looseSheets.size() >= 256) break;
        m_looseSheets.push_back(path);
        m_looseSheetsFailed.erase(std::remove(m_looseSheetsFailed.begin(), m_looseSheetsFailed.end(), path),
                                  m_looseSheetsFailed.end());
        ++added;
    }
    if (added) {
        markDirty();
        m_pendingLabel = uiText("Add sprite sheets");
        m_status = std::to_string(added) + " " + uiText("sprite sheets added to the library. Place them from Library > Characters.");
    }
}

void VisualizerEditor::removeLooseSheet(const std::string& path) {
    const std::string id = looseSheetId(path);
    m_looseSheets.erase(std::remove(m_looseSheets.begin(), m_looseSheets.end(), path), m_looseSheets.end());
    m_looseSheetsFailed.erase(std::remove(m_looseSheetsFailed.begin(), m_looseSheetsFailed.end(), path),
                              m_looseSheetsFailed.end());
    m_modAssets.erase(std::remove_if(m_modAssets.begin(), m_modAssets.end(),
        [&](const VisualizerAsset& asset) { return asset.id == id; }), m_modAssets.end());
    if (m_libraryAsset >= static_cast<int>(m_modAssets.size())) m_libraryAsset = -1;
    markDirty();
    m_pendingLabel = uiText("Remove sprite sheet");
}

// Las reglas de las hojas sueltas: se describen del disco, entran como
// personaje con sus animaciones, sobreviven al guardado y se quitan.
int VisualizerEditor::camera3dSelfCheck(std::string* report) {
    int failures = 0;
    std::string log;
    const auto fail = [&](const std::string& what) {
        log += "  FALLO: " + what + "\n";
        ++failures;
    };
    const auto close = [](float a, float b, float tolerance = 0.01f) { return std::abs(a - b) <= tolerance; };
    // 1. Sin nada -ni camara ni tarjeta- la proyeccion es la identidad EXACTA:
    //    el atajo devuelve centro + local, bit a bit, como el dibujo de antes.
    {
        const auto flat = viz::Projection3D::make({}, {}, 640.0f, 360.0f, 0.73f, 720.0f);
        const auto at = flat.map(123.456f, 78.9f, 33.3f, -17.7f);
        if (!flat.flat || at[0] != 123.456f + 33.3f || at[1] != 78.9f + -17.7f)
            fail("sin 3D la proyeccion no es la identidad exacta");
        if (flat.projective()) fail("una capa plana pide subdividir la textura");
    }
    // 2. La profundidad encoge hacia el centro del lienzo: a una distancia
    //    igual a la de la camara, la mitad.
    {
        viz::Camera3D camera; camera.distance = 1000.0f;
        viz::Card3D card; card.depth = 1000.0f;
        const auto deep = viz::Projection3D::make(camera, card, 640.0f, 360.0f, 1.0f, 720.0f);
        const auto centre = deep.map(840.0f, 360.0f, 0.0f, 0.0f);
        const auto edge = deep.map(840.0f, 360.0f, 100.0f, 0.0f);
        if (!close(centre[0], 740.0f) || !close(centre[1], 360.0f)) fail("la profundidad no acerca el centro al del lienzo a la mitad");
        if (!close(edge[0] - centre[0], 50.0f)) fail("la profundidad no encoge la tarjeta a la mitad");
        if (deep.projective()) fail("solo profundidad no deberia pedir subdividir");
        if (!close(deep.scaleAt(840.0f, 360.0f), 0.5f)) fail("scaleAt no dice la mitad");
    }
    // 3. Inclinar en X con perspectiva: el borde que se acerca se ensancha y
    //    el que se aleja se estrecha; en Y, simetrico. Sin inclinar, iguales.
    {
        viz::Camera3D camera; camera.distance = 1000.0f;
        viz::Card3D card; card.tiltXDeg = 40.0f;
        const auto tilted = viz::Projection3D::make(camera, card, 640.0f, 360.0f, 1.0f, 720.0f);
        const auto topLeft = tilted.map(640.0f, 360.0f, -200.0f, -150.0f);
        const auto topRight = tilted.map(640.0f, 360.0f, 200.0f, -150.0f);
        const auto bottomLeft = tilted.map(640.0f, 360.0f, -200.0f, 150.0f);
        const auto bottomRight = tilted.map(640.0f, 360.0f, 200.0f, 150.0f);
        const float top = topRight[0] - topLeft[0], bottom = bottomRight[0] - bottomLeft[0];
        if (!(top < bottom - 20.0f)) fail("inclinar en X no da un trapecio (arriba lejos, abajo cerca)");
        if (!close(topLeft[0] + topRight[0], 1280.0f, 0.5f)) fail("la inclinacion en X no es simetrica alrededor del centro");
        if (!tilted.projective()) fail("una tarjeta inclinada no pide subdividir la textura");
        viz::Card3D turned; turned.tiltYDeg = 40.0f;
        const auto card2 = viz::Projection3D::make(camera, turned, 640.0f, 360.0f, 1.0f, 720.0f);
        const auto left = card2.map(640.0f, 360.0f, -200.0f, 0.0f), right = card2.map(640.0f, 360.0f, 200.0f, 0.0f);
        if (close(left[0] - 640.0f, -(right[0] - 640.0f), 0.5f)) fail("inclinar en Y dejo los dos lados a la misma distancia: no hay perspectiva");
    }
    // 4. PARALAJE: con la camara paneando, una capa lejana se mueve menos
    //    que una cercana; la del plano del lienzo, exactamente lo que la
    //    camara.
    {
        viz::Camera3D camera; camera.distance = 1000.0f; camera.panX = 100.0f;
        const auto nearCard = viz::Projection3D::make(camera, viz::Card3D{0, 0, 0}, 640.0f, 360.0f, 1.0f, 720.0f);
        const auto farCard = viz::Projection3D::make(camera, viz::Card3D{0, 0, 1000.0f}, 640.0f, 360.0f, 1.0f, 720.0f);
        const auto nearAt = nearCard.map(640.0f, 360.0f, 0.0f, 0.0f), farAt = farCard.map(640.0f, 360.0f, 0.0f, 0.0f);
        if (!close(nearAt[0], 540.0f)) fail("una capa en el plano no sigue el paneo de la camara uno a uno");
        if (!close(farAt[0], 590.0f)) fail("una capa lejana no se mueve a la mitad con el paneo: sin paralaje");
        viz::Camera3D orbit; orbit.distance = 1000.0f; orbit.yawDeg = 30.0f;
        const auto a = viz::Projection3D::make(orbit, viz::Card3D{0, 0, 0}, 640.0f, 360.0f, 1.0f, 720.0f).map(840.0f, 360.0f, 0.0f, 0.0f);
        const auto b = viz::Projection3D::make(orbit, viz::Card3D{0, 0, 600.0f}, 640.0f, 360.0f, 1.0f, 720.0f).map(840.0f, 360.0f, 0.0f, 0.0f);
        if (close(a[0], b[0], 1.0f)) fail("la orbita no separa capas a distinta profundidad");
        if (!viz::Projection3D::make(orbit, {}, 640.0f, 360.0f, 1.0f, 720.0f).projective()) fail("la orbita no pide subdividir");
    }
    // 5. Lo que se acerca demasiado a la camara se sujeta, no explota.
    {
        viz::Camera3D camera; camera.distance = 1000.0f;
        const auto through = viz::Projection3D::make(camera, viz::Card3D{0, 0, -2000.0f}, 640.0f, 360.0f, 1.0f, 720.0f).map(700.0f, 360.0f, 50.0f, 0.0f);
        if (!std::isfinite(through[0]) || std::abs(through[0]) > 100000.0f) fail("una capa detras de la camara produjo un numero absurdo");
        viz::Card3D nan; nan.depth = std::numeric_limits<float>::quiet_NaN();
        const auto safe = viz::Projection3D::make(camera, nan, 640.0f, 360.0f, 1.0f, 720.0f).map(700.0f, 360.0f, 50.0f, 0.0f);
        if (!std::isfinite(safe[0])) fail("un NaN en la profundidad salio a la pantalla");
    }
    // 5b. El balanceo gira el montaje entero en el plano de la pantalla: a
    //     90 grados lo que estaba a la derecha del centro queda debajo, sin
    //     cambiar de tamano y sin pedir subdividir (no hay perspectiva nueva).
    {
        viz::Camera3D rolled; rolled.distance = 1000.0f; rolled.rollDeg = 90.0f;
        const auto proj = viz::Projection3D::make(rolled, {}, 640.0f, 360.0f, 1.0f, 720.0f);
        const auto at = proj.map(740.0f, 360.0f, 0.0f, 0.0f);
        if (!close(at[0], 640.0f, 0.05f) || !close(at[1], 460.0f, 0.05f)) fail("un roll de 90 grados no lleva la derecha abajo");
        if (proj.projective()) fail("el roll pide subdividir la textura sin necesidad");
        if (proj.flat) fail("un roll cuenta como identidad");
        if (!close(proj.scaleAt(740.0f, 360.0f), 1.0f, 0.001f)) fail("el roll cambia el tamano");
    }
    // 6. En el documento: tilt, profundidad y distancia de camara sobreviven
    //    a guardar y abrir; la camara de MASTER suma sus efectos por su
    //    intensidad; una capa de antes carga plana.
    {
        resetProject(10000, false);
        addText();
        Layer& layer = m_layers.back();
        layer.tiltX = 25.0f; layer.tiltY = -10.0f; layer.depth = 300.0f;
        m_cameraDistance = 1500.0f;
        m_masterEffects = {makeEffect(EffectType::Camera3D, 0.0f, 10000.0f)};
        m_masterEffects[0].params[0] = 12.0f; m_masterEffects[0].params[3] = 50.0f; m_masterEffects[0].params[5] = 20.0f;
        m_masterEffects[0].amount = 0.5f;
        VisualizerHost host;
        const auto camera = camera3D(host, 1000.0f);
        if (!close(camera.yawDeg, 6.0f) || !close(camera.panX, 25.0f) || !close(camera.distance, 1500.0f) || !close(camera.rollDeg, 10.0f))
            fail("la camara de MASTER no suma sus efectos por su intensidad");
        m_masterEffects[0].enabled = false;
        if (camera3D(host, 1000.0f).yawDeg != 0.0f) fail("una camara apagada sigue moviendo");
        m_masterEffects[0].enabled = true;
        const std::string text = serializeDocumentText();
        resetProject(10000, false);
        if (!applyDocumentText(text)) fail("el documento con 3D no se abrio");
        else if (m_layers.empty() || !close(m_layers.back().tiltX, 25.0f) || !close(m_layers.back().tiltY, -10.0f) ||
                 !close(m_layers.back().depth, 300.0f) || !close(m_cameraDistance, 1500.0f) ||
                 m_masterEffects.empty() || m_masterEffects[0].type != EffectType::Camera3D)
            fail("tilt, profundidad, distancia o camara no sobrevivieron al guardado");
        const Keyframe state = evaluateLayer(m_layers.back(), 500.0f);
        if (!close(state.tiltX, 25.0f) || !close(state.depth, 300.0f)) fail("evaluateLayer no lee la tarjeta");
        if (fxOf(EffectType::Camera3D).type != EffectType::Camera3D || !fxOf(EffectType::Camera3D).masterOnly)
            fail("la camara 3D no esta en el catalogo como efecto de MASTER");
        // Una capa antigua -sin los campos- carga plana.
        std::string legacy = text;
        for (const char* field : {"\"tiltX\"", "\"tiltY\"", "\"depth\""}) {
            const auto at = legacy.find(field);
            if (at == std::string::npos) continue;
            const auto end = legacy.find(',', at);
            legacy.erase(at, end - at + 1);
        }
        resetProject(10000, false);
        if (!applyDocumentText(legacy) || m_layers.empty() || m_layers.back().tiltX != 0.0f || m_layers.back().depth != 0.0f)
            fail("una capa sin campos 3D no carga plana");
        resetProject(10000, false);
    }
    if (report) {
        *report += failures == 0 ? "camera3d: OK  (7 reglas)\n" : "camera3d: FALLOS\n";
        *report += log;
    }
    return failures;
}

int VisualizerEditor::sheetSelfCheck(std::string* report) {
    int failures = 0;
    std::string log;
    const auto fail = [&](const std::string& what) {
        log += "  FALLO: " + what + "\n";
        ++failures;
    };
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path folder = fs::temp_directory_path(ec) / "fml-sheet-check";
    fs::create_directories(folder, ec);
    // Un PNG minimo -solo firma e IHDR- y un Sparrow con dos animaciones.
    {
        const unsigned char png[] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A,
                                     0, 0, 0, 13, 'I', 'H', 'D', 'R',
                                     0, 0, 0, 200, 0, 0, 0, 100, 8, 6, 0, 0, 0};
        std::ofstream image(folder / "hero.png", std::ios::binary);
        image.write(reinterpret_cast<const char*>(png), sizeof png);
        std::ofstream xml(folder / "hero.xml", std::ios::binary);
        xml << "<TextureAtlas imagePath=\"hero.png\">\n"
               "<SubTexture name=\"idle0000\" x=\"0\" y=\"0\" width=\"100\" height=\"100\"/>\n"
               "<SubTexture name=\"idle0001\" x=\"100\" y=\"0\" width=\"100\" height=\"100\"/>\n"
               "<SubTexture name=\"blink0000\" x=\"0\" y=\"0\" width=\"100\" height=\"100\"/>\n"
               "</TextureAtlas>\n";
    }
    AtlasStore atlases;
    atlases.readText = [](const std::string& p) {
        std::ifstream input(fs::u8path(p), std::ios::binary);
        return input ? std::string((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>())
                     : std::string();
    };
    // 1. La hoja se describe del disco: dos animaciones, sus cuadros, y el
    //    tamano del PNG sin descodificarlo. Da igual entrar por el PNG o por
    //    el XML.
    LooseSheetInfo info;
    std::string error;
    const std::string chosen = (folder / "hero.png").u8string();
    if (!describeLooseSheet(atlases, chosen, info, error)) fail("la hoja no se describio: " + error);
    else {
        if (info.anims.size() != 2 || info.anims[0].name != "idle" || info.anims[1].name != "blink")
            fail("los prefijos del Sparrow no salieron como animaciones");
        if (info.frameCounts.size() != 2 || info.frameCounts[0] != 2 || info.frameCounts[1] != 1)
            fail("los cuadros por animacion no cuadran");
        if (info.width != 200 || info.height != 100) fail("el tamano del PNG no se leyo de la cabecera");
        if (info.animate) fail("un Sparrow se tomo por Animate");
        LooseSheetInfo viaXml;
        if (!describeLooseSheet(atlases, (folder / "hero.xml").u8string(), viaXml, error) || viaXml.id != info.id)
            fail("entrar por el XML no da la misma hoja");
    }
    LooseSheetInfo missing;
    if (describeLooseSheet(atlases, (folder / "nothing.png").u8string(), missing, error))
        fail("un archivo que no existe se describio");

    // 2. En el documento: la ruta se guarda, la hoja se monta al cuadro
    //    siguiente como personaje con sus animaciones, y sobrevive a guardar
    //    y abrir.
    resetProject(10000, false);
    m_modAssets.clear();
    VisualizerHost host;
    int mounts = 0;
    host.mountSheet = [&](const std::string& path, VisualizerAsset& asset, std::string& why) {
        LooseSheetInfo described;
        if (!describeLooseSheet(atlases, path, described, why)) return false;
        ++mounts;
        asset.kind = VisualizerAssetKind::Character;
        asset.id = described.id;
        asset.label = described.label;
        for (std::size_t i = 0; i < described.anims.size(); ++i) {
            VisualizerAnimation animation;
            animation.name = described.anims[i].name;
            animation.frameCount = described.frameCounts[i];
            asset.animations.push_back(animation);
        }
        return true;
    };
    addLooseSheets({chosen});
    syncLooseSheets(host);
    if (mounts != 1 || m_modAssets.size() != 1 || m_modAssets[0].animations.size() != 2 ||
        m_modAssets[0].id != looseSheetId(chosen))
        fail("la hoja no entro en la biblioteca como personaje");
    syncLooseSheets(host);
    if (mounts != 1) fail("una hoja ya montada se volvio a montar");
    Layer layer;
    layer.id = m_nextId++;
    layer.type = LayerType::Character;
    layer.modAssetId = looseSheetId(chosen);
    layer.animation = "idle";
    m_layers.push_back(layer);
    if (!resourceProblem(m_layers[0], host).empty()) fail("una capa sobre la hoja montada dice tener un problema");
    const std::string doc = serializeDocumentText();
    resetProject(10000, false);
    m_modAssets.clear();
    if (!applyDocumentText(doc) || m_looseSheets.size() != 1 || m_looseSheets[0] != chosen)
        fail("la hoja no sobrevivio al guardado");
    syncLooseSheets(host);
    if (m_modAssets.size() != 1) fail("tras abrir, la hoja no se volvio a montar");
    // 3. Quitarla la saca de la biblioteca; la capa queda con su problema
    //    dicho, no borrada.
    removeLooseSheet(chosen);
    if (!m_modAssets.empty() || !m_looseSheets.empty()) fail("quitar la hoja no la saco");
    if (m_layers.size() != 1) fail("quitar la hoja borro la capa");
    if (resourceProblem(m_layers[0], host).empty()) fail("la capa sin hoja no avisa");
    // 4. Una hoja que no existe no revienta y no insiste.
    addLooseSheets({(folder / "gone.xml").u8string()});
    syncLooseSheets(host);
    syncLooseSheets(host);
    if (m_looseSheetsFailed.size() != 1) fail("una hoja ausente no se anoto como fallida una vez");

    resetProject(10000, false);
    m_modAssets.clear();
    fs::remove_all(folder, ec);
    if (report) {
        char head[128];
        std::snprintf(head, sizeof head, "sheets: %s  (4 reglas)\n",
                      failures == 0 ? "OK" : "FALLOS");
        *report = std::string(head) + log;
    }
    return failures;
}

// Las reglas del tempo a mano.
int VisualizerEditor::tempoSelfCheck(std::string* report) {
    int failures = 0;
    std::string log;
    const auto fail = [&](const std::string& what) {
        log += "  FALLO: " + what + "\n";
        ++failures;
    };
    const auto close = [](double a, double b) { return std::abs(a - b) < 0.01; };
    resetProject(10000, false);
    m_tempo.clear();

    // 1. Sin cancion y sin tempo a mano, lo de siempre: 100 BPM.
    if (!close(sourceBeatLengthMs(0.0), 600.0) || !close(sourceBeatAtMs(1200.0), 2.0))
        fail("sin nada, el compas dejo de ser el de siempre (100 BPM)");

    // 2. A mano manda, incluso con cancion fuente.
    m_tempo = {{0.0, 100.0f}};
    m_tempoManual = true;
    m_tempoManualBpm = 120.0f;
    m_tempoManualOffsetMs = 0.0f;
    if (!close(sourceBeatLengthMs(0.0), 500.0) || !close(sourceBeatAtMs(1000.0), 2.0) ||
        !close(tempoBpmAt(5000.0), 120.0))
        fail("el tempo a mano no manda sobre el de la cancion");

    // 3. El desfase mueve la rejilla entera, y antes del primer tiempo el
    //    compas es negativo, no cero.
    m_tempoManualOffsetMs = 250.0f;
    m_timelineGrid = TimelineGrid::Beat;
    if (!close(timelineGridTime(760.0), 750.0) || !close(timelineGridTime(240.0), 250.0))
        fail("la rejilla musical no sale del desfase");
    if (!close(sourceBeatAtMs(750.0), 1.0) || sourceBeatAtMs(0.0) >= 0.0)
        fail("el compas no se cuenta desde el desfase");
    m_sourceStepsPerBeat = 4;
    if (!close(snapToSourceGrid(380.0), 375.0)) fail("el iman de pasos no sale del desfase");

    // 4. Sobrevive a guardar y abrir; y un documento sin tempo a mano no lo
    //    escribe, para que una version anterior lo abra igual.
    const std::string doc = serializeDocumentText();
    resetProject(10000, false);
    if (m_tempoManual) fail("un documento nuevo hereda el tempo a mano");
    if (!applyDocumentText(doc) || !m_tempoManual || !close(m_tempoManualBpm, 120.0) ||
        !close(m_tempoManualOffsetMs, 250.0))
        fail("el tempo a mano no sobrevivio al guardado");
    m_tempoManual = false;
    if (serializeDocumentText().find("\"tempo\"") != std::string::npos)
        fail("un documento sin tempo a mano escribe la clave igual");

    resetProject(10000, false);
    if (report) {
        char head[128];
        std::snprintf(head, sizeof head, "tempo: %s  (4 reglas)\n",
                      failures == 0 ? "OK" : "FALLOS");
        *report = std::string(head) + log;
    }
    return failures;
}

void VisualizerEditor::reportImportRejected(const std::string& names) {
    m_status = std::string(uiText("Not imported, unsupported kind")) + ": " + names;
}

std::string VisualizerEditor::fxReferenceDigest(VisualizerHost& host) {
    // Instantes repartidos a proposito: el arranque, dentro del primer
    // impulso, y cuatro puntos alejados donde las ondas libres ya se han
    // separado unas de otras.
    static const float kSamples[] = {0.0f, 60.0f, 250.0f, 1000.0f,
                                     2500.0f, 6000.0f, 9500.0f};
    char number[64];
    auto fixed = [&number](float value) {
        std::snprintf(number, sizeof number, "%.6f", value);
        return std::string(number);
    };
    nlohmann::json digest;
    digest["document"] = m_documentName;
    digest["effects"] = static_cast<int>(m_masterEffects.size());
    digest["samples"] = nlohmann::json::array();
    for (const float atMs : kSamples) {
        const MasterTransform transform = masterTransform(host, atMs);
        const PostProcessState post = masterPostProcess(host, atMs);
        digest["samples"].push_back({
            {"atMs", fixed(atMs)},
            {"transform", {
                {"scale", fixed(transform.scale)},
                {"x", fixed(transform.x)},
                {"y", fixed(transform.y)},
                {"rotation", fixed(transform.rotation)},
                {"opacity", fixed(transform.opacity)},
                {"glow", fixed(transform.glow)}}},
            {"post", {
                {"active", post.active},
                {"blurPx", fixed(post.blurPx)},
                {"grain", fixed(post.grain)},
                {"grainSizePx", fixed(post.grainSizePx)},
                {"timeSeconds", fixed(post.timeSeconds)},
                {"brightness", fixed(post.brightness)},
                {"contrast", fixed(post.contrast)},
                {"saturation", fixed(post.saturation)},
                {"tintR", fixed(post.tint[0])},
                {"tintG", fixed(post.tint[1])},
                {"tintB", fixed(post.tint[2])},
                {"tintMix", fixed(post.tintMix)},
                {"vignette", fixed(post.vignette)},
                {"vignetteSoftness", fixed(post.vignetteSoftness)},
                {"chromaticPx", fixed(post.chromaticPx)},
                {"scanlines", fixed(post.scanlines)},
                {"scanlineSizePx", fixed(post.scanlineSizePx)},
                {"glitch", fixed(post.glitch)},
                {"glitchBands", fixed(post.glitchBands)},
                {"glitchTime", fixed(post.glitchTime)},
                {"pixelSize", fixed(post.pixelSize)},
                {"mirrorAmount", fixed(post.mirrorAmount)},
                {"mirrorAxis", fixed(post.mirrorAxis)},
                {"mirrorCenter", fixed(post.mirrorCenter)},
                {"feedbackAmount", fixed(post.feedbackAmount)},
                {"feedbackZoom", fixed(post.feedbackZoom)},
                {"feedbackRotate", fixed(post.feedbackRotate)},
                {"blurX", fixed(post.blurX)}, {"blurY", fixed(post.blurY)},
                {"chromaticX", fixed(post.chromaticX)}, {"chromaticY", fixed(post.chromaticY)},
                {"glitchX", fixed(post.glitchX)}, {"glitchY", fixed(post.glitchY)},
                {"pixelX", fixed(post.pixelX)}, {"pixelY", fixed(post.pixelY)},
                {"vignetteX", fixed(post.vignetteX)}, {"vignetteY", fixed(post.vignetteY)},
                {"scanlineH", fixed(post.scanlineH)}, {"scanlineV", fixed(post.scanlineV)},
                {"feedbackX", fixed(post.feedbackX)}, {"feedbackY", fixed(post.feedbackY)},
                {"pixelOffsetX", fixed(post.pixelOffsetX)}, {"pixelOffsetY", fixed(post.pixelOffsetY)},
                {"scanlineOffsetX", fixed(post.scanlineOffsetX)}, {"scanlineOffsetY", fixed(post.scanlineOffsetY)},
                {"vignetteCenterX", fixed(post.vignetteCenterX)}, {"vignetteCenterY", fixed(post.vignetteCenterY)}}}});
    }
    return digest.dump(2) + "\n";
}

float VisualizerEditor::minTimelineZoom() const {
    return .001f; // Fit is an action, not a zoom-out limit.
}

viz::Camera3D VisualizerEditor::camera3D(VisualizerHost& host, float atMs) {
    viz::Camera3D camera;
    camera.distance = m_cameraDistance;
    for (const Effect& effect : m_masterEffects) {
        if (effect.type != EffectType::Camera3D || !effect.enabled ||
            atMs < effect.startMs || atMs >= effect.endMs) continue;
        // La intensidad es un multiplicador de 0 a 1 -con compas, audio y
        // patterns-, asi que un golpe puede mover la camara entera.
        const float strength = std::clamp(drivenEffectAmount(host, effect, atMs), 0.0f, 4.0f);
        if (strength <= 0.0f) continue;
        camera.yawDeg   += evaluateEffectProperty(effect, paramProperty(0), atMs) * strength;
        camera.pitchDeg += evaluateEffectProperty(effect, paramProperty(1), atMs) * strength;
        camera.dolly    += evaluateEffectProperty(effect, paramProperty(2), atMs) * strength;
        camera.panX     += evaluateEffectProperty(effect, paramProperty(3), atMs) * strength;
        camera.panY     += evaluateEffectProperty(effect, paramProperty(4), atMs) * strength;
        camera.rollDeg  += evaluateEffectProperty(effect, paramProperty(5), atMs) * strength;
    }
    camera.yawDeg = std::clamp(camera.yawDeg, -89.0f, 89.0f);
    camera.pitchDeg = std::clamp(camera.pitchDeg, -89.0f, 89.0f);
    return camera;
}

VisualizerEditor::MasterTransform VisualizerEditor::masterTransform(
        VisualizerHost& host, float atMs) {
    // La transformacion de grupo se resuelve alrededor del centro del lienzo:
    // un pulse del Master acerca o separa todo el montaje, no escala cada
    // objeto en su sitio como si fueran efectos de clip repetidos.
    MasterTransform out;
    for (const Effect& effect : m_masterEffects) {
        if (!previewAllowsEffect(effect) || !effect.enabled || atMs < effect.startMs || atMs >= effect.endMs) continue;
        const float amount = drivenEffectAmount(host, effect, atMs);
        const float speed = evaluateEffectProperty(
            effect, EffectProperty::Speed, atMs);
        const float phase = effect.beatSync
            ? static_cast<float>((sourceBeatAtMs(atMs) + effect.phaseBeats) /
                std::max(0.0625f, effect.beatsPerCycle) * 6.2831853)
            : effectPhaseTime(effect,atMs) * 0.001f * speed * 6.2831853f +
                static_cast<float>(effectContentSeed(effect)) * 0.37f;
        const float unit = effect.type == EffectType::Pulse || effect.type == EffectType::CameraZoom ? drivenEffectUnit(host, effect, atMs) : 0.0f;
        if(effect.refined && (effect.type==EffectType::Shake || effect.type==EffectType::Pulse || effect.type==EffectType::CameraZoom || effect.type==EffectType::Spin || effect.type==EffectType::Flicker)) {
            float x=0,y=0,scale=1,rotation=0,opacity=1;refinedMotion(effect,atMs,phase,amount,unit,x,y,scale,rotation,opacity);
            out.x=out.x*scale+x;out.y=out.y*scale+y;out.scale*=scale;out.rotation+=rotation;out.opacity*=opacity;
            continue;
        }
        switch (effect.type) {
            case EffectType::Shake: {
                const float shakeX = std::max(0.0f,
                    evaluateEffectProperty(effect, EffectProperty::ParameterA, atMs));
                const float shakeY = std::max(0.0f,
                    evaluateEffectProperty(effect, EffectProperty::ParameterB, atMs));
                out.x += std::sin(phase * 1.17f) * amount * shakeX * out.scale;
                out.y += std::cos(phase * 0.83f) * amount * shakeY * out.scale;
                break;
            }
            case EffectType::CameraZoom:
            case EffectType::Pulse: {
                // `amount` ya viene con la envolvente aplicada. Antes, sin
                // `beatSync`, se le pasaba ademas un seno por encima y el
                // golpe se convertia en un balanceo.
                //
                // Zoom y pulso son la misma operacion -escalar el montaje
                // alrededor del centro-, asi que comparten caso: tenerlos
                // separados era lo que permitia que uno tuviera eje y el otro
                // no sin que nada lo delatara.
                const float factor = std::max(0.05f, 1.0f + amount);
                out.scale *= factor;
                out.x *= factor;
                out.y *= factor;
                // EL PUNTO. Escalar alrededor de P es escalar alrededor del
                // centro y desplazar (P - C) * (1 - s): con P en el centro no
                // hay desplazamiento y sale exactamente lo de siempre.
                const float centerX = evaluateEffectProperty(effect, EffectProperty::ParameterA, atMs);
                const float centerY = evaluateEffectProperty(effect, EffectProperty::ParameterB, atMs);
                out.x += centerX * (1.0f - factor);
                out.y += centerY * (1.0f - factor);
                // Y la rotacion que lo acompana, con el mismo impulso.
                out.rotation += motionRotationDeg(effect, atMs) * unit;
                break;
            }
            case EffectType::Blur:
                // El blur Master se aplica despues sobre el fotograma entero.
                break;
            case EffectType::Spin:
                out.rotation += std::sin(phase) * amount;
                break;
            case EffectType::Flicker:
                out.opacity *= 1.0f - clamp01(effect.beatSync
                    ? amount : amount * (0.5f + 0.5f * std::sin(phase)));
                break;
            case EffectType::Glow:
                if(evaluateEffectProperty(effect,paramProperty(5),atMs)<.5f) out.glow += amount;
                break;
            case EffectType::BeatFlash:
            case EffectType::Ripple:
            case EffectType::BeatParticles:
            case EffectType::Grain:
            case EffectType::ColorFilter:
            case EffectType::Vignette:
            case EffectType::ChromaticAberration:
            case EffectType::CrtScanlines:
                break;
        }
    }
    return out;
}

void VisualizerEditor::effectPair(const Effect& effect, EffectProperty first,
                                  EffectProperty second, float atMs,
                                  float& x, float& y) const {
    x = std::clamp(evaluateEffectProperty(effect, first, atMs), 0.0f, 2.0f);
    y = std::clamp(evaluateEffectProperty(effect, second, atMs), 0.0f, 2.0f);
}

// LA MIGRACION. Entre el 10 y el 11 de septiembre los efectos guardaron UN
// eje 0/1/2; ahora guardan un par X/Y. Un documento de antes del eje trae
// ceros, y con el par un cero seria «nada en ese eje»: hay que convertir. Se
// convierte al dibujo EXACTO que tenia: el eje 0 al par de siempre, el 1 y el
// 2 a su eje solo. Los rombos del eje viejo, si los habia, se descartan: eran
// saltos entre tres valores y no tienen equivalente continuo.
void VisualizerEditor::migrateAxisToPair(Effect& effect) const {
    auto pair = [&](int slotAxis, int slotX, int slotY, float bothX, float bothY,
                    float onlyX_x, float onlyX_y, float onlyY_x, float onlyY_y) {
        const int axis = static_cast<int>(std::round(std::clamp(
            effect.params[static_cast<std::size_t>(slotAxis)], 0.0f, 2.0f)));
        float x = bothX, y = bothY;
        if (axis == 1) { x = onlyX_x; y = onlyX_y; }
        if (axis == 2) { x = onlyY_x; y = onlyY_y; }
        effect.params[static_cast<std::size_t>(slotX)] = x;
        effect.params[static_cast<std::size_t>(slotY)] = y;
        for (const int slot : {slotAxis, slotX, slotY})
            effect.keys.erase(std::remove_if(effect.keys.begin(), effect.keys.end(),
                [&](const EffectKeyframe& key) {
                    return key.property == paramProperty(slot);
                }), effect.keys.end());
    };
    switch (effect.type) {
        case EffectType::Shake:
        case EffectType::Blur:
        case EffectType::Pixelate:
            pair(0, 0, 1, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f);
            break;
        case EffectType::CameraZoom:
        case EffectType::Pulse:
            // El eje se va y entra el punto: en el centro, que es lo de siempre.
            effect.params[0] = 0.0f;
            effect.params[1] = 0.0f;
            break;
        case EffectType::Vignette:
            pair(1, 1, 2, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f);
            break;
        case EffectType::ChromaticAberration:
            pair(0, 0, 1, 1.0f, 0.0f, 0.0f, 1.0f, 0.7071f, 0.7071f);
            break;
        case EffectType::Glitch:
        case EffectType::CrtScanlines:
            pair(1, 1, 2, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f);
            break;
        case EffectType::Feedback:
            pair(2, 2, 3, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f);
            break;
        case EffectType::Ripple:
            pair(1, 1, 2, 1.0f, 1.0f, 1.0f, 0.5f, 0.5f, 1.0f);
            break;
        default:
            break;
    }
}

void VisualizerEditor::composeLayers(VisualizerHost& host, ImDrawList* draw,
                                     const ImVec2& origin, float fit, float atMs,
                                     std::vector<CanvasHit>* hits,
                                     CanvasSelection* selection, int outputWidth, int outputHeight) {
    // Previsualizacion y exportacion comparten la misma mezcla. Esto se hace
    // aqui —no solo en drawCanvas— para que un frame exportado en un hueco de
    // Inst/Voices tambien analice silencio en esa pista.
    if(!m_phasePreviewRendering)applyAudioMix(host, atMs);
    // El cabezal puede permanecer inmovil mientras el usuario corta, silencia o
    // cambia la ganancia. Invalidar aqui evita reutilizar el espectro anterior
    // para los efectos reactivos tras una edicion de la mezcla.
    m_effectAnalysisAtMs = -1.0;
    // El Master se evalua una vez y se aplica a cada capa como un solo bus.
    // La transformacion de grupo se resuelve alrededor del centro del lienzo:
    // un pulse del Master acerca/separa todo el montaje, no escala cada objeto
    // en su propio sitio como si fueran efectos de clip repetidos.
    const MasterTransform master = m_orderedEffects ? MasterTransform{} : masterTransform(host, atMs);
    const float masterScale = master.scale;
    const float masterX = master.x, masterY = master.y;
    const float masterRotation = master.rotation;
    const float masterOpacityFx = master.opacity;
    const float masterGlow = master.glow;
    // LA CAMARA 3D, una vez por fotograma; la proyeccion, una por capa. Sin
    // camara y con la capa plana es la identidad exacta.
    const viz::Camera3D camera = camera3D(host, atMs);
    const float canvasCentreX = origin.x + static_cast<float>(m_canvasWidth) * fit * 0.5f;
    const float canvasCentreY = origin.y + static_cast<float>(m_canvasHeight) * fit * 0.5f;
    const int renderOnly=m_renderOnlyLayer;m_renderOnlyLayer=-1;
    for (int index = 0; index < static_cast<int>(m_layers.size()); ++index) {
        Layer& layer = m_layers[static_cast<std::size_t>(index)];
        if(layer.parentGroupId!=m_renderParent) continue;
        if(renderOnly>=0 && layer.id!=renderOnly)continue;
        if(layer.maskOnly && layer.id!=m_maskSourceId)continue;
        // Una pista de audio no tiene imagen. Sin esto caeria en el camino
        // generico y se dibujaria como un rectangulo de relleno en mitad del
        // encuadre, que es justo el tipo de detalle que delata un editor a
        // medias.
        if (layer.type == LayerType::Audio || layer.audioGroup) continue;
        if (!layer.visible || atMs < layer.startMs || atMs >= layer.endMs || (layer.compound && atMs>=layer.endMs) ||
            layer.channel < 0 || layer.channel >= static_cast<int>(m_channels.size())) continue;
        // Pasado el final del MEDIO no hay cuadro que ensenar. La textura
        // conserva el ultimo que hubo, y dibujarlo seria inventarse un
        // fotograma congelado que el video no tiene.
        if(layer.type==LayerType::Video && videoSourceTime(layer,atMs)<0)continue;
        const Channel& channel = m_channels[static_cast<std::size_t>(layer.channel)];
        if (!channel.enabled) continue;
        if(layer.mask.mode && layer.id!=m_maskBypassId) {
            composeMaskedLayer(host,draw,index,origin,fit,atMs,hits,selection,outputWidth,outputHeight);continue;
        }
        PostCallbackContext* isolated=nullptr;
        if(layer.type==LayerType::Group) {composeGroup(host,draw,index,origin,fit,atMs,hits,selection,outputWidth,outputHeight);continue;}
        PostProcessState localPost;
        if(!m_orderedEffects) for (const auto& effect:layer.effects) {
            appendEffectPostPasses(host,effect,atMs,localPost.creative);
        }
        const bool orderedLocal=m_orderedEffects && std::any_of(layer.effects.begin(),layer.effects.end(),
            [&](const Effect& effect){return effect.enabled && atMs>=effect.startMs && atMs<effect.endMs;});
        if (host.renderer && (orderedLocal || layer.clipMotion.active() || layer.transition.type || (m_phasePreviewRendering && layer.id==m_phasePreviewOwner) || !localPost.creative.empty() ||
            (m_orderedEffects && layer.blend!=BlendMode::Normal))) {
            m_layerPostContexts.emplace_back();
            isolated=&m_layerPostContexts.back();
            isolated->renderer=host.renderer; isolated->state=std::move(localPost);
            isolated->failed=&m_postprocessFailed;
            isolated->state.active=!m_orderedEffects; isolated->blendMode=static_cast<int>(layer.blend);
            // Export draw lists use document pixels, UI draw lists framebuffer scale.
            const ImVec2 fb=outputWidth>0 ? ImVec2(1,1) : ImGui::GetIO().DisplayFramebufferScale;
            isolated->x=static_cast<int>(std::round(origin.x*fb.x));
            isolated->y=static_cast<int>(std::round(origin.y*fb.y));
            isolated->width=std::max(1,static_cast<int>(std::round(m_canvasWidth*fit*fb.x)));
            isolated->height=std::max(1,static_cast<int>(std::round(m_canvasHeight*fit*fb.y)));
            isolated->viewportW=outputWidth>0 ? outputWidth : static_cast<int>(ImGui::GetIO().DisplaySize.x*fb.x);
            isolated->viewportH=outputHeight>0 ? outputHeight : static_cast<int>(ImGui::GetIO().DisplaySize.y*fb.y);
            for (auto& p:isolated->state.creative) p.pixelScale=fit*(fb.x+fb.y)*.5f;
            draw->AddCallback(beginLayerPostCallback,isolated);
            draw->AddCallback(ImDrawCallback_ResetRenderState,nullptr);
        }
        // Every early continue (generators, stage paths) closes the isolated
        // target too. deque keeps callback addresses valid until ImGui renders.
        struct FinishLayer {
            ImDrawList* draw; PostCallbackContext* ctx;
            std::function<void()> finish;
            ~FinishLayer() { if (ctx) { finish(); draw->AddCallback(endLayerPostCallback,ctx); draw->AddCallback(ImDrawCallback_ResetRenderState,nullptr); } }
        } finishLayer{draw,isolated,[&] {
            if(m_orderedEffects) {
                const auto evaluated=evaluateCanvasLayer(layer,atMs);
                appendOrderedEffects(host,draw,origin,fit,atMs,layer.effects,layer.id,
                    ImVec2(evaluated.x,evaluated.y),outputWidth,outputHeight,hits,selection);
            }
            appendClipMotion(host,draw,layer,origin,fit,atMs,outputWidth,outputHeight,hits,selection);
        }};
        Keyframe state = evaluateCanvasLayer(layer, atMs);
        const viz::Projection3D proj = viz::Projection3D::make(camera,
            viz::Card3D{state.tiltX, state.tiltY, state.depth},
            canvasCentreX, canvasCentreY, fit, static_cast<float>(m_canvasHeight));
        float effectScale = 1.0f;
        float effectX = 0.0f, effectY = 0.0f;
        float effectRotation = masterRotation;
        float effectOpacity = masterOpacityFx;
        float effectGlow = masterGlow;
        // El balanceo va ANTES que los efectos, en el mismo sitio en que se
        // acumula la escala, para que un pulse encima siga operando sobre el.
        if (layer.type == LayerType::Character && layer.danceBounce > 0.0f) {
            const double beat = sourceBeatLengthMs(atMs);
            if (beat > 1.0) {
                const double phase = std::fmod(std::max(0.0f, atMs - layer.startMs),
                                               beat) / beat;
                // Golpe seco y recuperacion suave: una senoide pura sube y baja
                // igual y parece respiracion, no ritmo.
                const float impulse = static_cast<float>(
                    std::pow(1.0 - phase, 2.2));
                effectScale *= 1.0f + layer.danceBounce * impulse;
            }
        }
        // Los efectos son una PILA, no un monton: cada uno trabaja sobre lo que
        // dejo el anterior. Un pulse por debajo de un shake se lleva el temblor
        // consigo; por encima, el temblor entra ya escalado. Asi el orden de la
        // lista es prioridad de verdad y reordenar significa algo.
        float effectBlur = 0.0f;
        float effectBlurX = 1.0f, effectBlurY = 1.0f;
        if(!m_orderedEffects) for (const Effect& effect : layer.effects) {
            if (!previewAllowsEffect(effect) || !effect.enabled || atMs < effect.startMs || atMs >= effect.endMs) continue;
            const float amount = drivenEffectAmount(host, effect, atMs);
            const float speed = evaluateEffectProperty(
                effect, EffectProperty::Speed, atMs);
            const float phase = effect.beatSync
                ? static_cast<float>((sourceBeatAtMs(atMs) + effect.phaseBeats) /
                    std::max(0.0625f, effect.beatsPerCycle) * 6.2831853)
                : effectPhaseTime(effect,atMs) * 0.001f * speed * 6.2831853f +
                    static_cast<float>(effectContentSeed(effect)) * 0.37f;
            const float unit = effect.type == EffectType::Pulse || effect.type == EffectType::CameraZoom ? drivenEffectUnit(host, effect, atMs) : 0.0f;
            if(effect.refined && (effect.type==EffectType::Shake || effect.type==EffectType::Pulse || effect.type==EffectType::CameraZoom || effect.type==EffectType::Spin || effect.type==EffectType::Flicker)) {
                float x=0,y=0,scale=1,rotation=0,opacity=1;refinedMotion(effect,atMs,phase,amount,unit,x,y,scale,rotation,opacity);
                effectX=effectX*scale+x;effectY=effectY*scale+y;effectScale*=scale;effectRotation+=rotation;effectOpacity*=opacity;
                continue;
            }
            switch (effect.type) {
                case EffectType::Shake: {
                    // Cuanto de la amplitud va a cada eje. Un temblor casi solo
                    // horizontal se lee como un golpe con direccion; en los
                    // dos, como una sacudida.
                    const float shakeX = std::max(0.0f,
                        evaluateEffectProperty(effect, EffectProperty::ParameterA, atMs));
                    const float shakeY = std::max(0.0f,
                        evaluateEffectProperty(effect, EffectProperty::ParameterB, atMs));
                    effectX += std::sin(phase * 1.17f) * amount * shakeX * effectScale;
                    effectY += std::cos(phase * 0.83f) * amount * shakeY * effectScale;
                    break;
                }

                case EffectType::CameraZoom:
                case EffectType::Pulse: {
                    const float factor = std::max(0.05f, 1.0f + amount);
                    effectScale *= factor;
                    effectX *= factor;
                    effectY *= factor;
                    // El punto, en pixeles desde el centro de la capa: al
                    // escalar alrededor de el, la capa se desplaza
                    // (P - C) * (1 - s). En el centro, nada.
                    const float centerX = evaluateEffectProperty(effect, EffectProperty::ParameterA, atMs);
                    const float centerY = evaluateEffectProperty(effect, EffectProperty::ParameterB, atMs);
                    effectX += centerX * (1.0f - factor);
                    effectY += centerY * (1.0f - factor);
                    effectRotation += motionRotationDeg(effect, atMs) * unit;
                    break;
                }
                case EffectType::Blur:
                    if(evaluateEffectProperty(effect,paramProperty(5),atMs)>=.5f) break;
                    effectBlur += amount;
                    effectPair(effect, EffectProperty::ParameterA, EffectProperty::ParameterB,
                               atMs, effectBlurX, effectBlurY);
                    break;
                case EffectType::Spin:
                    effectRotation += std::sin(phase) * amount;
                    break;
                case EffectType::Flicker:
                    effectOpacity *= 1.0f - clamp01(effect.beatSync
                        ? amount : amount * (0.5f + 0.5f * std::sin(phase)));
                    break;
                case EffectType::Glow:
                    if(evaluateEffectProperty(effect,paramProperty(5),atMs)<.5f) effectGlow += amount;
                    break;
                case EffectType::BeatFlash:
                case EffectType::Ripple:
                case EffectType::BeatParticles:
                case EffectType::Grain:
                case EffectType::ColorFilter:
                case EffectType::Vignette:
                case EffectType::ChromaticAberration:
                case EffectType::CrtScanlines:
                    break;
            }
        }

        // Transformacion de grupo del Master. Los efectos propios ya movieron
        // el clip en su espacio; ahora el bus mueve ese resultado completo.
        const float canvasCenterX = static_cast<float>(m_canvasWidth) * 0.5f;
        const float canvasCenterY = static_cast<float>(m_canvasHeight) * 0.5f;
        const float groupRadians = masterRotation * 0.01745329252f;
        const float groupCosine = std::cos(groupRadians);
        const float groupSine = std::sin(groupRadians);
        const float groupX = (state.x + effectX - canvasCenterX) * masterScale;
        const float groupY = (state.y + effectY - canvasCenterY) * masterScale;
        const float transformedX = canvasCenterX + groupX * groupCosine -
                                   groupY * groupSine + masterX;
        const float transformedY = canvasCenterY + groupX * groupSine +
                                   groupY * groupCosine + masterY;
        effectX = transformedX - state.x;
        effectY = transformedY - state.y;
        effectScale *= masterScale;

        if (layer.type == LayerType::Spectrum) {
            measureSpectrum(host,layer,atMs);

            const float width = std::max(8.0f, layer.naturalWidth);
            const float height = std::max(8.0f, layer.naturalHeight);
            const ImVec2 center(origin.x + (state.x + effectX) * fit,
                                origin.y + (state.y + effectY) * fit);
            const float radians = (state.rotation + effectRotation) * 0.01745329252f;
            const float cosine = std::cos(radians), sine = std::sin(radians);
            const float localScaleX = state.scaleX * effectScale * fit;
            const float localScaleY = state.scaleY * effectScale * fit;
            const auto point = [&](float x, float y) {
                const float sx = x * localScaleX;
                const float sy = y * localScaleY;
                const auto at = proj.map(center.x, center.y, sx * cosine - sy * sine,
                                         sx * sine + sy * cosine);
                return ImVec2(at[0], at[1]);
            };
            const float opacity = state.opacity * channel.opacity * m_masterOpacity *
                                  effectOpacity;
            const ImU32 barColor = colorU32(state.color, opacity);
            const ImU32 tipColor = colorU32(layer.spectrumPeakColor, opacity);
            if (!m_spectrum.empty()) {
                const std::size_t bands = m_spectrum.size();
                const float slot = width / static_cast<float>(bands);
                const float gap = std::min(slot *
                    (1.0f - std::clamp(layer.spectrumBarWidth, 0.08f, 1.0f)), 12.0f);
                const auto level = [&](std::size_t band) {
                    const std::size_t source = layer.spectrumReverse
                        ? bands - 1 - std::min(band, bands - 1)
                        : std::min(band, bands - 1);
                    const float measuredLevel = clamp01(
                        m_spectrum[source] * layer.spectrumSensitivity);
                    return clamp01(layer.spectrumMinimum +
                        (1.0f - layer.spectrumMinimum) * measuredLevel);
                };
                const auto peak = [&](std::size_t band) {
                    const std::size_t source = layer.spectrumReverse
                        ? bands - 1 - std::min(band, bands - 1)
                        : std::min(band, bands - 1);
                    if (source >= layer.spectrumPeakLevel.size()) return level(band);
                    const float measuredPeak = clamp01(layer.spectrumPeakLevel[source] *
                                                       layer.spectrumSensitivity);
                    return clamp01(layer.spectrumMinimum +
                        (1.0f - layer.spectrumMinimum) * measuredPeak);
                };
                // Color por altura: una sola tinta plana no distingue una
                // banda al 20% de otra al 90%, y esa distincion es justo lo que
                // hace que el espectro se lea como movimiento y no como relleno.
                const auto blend = [&](float amplitude) {
                    if (!layer.spectrumGradient) return barColor;
                    std::array<float, 4> mixed{};
                    for (int c = 0; c < 4; ++c)
                        mixed[static_cast<std::size_t>(c)] = mixFloat(
                            state.color[static_cast<std::size_t>(c)],
                            layer.spectrumPeakColor[static_cast<std::size_t>(c)],
                            amplitude);
                    return colorU32(mixed, opacity);
                };
                // Extremos verticales de una banda, compartidos por las formas
                // que se dibujan sobre el eje horizontal.
                const auto span = [&](float amplitude, float& top, float& bottom) {
                    top = layer.spectrumMirror ? -height * 0.5f * amplitude
                                               : height * 0.5f - height * amplitude;
                    bottom = layer.spectrumMirror ? height * 0.5f * amplitude
                                                  : height * 0.5f;
                };
                const auto quadAt = [&](float left, float right, float top,
                                        float bottom, ImU32 color) {
                    const ImVec2 quad[4] = {
                        point(left, top), point(right, top),
                        point(right, bottom), point(left, bottom),
                    };
                    draw->AddConvexPolyFilled(quad, 4, color);
                };

                const float autoAngle = layer.spectrumAutoRotate
                    ? atMs * 0.001f * layer.spectrumRotateSpeed : 0.0f;
                const float spectrumAngle =
                    (layer.spectrumAngleDeg + autoAngle) * 0.01745329252f;
                const float screenLineWidth = std::max(1.0f,
                    layer.spectrumLineWidth * fit *
                    (std::abs(state.scaleX) + std::abs(state.scaleY)) * 0.5f);
                // El glow es parte de la forma, no un adorno reservado a los
                // presets nuevos. Dear ImGui no hace blur, asi que se dibuja
                // una silueta translucida mas ancha debajo de la geometria.
                const bool spectrumGlow = layer.spectrumGlow > 0.05f;
                const ImU32 spectrumHalo = colorU32(layer.spectrumPeakColor,
                                                     opacity * 0.16f);
                const float spectrumHaloWidth = screenLineWidth +
                    layer.spectrumGlow * fit * 2.0f;
                const float haloLocalX = layer.spectrumGlow * fit /
                    std::max(0.001f, std::abs(localScaleX));
                const float haloLocalY = layer.spectrumGlow * fit /
                    std::max(0.001f, std::abs(localScaleY));
                const auto haloQuadAt = [&](float left, float right, float top,
                                            float bottom) {
                    if (!spectrumGlow) return;
                    quadAt(left - haloLocalX, right + haloLocalX,
                           top - haloLocalY, bottom + haloLocalY, spectrumHalo);
                };

                if(layer.spectrumStyle==SpectrumStyle::DoubleWave) {
                    std::vector<ImVec2> top,bottom;
                    for(size_t i=0;i<bands;++i) {
                        const float x=-width*.5f+width*float(i)/float(std::max<size_t>(1,bands-1));
                        const float y=level(i)*height*.45f;
                        top.push_back(point(x,-y));bottom.push_back(point(x,y));
                        if(i>0 && layer.spectrumGradient) {
                            const ImVec2 q[]={top[i-1],top[i],bottom[i],bottom[i-1]};
                            draw->AddConvexPolyFilled(q,4,colorU32(layer.spectrumPeakColor,opacity*.15f));
                        }
                    }
                    if(top.size()>1) {
                        draw->AddPolyline(top.data(),int(top.size()),barColor,ImDrawFlags_None,screenLineWidth);
                        draw->AddPolyline(bottom.data(),int(bottom.size()),tipColor,ImDrawFlags_None,screenLineWidth);
                    }
                } else if (layer.spectrumStyle == SpectrumStyle::OrbitPulseRing) {
                    // El anillo orbital distribuye el espectro en espejo en
                    // las dos mitades. La rotacion es geometrica y continua;
                    // no desplaza las bandas ni altera el analisis de audio.
                    const float radius = std::min(width, height) * 0.5f;
                    const float inner = std::clamp(layer.spectrumRadius, 0.02f, 0.9f) *
                                        radius;
                    const float reach = std::max(1.0f, radius - inner);
                    const float step = 6.2831853f / static_cast<float>(bands);
                    std::array<float, 4> haloColor = state.color;
                    haloColor[3] = 1.0f;
                    const ImU32 halo = colorU32(haloColor, opacity * 0.16f);
                    for (std::size_t band = 0; band < bands; ++band) {
                        const float around = static_cast<float>(band) /
                                             static_cast<float>(bands);
                        const float mirrored = around <= 0.5f
                            ? around * 2.0f : (1.0f - around) * 2.0f;
                        const std::size_t source = static_cast<std::size_t>(std::clamp(
                            std::round(mirrored * static_cast<float>(bands - 1)),
                            0.0f, static_cast<float>(bands - 1)));
                        const float amplitude = level(source);
                        const float angle = spectrumAngle + step * static_cast<float>(band);
                        const ImVec2 from = point(std::cos(angle) * inner,
                                                  std::sin(angle) * inner);
                        const ImVec2 to = point(std::cos(angle) *
                                                   (inner + reach * amplitude),
                                                std::sin(angle) *
                                                   (inner + reach * amplitude));
                        if (spectrumGlow)
                            draw->AddLine(from, to, halo, spectrumHaloWidth);
                        const ImU32 color = blend(amplitude);
                        draw->AddLine(from, to, color, screenLineWidth);
                        // Tapas redondas como la referencia, no rectangulos en
                        // abanico. Se notan especialmente con barras blancas.
                        draw->AddCircleFilled(from, screenLineWidth * 0.5f, color, 12);
                        draw->AddCircleFilled(to, screenLineWidth * 0.5f, color, 12);
                    }
                } else if (layer.spectrumStyle == SpectrumStyle::NeonArc) {
                    const float radius = std::min(width, height) * 0.5f;
                    const float inner = std::clamp(layer.spectrumRadius, 0.02f, 0.9f) *
                                        radius;
                    const float reach = std::max(1.0f, radius - inner);
                    const float sweep = std::clamp(layer.spectrumArcDegrees,
                                                   30.0f, 360.0f) * 0.01745329252f;
                    std::array<float, 4> haloColor = layer.spectrumPeakColor;
                    haloColor[3] = 1.0f;
                    const ImU32 halo = colorU32(haloColor, opacity * 0.18f);
                    for (std::size_t band = 0; band < bands; ++band) {
                        const float ratio = bands > 1
                            ? static_cast<float>(band) /
                              static_cast<float>(bands - 1) : 0.0f;
                        const float amplitude = level(band);
                        const float angle = spectrumAngle - sweep * 0.5f + sweep * ratio;
                        const ImVec2 from = point(std::cos(angle) * inner,
                                                  std::sin(angle) * inner);
                        const ImVec2 to = point(std::cos(angle) *
                                                   (inner + reach * amplitude),
                                                std::sin(angle) *
                                                   (inner + reach * amplitude));
                        if (spectrumGlow)
                            draw->AddLine(from, to, halo, spectrumHaloWidth);
                        const ImU32 color = blend(amplitude);
                        draw->AddLine(from, to, color, screenLineWidth);
                        draw->AddCircleFilled(to, screenLineWidth * 0.5f, color, 12);
                    }
                } else if (layer.spectrumStyle == SpectrumStyle::MirrorRibbon) {
                    std::vector<ImVec2> upper, lower;
                    upper.reserve(bands);
                    lower.reserve(bands);
                    for (std::size_t band = 0; band < bands; ++band) {
                        const float amplitude = level(band);
                        const float x = -width * 0.5f + slot *
                            (static_cast<float>(band) + 0.5f);
                        const float reach = height * 0.5f * amplitude;
                        upper.push_back(point(x, -reach));
                        lower.push_back(point(x, reach));
                    }
                    for (std::size_t band = 1; band < bands; ++band) {
                        std::array<float, 4> fillColor{};
                        const float amplitude = level(band);
                        for (int channelIndex = 0; channelIndex < 4; ++channelIndex)
                            fillColor[static_cast<std::size_t>(channelIndex)] = mixFloat(
                                state.color[static_cast<std::size_t>(channelIndex)],
                                layer.spectrumPeakColor[static_cast<std::size_t>(channelIndex)],
                                amplitude);
                        fillColor[3] = 1.0f;
                        const ImVec2 piece[4] = {upper[band - 1], upper[band],
                                                 lower[band], lower[band - 1]};
                        draw->AddConvexPolyFilled(piece, 4,
                            colorU32(fillColor, opacity * 0.24f));
                    }
                    if (upper.size() > 1) {
                        if (spectrumGlow) {
                            const ImU32 halo = colorU32(layer.spectrumPeakColor,
                                                       opacity * 0.20f);
                            draw->AddPolyline(upper.data(), static_cast<int>(upper.size()),
                                              halo, 0, spectrumHaloWidth);
                            draw->AddPolyline(lower.data(), static_cast<int>(lower.size()),
                                              halo, 0, spectrumHaloWidth);
                        }
                        draw->AddPolyline(upper.data(), static_cast<int>(upper.size()),
                                          tipColor, 0, screenLineWidth);
                        draw->AddPolyline(lower.data(), static_cast<int>(lower.size()),
                                          tipColor, 0, screenLineWidth);
                    }
                } else if (layer.spectrumStyle == SpectrumStyle::Radial) {
                    // En radial el espectro deja de ser una barra de progreso y
                    // pasa a ser un objeto: se puede poner detras del personaje
                    // sin partir el encuadre en dos mitades.
                    const float inner = std::max(0.02f, layer.spectrumRadius) *
                                        std::min(width, height) * 0.5f;
                    const float reach = std::min(width, height) * 0.5f - inner;
                    const float step = 6.2831853f / static_cast<float>(bands);
                    for (std::size_t band = 0; band < bands; ++band) {
                        const float amplitude = level(band);
                        const float angle = spectrumAngle +
                                            step * static_cast<float>(band);
                        const float half = step * 0.5f *
                            std::clamp(layer.spectrumBarWidth, 0.08f, 1.0f);
                        const float outer = inner + reach * amplitude;
                        const ImVec2 wedge[4] = {
                            point(std::cos(angle - half) * inner,
                                  std::sin(angle - half) * inner),
                            point(std::cos(angle - half) * outer,
                                  std::sin(angle - half) * outer),
                            point(std::cos(angle + half) * outer,
                                  std::sin(angle + half) * outer),
                            point(std::cos(angle + half) * inner,
                                  std::sin(angle + half) * inner),
                        };
                        if (spectrumGlow) {
                            const ImVec2 from = point(std::cos(angle) * inner,
                                                      std::sin(angle) * inner);
                            const ImVec2 to = point(std::cos(angle) * outer,
                                                    std::sin(angle) * outer);
                            draw->AddLine(from, to, spectrumHalo,
                                          spectrumHaloWidth);
                        }
                        draw->AddConvexPolyFilled(wedge, 4, blend(amplitude));
                        if (!layer.spectrumPeakHold) continue;
                        const float mark = inner + reach * peak(band);
                        draw->AddLine(point(std::cos(angle - half) * mark,
                                            std::sin(angle - half) * mark),
                                      point(std::cos(angle + half) * mark,
                                            std::sin(angle + half) * mark),
                                      tipColor, 2.0f);
                    }
                } else if (layer.spectrumStyle == SpectrumStyle::Line ||
                           layer.spectrumStyle == SpectrumStyle::Area) {
                    // Una curva lee la FORMA del espectro; las barras leen
                    // banda a banda. Son dos lecturas distintas del mismo dato.
                    std::vector<ImVec2> tips;
                    tips.reserve(bands);
                    for (std::size_t band = 0; band < bands; ++band) {
                        float top = 0.0f, bottom = 0.0f;
                        span(level(band), top, bottom);
                        tips.push_back(point(-width * 0.5f + slot *
                            (static_cast<float>(band) + 0.5f), top));
                    }
                    if (layer.spectrumStyle == SpectrumStyle::Area) {
                        const float base = layer.spectrumMirror
                            ? 0.0f : height * 0.5f;
                        for (std::size_t band = 1; band < tips.size(); ++band) {
                            const float x0 = -width * 0.5f + slot *
                                (static_cast<float>(band - 1) + 0.5f);
                            const float x1 = -width * 0.5f + slot *
                                (static_cast<float>(band) + 0.5f);
                            const ImVec2 piece[4] = {
                                tips[band - 1], tips[band],
                                point(x1, base), point(x0, base),
                            };
                            draw->AddConvexPolyFilled(piece, 4,
                                blend(level(band)));
                        }
                    }
                    if (tips.size() > 1 && spectrumGlow)
                        draw->AddPolyline(tips.data(), static_cast<int>(tips.size()),
                                          spectrumHalo, 0, spectrumHaloWidth);
                    if (tips.size() > 1)
                        draw->AddPolyline(tips.data(), static_cast<int>(tips.size()),
                                          tipColor, 0, screenLineWidth);
                    if (layer.spectrumMirror) {
                        std::vector<ImVec2> lower;
                        lower.reserve(bands);
                        for (std::size_t band = 0; band < bands; ++band) {
                            float top = 0.0f, bottom = 0.0f;
                            span(level(band), top, bottom);
                            lower.push_back(point(-width * 0.5f + slot *
                                (static_cast<float>(band) + 0.5f), bottom));
                        }
                        if (lower.size() > 1 && spectrumGlow)
                            draw->AddPolyline(lower.data(),
                                static_cast<int>(lower.size()), spectrumHalo, 0,
                                spectrumHaloWidth);
                        if (lower.size() > 1)
                            draw->AddPolyline(lower.data(),
                                static_cast<int>(lower.size()), tipColor, 0,
                                screenLineWidth);
                    }
                } else if (layer.spectrumStyle == SpectrumStyle::Dots) {
                    for (std::size_t band = 0; band < bands; ++band) {
                        const float amplitude = level(band);
                        float top = 0.0f, bottom = 0.0f;
                        span(amplitude, top, bottom);
                        const float x = -width * 0.5f + slot *
                            (static_cast<float>(band) + 0.5f);
                        const float radius = std::max(1.5f,
                            (slot - gap) * 0.5f * localScaleX);
                        if (spectrumGlow)
                            draw->AddCircleFilled(point(x, top),
                                radius + layer.spectrumGlow * fit,
                                spectrumHalo, 18);
                        draw->AddCircleFilled(point(x, top), radius,
                                              blend(amplitude));
                        if (layer.spectrumMirror && spectrumGlow)
                            draw->AddCircleFilled(point(x, bottom),
                                radius + layer.spectrumGlow * fit,
                                spectrumHalo, 18);
                        if (layer.spectrumMirror)
                            draw->AddCircleFilled(point(x, bottom), radius,
                                                  blend(amplitude));
                    }
                } else if (layer.spectrumStyle == SpectrumStyle::Segments) {
                    // Bloques sueltos, estilo panel de LEDs. Cuantizar la
                    // altura hace legible una diferencia pequena que en barra
                    // continua no se aprecia.
                    const int steps = 16;
                    for (std::size_t band = 0; band < bands; ++band) {
                        const float amplitude = level(band);
                        const int lit = static_cast<int>(amplitude *
                                                         static_cast<float>(steps));
                        const float left = -width * 0.5f + slot *
                            static_cast<float>(band) + gap * 0.5f;
                        const float right = left + std::max(1.0f, slot - gap);
                        const float cell = height / static_cast<float>(steps);
                        for (int s = 0; s < lit; ++s) {
                            const float ratio = static_cast<float>(s + 1) /
                                                static_cast<float>(steps);
                            const float top = layer.spectrumMirror
                                ? -cell * static_cast<float>(s + 1) + cell * 0.18f
                                : height * 0.5f - cell * static_cast<float>(s + 1) +
                                  cell * 0.18f;
                            haloQuadAt(left, right, top, top + cell * 0.64f);
                            quadAt(left, right, top, top + cell * 0.64f,
                                   blend(ratio));
                            if (!layer.spectrumMirror) continue;
                            haloQuadAt(left, right, -top - cell * 0.64f, -top);
                            quadAt(left, right, -top - cell * 0.64f, -top,
                                   blend(ratio));
                        }
                    }
                } else {
                    for (std::size_t band = 0; band < bands; ++band) {
                        const float amplitude = level(band);
                        float top = 0.0f, bottom = 0.0f;
                        span(amplitude, top, bottom);
                        const float left = -width * 0.5f + slot *
                            static_cast<float>(band) + gap * 0.5f;
                        const float right = left + std::max(1.0f, slot - gap);
                        haloQuadAt(left, right, top, bottom);
                        quadAt(left, right, top, bottom, blend(amplitude));
                    }
                }
                // La cresta va DESPUES de las barras en las formas verticales,
                // para que se vea sobre ellas y no debajo.
                if (layer.spectrumPeakHold &&
                    layer.spectrumStyle != SpectrumStyle::Radial &&
                    layer.spectrumStyle != SpectrumStyle::Line &&
                    layer.spectrumStyle != SpectrumStyle::Area &&
                    layer.spectrumStyle != SpectrumStyle::OrbitPulseRing &&
                    layer.spectrumStyle != SpectrumStyle::NeonArc &&
                    layer.spectrumStyle != SpectrumStyle::MirrorRibbon &&
                    layer.spectrumStyle != SpectrumStyle::DoubleWave) {
                    for (std::size_t band = 0; band < bands; ++band) {
                        float top = 0.0f, bottom = 0.0f;
                        span(peak(band), top, bottom);
                        const float left = -width * 0.5f + slot *
                            static_cast<float>(band) + gap * 0.5f;
                        const float right = left + std::max(1.0f, slot - gap);
                        quadAt(left, right, top - 3.0f, top, tipColor);
                        if (layer.spectrumMirror)
                            quadAt(left, right, bottom, bottom + 3.0f, tipColor);
                    }
                }
            }
            const ImVec2 bounds[4] = {
                point(-width * 0.5f, -height * 0.5f),
                point( width * 0.5f, -height * 0.5f),
                point( width * 0.5f,  height * 0.5f),
                point(-width * 0.5f,  height * 0.5f),
            };
            const float minimumX = std::min({bounds[0].x, bounds[1].x,
                                             bounds[2].x, bounds[3].x});
            const float minimumY = std::min({bounds[0].y, bounds[1].y,
                                             bounds[2].y, bounds[3].y});
            const float maximumX = std::max({bounds[0].x, bounds[1].x,
                                             bounds[2].x, bounds[3].x});
            const float maximumY = std::max({bounds[0].y, bounds[1].y,
                                             bounds[2].y, bounds[3].y});
            // Sin lista de impactos no hay raton al que responder: al
            // exportar se pasa nula y la composicion sale igual.
            if (hits) hits->push_back({index, {minimumX, minimumY}, {maximumX, maximumY}, point(0.0f, 0.0f)});
            if (selection && index == m_selected)
                draw->AddPolyline(bounds, 4, IM_COL32(255, 196, 74, 255),
                                  ImDrawFlags_Closed, 2.0f);
            continue;
        }

        if (layer.type == LayerType::Gradient) {
            // El fondo ocupa el lienzo; su transformacion sirve para girarlo o
            // desbordarlo, no para encogerlo hasta ser un rectangulo mas.
            const float width = static_cast<float>(m_canvasWidth);
            const float height = static_cast<float>(m_canvasHeight);
            const ImVec2 center(origin.x + (state.x + effectX) * fit,
                                origin.y + (state.y + effectY) * fit);
            const float radians = (state.rotation + effectRotation) *
                                  0.01745329252f;
            const float cosine = std::cos(radians), sine = std::sin(radians);
            const float localScaleX = state.scaleX * effectScale * fit;
            const float localScaleY = state.scaleY * effectScale * fit;
            const auto point = [&](float x, float y) {
                const float sx = x * localScaleX;
                const float sy = y * localScaleY;
                const auto at = proj.map(center.x, center.y, sx * cosine - sy * sine,
                                         sx * sine + sy * cosine);
                return ImVec2(at[0], at[1]);
            };
            const float opacity = clamp01(state.opacity * channel.opacity *
                                           m_masterOpacity * effectOpacity);
            // ImGui no sabe dibujar un degradado GIRADO -`AddRectFilledMulti-
            // Color` no gira-, asi que se dibuja a tiras perpendiculares al
            // angulo. Sesenta y cuatro se leen como un degradado continuo y
            // giran con la capa, que es lo que un degradado con angulo pide.
            const float gradRad = layer.gradientAngle * 0.01745329252f;
            const float dx = std::cos(gradRad), dy = std::sin(gradRad);
            const float along = (std::abs(width * dx) +
                                 std::abs(height * dy)) * 0.5f;
            const float across = (std::abs(width * dy) +
                                  std::abs(height * dx)) * 0.5f;
            // La fase avanza con el tiempo y el recorrido se PLIEGA: asi al
            // desplazarse no aparece la costura donde el color final vuelve al
            // inicial. Con velocidad cero la fase es cero y queda el degradado
            // recto de toda la vida.
            const float phase = layer.gradientDriftHz *
                                static_cast<float>(atMs) * 0.001f;
            const int strips = 64;
            for (int strip = 0; strip < strips; ++strip) {
                const float t0 = static_cast<float>(strip) / strips;
                const float t1 = static_cast<float>(strip + 1) / strips;
                float folded = std::fmod((t0 + phase) * 0.5f, 1.0f);
                if (folded < 0.0f) folded += 1.0f;
                folded *= 2.0f;
                const float mix = folded <= 1.0f ? folded : 2.0f - folded;
                std::array<float, 4> tint{};
                for (int part = 0; part < 4; ++part)
                    tint[part] = state.color[part] +
                        (layer.gradientColor[part] - state.color[part]) * mix;
                const float a0 = -along + 2.0f * along * t0;
                const float a1 = -along + 2.0f * along * t1;
                draw->AddQuadFilled(
                    point(dx * a0 - dy * across, dy * a0 + dx * across),
                    point(dx * a1 - dy * across, dy * a1 + dx * across),
                    point(dx * a1 + dy * across, dy * a1 - dx * across),
                    point(dx * a0 + dy * across, dy * a0 - dx * across),
                    colorU32(tint, opacity));
            }
            // Niebla: manchas grandes y lentas del segundo tinte. No es humo
            // simulado y no pretende serlo; es lo que hace que un degradado
            // plano deje de parecer un PNG.
            if (layer.gradientFog > 0.001f) {
                const float haze = clamp01(layer.gradientFog);
                for (int blob = 0; blob < 5; ++blob) {
                    const float seed = static_cast<float>(blob) * 2.399963f;
                    const float slow = static_cast<float>(atMs) * 0.00004f;
                    const float bx = std::sin(seed + slow * (1.0f + seed * 0.3f));
                    const float by = std::cos(seed * 1.7f + slow * 1.3f);
                    const float radius = (0.20f + 0.10f * std::sin(seed * 3.1f)) *
                                         std::max(width, height);
                    for (int ring = 4; ring >= 1; --ring) {
                        const float scale = static_cast<float>(ring) / 4.0f;
                        draw->AddCircleFilled(
                            point(bx * width * 0.34f, by * height * 0.30f),
                        // `localScaleX` ya lleva dentro el zoom del
                        // lienzo, asi que convierte el radio de unidades de
                        // lienzo a pantalla el solo.
                            radius * scale *
                                std::max(0.05f, std::abs(localScaleX)),
                            colorU32(layer.gradientColor,
                                     opacity * haze * 0.06f), 24);
                    }
                }
            }
            if (selection && index == m_selected) {
                const ImVec2 bounds[4] = {
                    point(-width * 0.5f, -height * 0.5f),
                    point(width * 0.5f, -height * 0.5f),
                    point(width * 0.5f, height * 0.5f),
                    point(-width * 0.5f, height * 0.5f)};
                draw->AddPolyline(bounds, 4, IM_COL32(255, 196, 74, 255),
                                  ImDrawFlags_Closed, 2.0f);
            }
            continue;
        }

        if (layer.type == LayerType::Oscilloscope) {
            const float width = std::max(80.0f, layer.naturalWidth);
            const float height = std::max(40.0f, layer.naturalHeight);
            const ImVec2 center(origin.x + (state.x + effectX) * fit,
                                origin.y + (state.y + effectY) * fit);
            const float radians = (state.rotation + effectRotation) *
                                  0.01745329252f;
            const float cosine = std::cos(radians), sine = std::sin(radians);
            const float localScaleX = state.scaleX * effectScale * fit;
            const float localScaleY = state.scaleY * effectScale * fit;
            const auto point = [&](float x, float y) {
                const float sx = x * localScaleX;
                const float sy = y * localScaleY;
                const auto at = proj.map(center.x, center.y, sx * cosine - sy * sine,
                                         sx * sine + sy * cosine);
                return ImVec2(at[0], at[1]);
            };
            const float opacity = clamp01(state.opacity * channel.opacity *
                                           m_masterOpacity * effectOpacity);
            if (layer.oscilloscopeGrid) {
                const ImU32 minor = colorU32(state.color, opacity * 0.08f);
                const ImU32 major = colorU32(state.color, opacity * 0.17f);
                for (int column = 0; column <= 8; ++column) {
                    const float x = -width * 0.5f + width * column / 8.0f;
                    draw->AddLine(point(x, -height * 0.5f),
                                  point(x, height * 0.5f),
                                  column == 4 ? major : minor, 1.0f);
                }
                for (int row = 0; row <= 4; ++row) {
                    const float y = -height * 0.5f + height * row / 4.0f;
                    draw->AddLine(point(-width * 0.5f, y),
                                  point(width * 0.5f, y),
                                  row == 2 ? major : minor, 1.0f);
                }
            }
            const std::size_t columns = static_cast<std::size_t>(std::clamp(
                width * std::max(0.2f, std::abs(localScaleX)) * 0.65f,
                64.0f, 768.0f));
            const int traces = layer.oscilloscopePersistence <= 0.01f ? 1 : 4;
            for (int trace = traces - 1; trace >= 0; --trace) {
                const double delay = static_cast<double>(trace) *
                    std::max(1.0f, layer.oscilloscopeSpanMs) * 0.16;
                const std::vector<float> samples = spectrumSourceWave(host,layer,atMs-delay,
                    std::max(2.0f,layer.oscilloscopeSpanMs),columns);
                if (samples.size() < 2) continue;
                std::vector<ImVec2> points;
                points.reserve(samples.size());
                for (std::size_t sample = 0; sample < samples.size(); ++sample) {
                    const float ratio = static_cast<float>(sample) /
                        static_cast<float>(samples.size() - 1);
                    points.push_back(point(
                        -width * 0.5f + width * ratio,
                        -std::clamp(samples[sample] * layer.oscilloscopeGain,
                                    -1.0f, 1.0f) * height * 0.44f));
                }
                const float history = trace == 0 ? 1.0f :
                    std::pow(clamp01(layer.oscilloscopePersistence),
                             static_cast<float>(trace)) * 0.48f;
                const float lineWidth = std::max(0.75f,
                    layer.oscilloscopeLineWidth * fit *
                    (std::abs(state.scaleX) + std::abs(state.scaleY)) * 0.5f);
                if (trace == 0 && effectGlow > 0.01f)
                    draw->AddPolyline(points.data(), static_cast<int>(points.size()),
                        colorU32(state.color, opacity * 0.17f), 0,
                        lineWidth + effectGlow * fit * 1.5f);
                draw->AddPolyline(points.data(), static_cast<int>(points.size()),
                    colorU32(state.color, opacity * history), 0, lineWidth);
            }
            const ImVec2 bounds[4] = {
                point(-width * 0.5f, -height * 0.5f),
                point( width * 0.5f, -height * 0.5f),
                point( width * 0.5f,  height * 0.5f),
                point(-width * 0.5f,  height * 0.5f),
            };
            const float minimumX = std::min({bounds[0].x, bounds[1].x,
                                             bounds[2].x, bounds[3].x});
            const float minimumY = std::min({bounds[0].y, bounds[1].y,
                                             bounds[2].y, bounds[3].y});
            const float maximumX = std::max({bounds[0].x, bounds[1].x,
                                             bounds[2].x, bounds[3].x});
            const float maximumY = std::max({bounds[0].y, bounds[1].y,
                                             bounds[2].y, bounds[3].y});
            if (hits) hits->push_back({index, {minimumX, minimumY}, {maximumX, maximumY}, point(0.0f, 0.0f)});
            if (selection && index == m_selected)
                draw->AddPolyline(bounds, 4, IM_COL32(255, 196, 74, 255),
                                  ImDrawFlags_Closed, 2.0f);
            continue;
        }

        if (layer.type == LayerType::NoteField) {
        const VisualizerStrumLine* line = nullptr;
            for (const VisualizerStrumLine& candidate : m_strumLines)
                if (candidate.index == layer.boundStrumLine) {
                    line = &candidate; break;
                }
            const bool supported = line && line->keyCount == 4;
            const int keys = 4;
            const float width = std::max(80.0f, layer.naturalWidth);
            const float height = std::max(80.0f, layer.naturalHeight);
            const ImVec2 center(origin.x + (state.x + effectX) * fit,
                                origin.y + (state.y + effectY) * fit);
            const float radians = (state.rotation + effectRotation) * 0.01745329252f;
            const float cosine = std::cos(radians), sine = std::sin(radians);
            const float localScaleX = state.scaleX * effectScale * fit;
            const float localScaleY = state.scaleY * effectScale * fit;
            const auto point = [&](float x, float y) {
                const float sx = x * localScaleX;
                const float sy = y * localScaleY;
                const auto at = proj.map(center.x, center.y, sx * cosine - sy * sine,
                                         sx * sine + sy * cosine);
                return ImVec2(at[0], at[1]);
            };
            const float opacity = clamp01(state.opacity * channel.opacity *
                                           m_masterOpacity * effectOpacity);
            const float column = width / static_cast<float>(keys);
            const float receptorY = layer.noteDownscroll
                ? height * 0.5f - 22.0f : -height * 0.5f + 22.0f;
            const std::array<ImU32, 4> colors{{
                IM_COL32(194, 76, 222, static_cast<int>(opacity * 255.0f)),
                IM_COL32(74, 202, 255, static_cast<int>(opacity * 255.0f)),
                IM_COL32(78, 231, 112, static_cast<int>(opacity * 255.0f)),
                IM_COL32(246, 76, 91, static_cast<int>(opacity * 255.0f)),
            }};

            // LA SKIN DEL PROYECTO. Antes esto eran rombos: ni la skin ni nada
            // que se pareciera al juego, que es justo lo unico que un carril de
            // notas tiene que hacer bien. Si no hay skin resuelta se vuelve a
            // los rombos, y se dice por que.
            const ImU32 tint = IM_COL32(255, 255, 255,
                                        static_cast<int>(opacity * 255.0f));
            // Cuanto mide de alto una pieza de la skin al ancho al que se va a
            // dibujar. Hace falta para poner la punta del sostenido DETRAS del
            // cuerpo: sin saber su alto solo se puede centrar encima, que es lo
            // que hacia y por eso se comia el final de la cola.
            const auto noteHeadHeight = [&](int direction, int role,
                                            float targetW) -> float {
                if (!host.noteFrame) return 0.0f;
                const VisualizerFrame piece = host.noteFrame(direction, role);
                if (!piece.valid || piece.width <= 0.0f) return 0.0f;
                return targetW * (piece.height / std::max(1.0f, piece.width));
            };
            // `trimTop`/`trimBottom` recortan la TEXTURA por un extremo, sin
            // mover el resto. Es lo que hace el motor con un sostenido que se
            // esta pulsando (`Note.hx:352`): el cuerpo ya viene estirado a lo
            // que dura la nota, asi que lo que queda se corta, no se reescala.
            const auto sprite = [&](int direction, int role, float x, float y,
                                    float targetW, float stretchH,
                                    float trimTop = 0.0f,
                                    float trimBottom = 0.0f) -> bool {
                if (!host.noteFrame || !host.renderer) return false;
                const VisualizerFrame piece = host.noteFrame(direction, role);
                if (!piece.valid || piece.source.empty()) return false;
                const GlRenderer::PreviewImage image =
                    host.renderer->previewImage(piece.source);
                if (!image.ok) return false;
                // La proporcion es la del frame; el ancho lo pone la columna.
                // Asi la skin se ve como es aunque el carril este a otra
                // escala, que es lo que se espera de un sprite y no de un
                // esquema.
                const float halfW = targetW * 0.5f;
                const float halfH = stretchH > 0.0f
                    ? stretchH * 0.5f
                    : targetW * (piece.height / std::max(1.0f, piece.width)) * 0.5f;
                float ax0 = piece.uv0x, ay0 = piece.uv0y;
                float ax1 = piece.uv1x, ay1 = piece.uv1y;
                if (trimTop > 0.0f || trimBottom > 0.0f) {
                    // En un frame girado el eje vertical de la pantalla es el
                    // eje X del atlas, y va de `uv1x` arriba a `uv0x` abajo.
                    if (piece.rotated) {
                        const float span = ax0 - ax1;
                        ax1 += span * trimTop;
                        ax0 -= span * trimBottom;
                    } else {
                        const float span = ay1 - ay0;
                        ay0 += span * trimTop;
                        ay1 -= span * trimBottom;
                    }
                }
                ImVec2 uv0(ax0, ay0), uv1(ax1, ay0);
                ImVec2 uv2(ax1, ay1), uv3(ax0, ay1);
                if (piece.rotated) {
                    // Un frame girado en el atlas se lee por las esquinas, no
                    // desgirando la imagen entera.
                    uv0 = ImVec2(ax1, ay0);
                    uv1 = ImVec2(ax1, ay1);
                    uv2 = ImVec2(ax0, ay1);
                    uv3 = ImVec2(ax0, ay0);
                }
                draw->AddImageQuad(
                    ImTextureRef(static_cast<ImTextureID>(image.texture)),
                    point(x - halfW, y - halfH), point(x + halfW, y - halfH),
                    point(x + halfW, y + halfH), point(x - halfW, y + halfH),
                    uv0, uv1, uv2, uv3, tint);
                return true;
            };
            // El receptor ocupa casi toda su columna, como en el juego: los
            // cuatro juntos llenan el carril.
            const float noteWidth = column * 0.86f;
            bool skinned = false;
            for (int lane = 0; lane < keys; ++lane) {
                const float x = -width * 0.5f + column * (lane + 0.5f);
                if (sprite(lane, 0, x, receptorY, noteWidth, 0.0f)) {
                    skinned = true;
                    continue;
                }
                const float radius = std::max(5.0f, std::min(column * 0.34f, 18.0f));
                drawDiamond(draw, point(x, receptorY), radius * std::max(0.4f,
                    (std::abs(localScaleX) + std::abs(localScaleY)) * 0.5f),
                    IM_COL32(118, 126, 146, static_cast<int>(opacity * 230.0f)));
            }
            // EL SCROLL DEL JUEGO. Hasta ahora la nota se interpolaba linealmente
            // sobre `noteLookAheadMs`: llegaba al receptor en el instante
            // correcto, pero el ESPACIADO entre notas no era el del juego -dos
            // corcheas seguidas se veian igual de separadas a 1x que a 3x-, y
            // eso es justo lo que se mira en un carril de notas.
            //
            // La formula es la del motor y esta citada en `fml_runtime`:
            //
            //     distancia = (instanteDeLaNota - ahora) * 0.45 * velocidad
            //
            // en pixeles del JUEGO. Para pasarlos al carril se usa el tamaño
            // del receptor como regla: en el juego mide `kSwagWidth * 0.7` y
            // aqui mide `noteWidth`, asi que la proporcion entre notas se
            // conserva sea cual sea la escala a la que hayas puesto la capa.
            const float chartSpeed = line ? line->scrollSpeed : 1.0f;
            const float scrollSpeed = layer.noteScrollSpeed > 0.001f
                ? layer.noteScrollSpeed : std::max(0.05f, chartSpeed);
            const float gameReceptor = 160.0f * 0.7f * 0.7f;   // kSwagWidth * escala
            const float pixelsPerGamePixel = noteWidth / gameReceptor;
            const auto distanceOf = [&](double whenMs) {
                return static_cast<float>((whenMs - atMs) * 0.45 * scrollSpeed) *
                       pixelsPerGamePixel;
            };
            const double lookAhead = std::max(100.0f, layer.noteLookAheadMs);
            if (supported) for (const VisualizerNoteMarker& note : m_noteMarkers) {
                if (note.strumLine != layer.boundStrumLine) continue;
                const double remaining = note.timeMs - atMs;
                const double sustainMs = note.sustainMs > 1.0 ? note.sustainMs : 0.0;
                // UNA NOTA LARGA NO ACABA CUANDO SU CABEZA LLEGA AL RECEPTOR,
                // acaba cuando acaba su sostenido. Antes se descartaba entera
                // en cuanto la cabeza pasaba, asi que al pulsarla desaparecia
                // de golpe -cabeza y cola- en vez de irse consumiendo.
                if (remaining + sustainMs < 0.0 || remaining > lookAhead) continue;
                const bool headPassed = remaining < 0.0;
                const int lane = ((note.lane % keys) + keys) % keys;
                const float x = -width * 0.5f + column * (lane + 0.5f);
                const float travel = height - 54.0f;
                const float distance = distanceOf(note.timeMs);
                const float endDistance = distanceOf(note.timeMs + sustainMs);
                const float y = layer.noteDownscroll
                    ? receptorY - distance : receptorY + distance;
                // Se recorta por GEOMETRIA y no solo por tiempo: con la
                // velocidad real, cuanto cabe en el carril depende de la
                // velocidad, del tamaño de la capa y del zoom. `lookAhead`
                // sigue siendo el prefiltro barato de antes.
                //
                // Los dos extremos, no solo la cabeza: una nota larga que ya
                // se esta pulsando tiene la cabeza detras del receptor y sigue
                // ocupando el carril entero.
                if (distance > height || endDistance < -height) continue;
                const float radius = std::max(4.0f, std::min(column * 0.28f, 15.0f));
                const ImVec2 noteAt = point(x, y);
                // EL SOSTENIDO SE DIBUJA PRIMERO, y por debajo del cuerpo: en
                // el juego la cola sale por detras de la nota, no encima.
                if (sustainMs > 0.0) {
                    // EL FINAL DEL SOSTENIDO ES UN INSTANTE, NO UN SIGNO. Se
                    // saca de la misma funcion que la cabeza, evaluada cuando
                    // acaba la nota. Antes se calculaba aparte y con el signo
                    // cambiado, asi que la cola salia HACIA el receptor en vez
                    // de alejarse: en upscroll subia cruzando los receptores y
                    // se dibujaba por encima de ellos.
                    //
                    // Teniendo un solo convenio -el de `y`- ya no hay un
                    // segundo signo que pueda dejar de estar de acuerdo.
                    float tailY = layer.noteDownscroll
                        ? receptorY - endDistance : receptorY + endDistance;
                    // Un sostenido larguisimo no necesita dibujarse entero:
                    // fuera del carril no se ve. El recorte conserva el
                    // sentido, que es lo que antes se perdia.
                    const float span = tailY - y;
                    const float limit = travel * 4.0f;
                    if (std::abs(span) > limit)
                        tailY = y + (span < 0.0f ? -limit : limit);
                    bool drawn = false;
                    if (skinned) {
                        // La punta conserva su proporcion -estirarla la
                        // deformaria, y es donde se mira si la nota acaba-, asi
                        // que ocupa su alto natural y el cuerpo llega solo
                        // hasta donde ella empieza. Antes la punta se centraba
                        // justo en el final y se comia media cola.
                        const float capHeight =
                            noteHeadHeight(lane, 3, noteWidth * 0.52f);
                        const float toward = tailY >= y ? 1.0f : -1.0f;
                        const float bodyEnd = tailY - toward * capHeight * 0.5f;
                        // LO YA PULSADO SE CORTA POR EL LADO DE LA CABEZA. El
                        // cuerpo esta estirado a lo que dura la nota, asi que
                        // reescalar el trozo que queda apretaria el dibujo
                        // contra el receptor; el motor lo recorta
                        // (`Note.hx:352`) y deja quieto lo que sobrevive.
                        const float bodySpan = bodyEnd - y;
                        float eaten = 0.0f;
                        if (headPassed && std::abs(bodySpan) > 0.01f)
                            eaten = std::clamp((receptorY - y) / bodySpan,
                                               0.0f, 1.0f);
                        const bool headAtTop = bodyEnd >= y;
                        drawn = true;
                        if (eaten < 0.999f) {
                            const float bodyStart = y + bodySpan * eaten;
                            const float mid = (bodyStart + bodyEnd) * 0.5f;
                            drawn = sprite(lane, 2, x, mid, noteWidth * 0.52f,
                                           std::abs(bodyEnd - bodyStart),
                                           headAtTop ? eaten : 0.0f,
                                           headAtTop ? 0.0f : eaten);
                        }
                        sprite(lane, 3, x, bodyEnd + toward * capHeight * 0.5f,
                               noteWidth * 0.52f, 0.0f);
                    }
                    if (!drawn)
                        draw->AddLine(point(x, headPassed ? receptorY : y),
                                      point(x, tailY), colors[lane % 4],
                                      std::max(2.0f, radius * 0.55f));
                }
                // La cabeza ya no esta: en el juego la pulsacion se la lleva y
                // lo que queda en el carril es la cola consumiendose.
                if (headPassed) continue;
                if (sprite(lane, 1, x, y, noteWidth, 0.0f)) continue;
                drawDiamond(draw, noteAt, radius * std::max(0.4f,
                    (std::abs(localScaleX) + std::abs(localScaleY)) * 0.5f),
                    colors[lane % 4]);
            }
            if (supported && !skinned) {
                // Un carril sin skin no esta roto, pero tampoco es lo que se
                // pidio: decirlo evita concluir que el programa dibuja asi.
                const char* why = uiText(
                    "No project noteskin resolved: drawing the schematic.");
                const ImVec2 size = ImGui::CalcTextSize(why);
                draw->AddText(ImVec2(center.x - size.x * 0.5f,
                                     center.y + height * 0.5f * std::abs(localScaleY) -
                                         size.y - 4.0f),
                              IM_COL32(225, 180, 90, 200), why);
            }
            if (!supported) {
                const char* message = line
                    ? uiText("Multikey note fields are planned for a later version.")
                    : uiText("Choose a 4-key strumline.");
                const ImVec2 textSize = ImGui::CalcTextSize(message);
                draw->AddText(ImVec2(center.x - textSize.x * 0.5f,
                                     center.y - textSize.y * 0.5f),
                              IM_COL32(225, 180, 90, 235), message);
            }
            const ImVec2 bounds[4] = {
                point(-width * 0.5f, -height * 0.5f),
                point( width * 0.5f, -height * 0.5f),
                point( width * 0.5f,  height * 0.5f),
                point(-width * 0.5f,  height * 0.5f),
            };
            const float minimumX = std::min({bounds[0].x, bounds[1].x,
                                             bounds[2].x, bounds[3].x});
            const float minimumY = std::min({bounds[0].y, bounds[1].y,
                                             bounds[2].y, bounds[3].y});
            const float maximumX = std::max({bounds[0].x, bounds[1].x,
                                             bounds[2].x, bounds[3].x});
            const float maximumY = std::max({bounds[0].y, bounds[1].y,
                                             bounds[2].y, bounds[3].y});
            // Sin lista de impactos no hay raton al que responder: al
            // exportar se pasa nula y la composicion sale igual.
            if (hits) hits->push_back({index, {minimumX, minimumY}, {maximumX, maximumY}, point(0.0f, 0.0f)});
            if (selection && index == m_selected)
                draw->AddPolyline(bounds, 4, IM_COL32(255, 196, 74, 255),
                                  ImDrawFlags_Closed, 2.0f);
            continue;
        }

        unsigned int texture = 0;
        int textureWidth = 0, textureHeight = 0;
        float uv0x = layer.uv0x, uv0y = layer.uv0y;
        float uv1x = layer.uv1x, uv1y = layer.uv1y;
        VisualizerFrame characterFrame;
        RenderList stageScene;
        std::string stageError;
        bool stageReady = false;
        if (layer.type == LayerType::Stage && host.stageRenderList) {
            const bool stagePlaying = m_export.running ||
                (host.playing && host.playing());
            stageReady = host.stageRenderList(
                layer.modAssetId, atMs, sourceBeatAtMs(atMs), stagePlaying,
                stageScene, stageError);
        }
        if (layer.type == LayerType::Character) {
            const VisualizerAsset* asset = nullptr;
            for (const VisualizerAsset& candidate : m_modAssets)
                if (candidate.kind == VisualizerAssetKind::Character &&
                    candidate.id == layer.modAssetId) {
                    asset = &candidate; break;
                }
            std::string activeAnimation = layer.animation;
            float animationStart = layer.startMs;
            for (const AnimationCue& cue : layer.animationCues)
                if (cue.atMs <= atMs + 0.5f) {
                    activeAnimation = cue.animation;
                    animationStart = cue.atMs;
                }
            if (layer.noteLinked && asset) {
                const VisualizerNoteMarker* activeNote = nullptr;
                for (const VisualizerNoteMarker& note : m_noteMarkers) {
                    if (note.strumLine != layer.boundStrumLine ||
                        note.timeMs > atMs + 0.5) continue;
                    if (atMs > note.timeMs + note.sustainMs + layer.noteHoldMs) continue;
                    if (!activeNote || note.timeMs > activeNote->timeMs) activeNote = &note;
                }
                if (activeNote) {
                    const std::string token = noteDirectionToken(activeNote->direction);
                    if (!token.empty()) {
                        const std::string preferred = "sing" + token;
                        for (const VisualizerAnimation& animation : asset->animations) {
                            const std::string candidate = lowerAscii(animation.name);
                            if (candidate == preferred ||
                                (candidate.find("sing") != std::string::npos &&
                                 candidate.find(token) != std::string::npos)) {
                                activeAnimation = animation.name;
                                animationStart = static_cast<float>(activeNote->timeMs);
                                break;
                            }
                        }
                    }
                }
            }
            // En FNF el idle no es UNA animacion en bucle: la mayoria de
            // personajes alternan `danceLeft` y `danceRight` en ciclos
            // consecutivos. Repetir siempre la misma es exactamente lo que
            // hace que el personaje se vea tieso: le falta la alternancia, que
            // es de donde sale la sensacion de balanceo.
            const double beatMs = layer.characterTimingV2 ? characterBeatMs(layer,atMs) : sourceBeatLengthMs(atMs);
            if (asset && layer.danceOnBeat && beatMs > 1.0) {
                const std::string current = lowerAscii(activeAnimation);
                const bool idling = current == "idle" || current == "dance" ||
                                    current == "danceleft" || current == "danceright";
                if (idling) {
                    const VisualizerAnimation* left = nullptr;
                    const VisualizerAnimation* right = nullptr;
                    for (const VisualizerAnimation& candidate : asset->animations) {
                        const std::string name = lowerAscii(candidate.name);
                        if (name == "danceleft") left = &candidate;
                        if (name == "danceright") right = &candidate;
                    }
                    if (left && right) {
                        const double cycle = beatMs * std::max(1, layer.danceEvery);
                        const long long tick = static_cast<long long>(
                            std::floor(std::max(0.0f, atMs - layer.startMs) / cycle));
                        const VisualizerAnimation* chosen =
                            (tick % 2 == 0) ? left : right;
                        activeAnimation = chosen->name;
                        // Cada mitad del balanceo arranca en SU ciclo: si
                        // compartieran origen, la segunda entraria por la
                        // mitad y el salto se veria en cada beat.
                        animationStart = layer.startMs +
                            static_cast<float>(cycle * static_cast<double>(tick));
                    }
                }
            }
            const VisualizerAnimation* animation = nullptr;
            if (asset) {  // se reasigna mas abajo al volver al idle
                for (const VisualizerAnimation& candidate : asset->animations)
                    if (lowerAscii(candidate.name) == lowerAscii(activeAnimation)) {
                        animation = &candidate; break;
                    }
                if (!animation && !asset->animations.empty()) animation = &asset->animations.front();
            }
            int logicalFrame = 0;
            if (animation) {
                const int count = std::max(1, animation->frameCount);
                const double fps=std::max(1,animation->fps)*(layer.characterTimingV2 ? layer.characterAnimationRate : 1.f);
                const float elapsed = atMs - animationStart;
                int raw = std::max(0, static_cast<int>(elapsed * fps / 1000.0f));
                const std::string idleName=lowerAscii(animation->name);
                const bool isIdle=idleName=="idle" || idleName=="dance" || idleName=="danceleft" || idleName=="danceright";
                if(layer.characterTimingV2 && isIdle && layer.danceOnBeat) {
                    logicalFrame=viz::idleFrame(elapsed,count,fps,characterBeatMs(layer,atMs)*std::max(1,layer.danceEvery),layer.characterFitIdle);
                } else if (animation->loop) {
                    // Un bucle anclado al beat. Correr a los fps del atlas y ya
                    // esta hace que el personaje respire a su ritmo y no al de
                    // la cancion: es el fallo que se veia al anadir personajes.
                    const double beat = sourceBeatLengthMs(atMs);
                    if (!layer.characterTimingV2 && layer.danceOnBeat && beat > 1.0) {
                        const double cycle = beat * std::max(1, layer.danceEvery);
                        const double phase = std::fmod(
                            std::max(0.0, static_cast<double>(elapsed)), cycle);
                        raw = static_cast<int>(phase * fps / 1000.0);
                        // Y se REPRESENTA una vez por ciclo: llega al ultimo
                        // cuadro y se queda ahi hasta el siguiente. Es lo que
                        // hace el motor -`Character.dance()` llama a
                        // `playAnim` en cada beat y una animacion que no cicla
                        // se para en su ultimo cuadro-. Con `% count` volvia a
                        // empezar DENTRO del beat: un idle de 14 cuadros a 24
                        // fps dura 583 ms y a 144 BPM el beat son 417, asi que
                        // el personaje se reiniciaba a media animacion y
                        // parecia acelerado y a tirones.
                        logicalFrame = std::min(raw, count - 1);
                    } else {
                        logicalFrame = raw % count;
                    }
                } else if (elapsed >= std::max(
                               static_cast<float>(1000.0 * count / fps),
                               std::max(0.0f, layer.holdMs))) {
                    // Sostener antes de soltar. Volver al idle en cuanto se
                    // acaban los cuadros hace que un `sing` de cuatro cuadros
                    // dure 166 ms y el personaje parezca dar tirones; en el
                    // motor se mantiene mientras el personaje canta.
                    // Una animacion que no cicla NO se queda congelada en su
                    // ultimo cuadro: en FNF vuelve al idle cuando termina.
                    // Congelada, un `sing` deja al personaje con la boca
                    // abierta hasta la siguiente pista.
                    const VisualizerAnimation* idle = nullptr;
                    if (asset)
                        for (const VisualizerAnimation& candidate : asset->animations) {
                            const std::string name = lowerAscii(candidate.name);
                            if (name == "idle" || name == "danceleft" ||
                                name == "danceright" || name == "dance") {
                                idle = &candidate;
                                break;
                            }
                        }
                    if (idle) {
                        animation = idle;
                        const int idleCount = std::max(1, idle->frameCount);
                        const double idleFps=std::max(1,idle->fps)*(layer.characterTimingV2 ? layer.characterAnimationRate : 1.f);
                        const double beat=layer.characterTimingV2 ? characterBeatMs(layer,atMs) : sourceBeatLengthMs(atMs);
                        // El idle al que se vuelve arranca donde acabo el
                        // anterior, no en cero: si no, cada nota reiniciaria
                        // el baile y se veria un tiron en cada golpe.
                        const double since = static_cast<double>(atMs) -
                            (animationStart + 1000.0 * count / fps);
                        const double cycle = layer.danceOnBeat && beat > 1.0
                            ? beat * std::max(1, layer.danceEvery)
                            : 1000.0 * idleCount / idleFps;
                        const double phase = std::fmod(std::max(0.0, since), cycle);
                        logicalFrame = static_cast<int>(phase * idleFps / 1000.0) %
                                       idleCount;
                        if(layer.characterTimingV2 && layer.danceOnBeat)
                            logicalFrame=viz::idleFrame(atMs-layer.startMs,idleCount,idleFps,cycle,layer.characterFitIdle);
                    } else {
                        logicalFrame = count - 1;
                    }
                } else {
                    logicalFrame = std::min(raw, count - 1);
                }
                activeAnimation = animation->name;
            }
            if (host.characterFrame)
                characterFrame = host.characterFrame(layer.modAssetId,
                                                      activeAnimation, logicalFrame);
            // ANIMATE. `characterFrame` devuelve invalido para estos atlas
            // -un frame suyo no es un rectangulo, es una composicion de
            // piezas-, asi que hasta ahora se acababa dibujando la lamina
            // entera y salian los brazos y las piernas sueltos por el lienzo.
            //
            // Se compone la animacion a una hoja y se dibuja desde ahi. Va
            // AQUI y no en una pasada aparte porque `activeAnimation` solo se
            // sabe aqui: sale del compas, del clip y de la animacion elegida.
            // Componer es caro, pero solo ocurre cuando cambia la firma.
            if (!characterFrame.valid && host.animateSheet && host.renderer) {
                const std::string want = layer.modAssetId + "\x1f" + activeAnimation;
                if (layer.animateSignature != want) {
                    const VisualizerAnimateSheet sheet =
                        host.animateSheet(layer.modAssetId, activeAnimation);
                    layer.animateSignature = want;
                    layer.animateFrameCount = 0;
                    if (sheet.ok) {
                        if (layer.animateTexture.empty())
                            layer.animateTexture = "fml-visualizer-animate://" +
                                                   std::to_string(layer.id);
                        if (host.renderer->uploadDynamicFrame(
                                layer.animateTexture, sheet.rgba.data(),
                                sheet.width, sheet.height)) {
                            layer.animateColumns = std::max(1, sheet.columns);
                            layer.animateFrameCount = sheet.frames;
                            layer.animateFrameW = sheet.frameWidth;
                            layer.animateFrameH = sheet.frameHeight;
                            layer.animateSheetW = sheet.width;
                            layer.animateSheetH = sheet.height;
                        }
                    } else if (!sheet.error.empty()) {
                        // Un personaje que no se puede componer no puede
                        // quedarse en silencio: antes se dibujaba mal y no
                        // habia forma de saber por que.
                        m_status = std::string(uiText("Animate character")) +
                                   ": " + sheet.error;
                    }
                }
                if (layer.animateFrameCount > 0 && layer.animateSheetW > 0 &&
                    layer.animateSheetH > 0) {
                    const int index = std::clamp(logicalFrame, 0,
                                                 layer.animateFrameCount - 1);
                    const int cx = (index % layer.animateColumns) * layer.animateFrameW;
                    const int cy = (index / layer.animateColumns) * layer.animateFrameH;
                    const float sw = static_cast<float>(layer.animateSheetW);
                    const float sh = static_cast<float>(layer.animateSheetH);
                    characterFrame = VisualizerFrame{};
                    characterFrame.source = layer.animateTexture;
                    characterFrame.uv0x = static_cast<float>(cx) / sw;
                    characterFrame.uv0y = static_cast<float>(cy) / sh;
                    characterFrame.uv1x =
                        static_cast<float>(cx + layer.animateFrameW) / sw;
                    characterFrame.uv1y =
                        static_cast<float>(cy + layer.animateFrameH) / sh;
                    characterFrame.width = static_cast<float>(layer.animateFrameW);
                    characterFrame.height = static_cast<float>(layer.animateFrameH);
                    // Sin desplazamiento: el compositor ya usa un lienzo
                    // COMPARTIDO para toda la animacion, asi que los frames
                    // estan alineados entre si y recolocarlos los movería.
                    characterFrame.valid = true;
                }
            }
        }
        if (layer.type == LayerType::Gameplay) {
            texture = host.gameplayTexture ? host.gameplayTexture() : 0;
            textureWidth = host.gameplayTextureWidth ? host.gameplayTextureWidth() : 0;
            textureHeight = host.gameplayTextureHeight ? host.gameplayTextureHeight() : 0;
            if (host.gameplayTextureUv) {
                const std::array<float, 4> uv = host.gameplayTextureUv();
                uv0x = uv[0]; uv0y = uv[1]; uv1x = uv[2]; uv1y = uv[3];
            } else if (host.gameplayTextureFlipY && host.gameplayTextureFlipY()) {
                uv0y = 1.0f; uv1y = 0.0f;
            }
        } else if (layer.type == LayerType::Character && characterFrame.valid) {
            uv0x = characterFrame.uv0x; uv0y = characterFrame.uv0y;
            uv1x = characterFrame.uv1x; uv1y = characterFrame.uv1y;
            if (host.renderer) {
                const GlRenderer::PreviewImage image =
                    host.renderer->previewImage(characterFrame.source);
                if (image.ok) {
                    texture = image.texture;
                    textureWidth = image.width;
                    textureHeight = image.height;
                }
            }
        } else {
            const std::string path = layer.type == LayerType::Video
                ? (layer.videoFrameReady && atMs < layer.endMs ? layer.videoTexture : std::string()) : layer.type == LayerType::Text
                    ? layer.textTexture : layer.source;
            if (!path.empty() && host.renderer) {
                const GlRenderer::PreviewImage image = host.renderer->previewImage(path);
                if (image.ok) {
                    texture = image.texture;
                    textureWidth = image.width;
                    textureHeight = image.height;
                }
            }
        }

        float width = layer.naturalWidth;
        float height = layer.naturalHeight;
        if (width <= 0.0f && textureWidth > 0)
            width = std::abs(uv1x - uv0x) * textureWidth;
        if (height <= 0.0f && textureHeight > 0)
            height = std::abs(uv1y - uv0y) * textureHeight;
        if (layer.type == LayerType::Character && characterFrame.valid) {
            width = characterFrame.width;
            height = characterFrame.height;
        }
        if (layer.type == LayerType::Gameplay || layer.type == LayerType::Stage) {
            width = kCanvasWidth; height = kCanvasHeight;
        }
        if (width <= 0.0f || height <= 0.0f) {
            width = 320.0f; height = 180.0f;
        }
        float autoScale = 1.0f;
        if (layer.autoFit)
            autoScale = std::min(static_cast<float>(m_canvasWidth) / width,
                                 static_cast<float>(m_canvasHeight) / height);
        if (layer.type == LayerType::Text && layer.fontSize > 0.0f)
            autoScale *= state.fontSize / layer.fontSize;
        const float halfW = width * state.scaleX * autoScale * effectScale * fit * 0.5f;
        const float halfH = height * state.scaleY * autoScale * effectScale * fit * 0.5f;
        const float radians = (state.rotation + effectRotation) * 0.01745329252f;
        const float cosine = std::cos(radians), sine = std::sin(radians);
        const float offsetX = layer.type == LayerType::Character && characterFrame.valid
            ? characterFrame.offsetX * state.scaleX * autoScale * effectScale * fit : 0.0f;
        const float offsetY = layer.type == LayerType::Character && characterFrame.valid
            ? characterFrame.offsetY * state.scaleY * autoScale * effectScale * fit : 0.0f;
        const ImVec2 center(origin.x + (state.x + effectX) * fit +
                                offsetX * cosine - offsetY * sine,
                            origin.y + (state.y + effectY) * fit +
                                offsetX * sine + offsetY * cosine);
        const auto corner = [&](float x, float y) {
            const auto at = proj.map(center.x, center.y, x * cosine - y * sine,
                                     x * sine + y * cosine);
            return ImVec2(at[0], at[1]);
        };
        // La textura por una rejilla proyectada cuando la tarjeta esta
        // inclinada o la camara orbita: un trapecio de una pieza se pliega
        // por la diagonal, porque ImGui interpola las UV en afin por
        // triangulo. Plana, es el quad de siempre.
        const auto projectedImage = [&](ImTextureRef ref, const ImVec2& tl, const ImVec2& tr,
                                        const ImVec2& br, const ImVec2& bl, ImU32 top, ImU32 bottom) {
            if (!proj.projective()) {
                if (top == bottom) { draw->AddImageQuad(ref, corner(-halfW, -halfH), corner(halfW, -halfH), corner(halfW, halfH), corner(-halfW, halfH), tl, tr, br, bl, top); return; }
                draw->PushTextureID(ref);
                draw->PrimReserve(6, 4);
                draw->PrimWriteVtx(corner(-halfW, -halfH), tl, top);
                draw->PrimWriteVtx(corner(halfW, -halfH), tr, top);
                draw->PrimWriteVtx(corner(halfW, halfH), br, bottom);
                draw->PrimWriteVtx(corner(-halfW, halfH), bl, bottom);
                const ImDrawIdx base = static_cast<ImDrawIdx>(draw->_VtxCurrentIdx - 4);
                for (int i : {0, 1, 2, 0, 2, 3}) draw->PrimWriteIdx(static_cast<ImDrawIdx>(base + i));
                draw->PopTextureID();
                return;
            }
            constexpr int cells = 12;
            const auto uvAt = [&](float u, float v) {
                const ImVec2 a(tl.x + (tr.x - tl.x) * u, tl.y + (tr.y - tl.y) * u);
                const ImVec2 b(bl.x + (br.x - bl.x) * u, bl.y + (br.y - bl.y) * u);
                return ImVec2(a.x + (b.x - a.x) * v, a.y + (b.y - a.y) * v);
            };
            const auto tintAt = [&](float v) {
                if (top == bottom) return top;
                const ImVec4 a = ImGui::ColorConvertU32ToFloat4(top), b = ImGui::ColorConvertU32ToFloat4(bottom);
                return ImGui::ColorConvertFloat4ToU32(ImVec4(a.x + (b.x - a.x) * v, a.y + (b.y - a.y) * v, a.z + (b.z - a.z) * v, a.w + (b.w - a.w) * v));
            };
            draw->PushTextureID(ref);
            draw->PrimReserve(cells * cells * 6, (cells + 1) * (cells + 1));
            const ImDrawIdx base = static_cast<ImDrawIdx>(draw->_VtxCurrentIdx);
            for (int row = 0; row <= cells; ++row) for (int column = 0; column <= cells; ++column) {
                const float u = static_cast<float>(column) / cells, v = static_cast<float>(row) / cells;
                draw->PrimWriteVtx(corner(-halfW + 2.0f * halfW * u, -halfH + 2.0f * halfH * v), uvAt(u, v), tintAt(v));
            }
            for (int row = 0; row < cells; ++row) for (int column = 0; column < cells; ++column) {
                const ImDrawIdx a = static_cast<ImDrawIdx>(base + row * (cells + 1) + column);
                const ImDrawIdx b = static_cast<ImDrawIdx>(a + 1), c = static_cast<ImDrawIdx>(a + cells + 1), d = static_cast<ImDrawIdx>(c + 1);
                draw->PrimWriteIdx(a); draw->PrimWriteIdx(b); draw->PrimWriteIdx(d);
                draw->PrimWriteIdx(a); draw->PrimWriteIdx(d); draw->PrimWriteIdx(c);
            }
            draw->PopTextureID();
        };
        const ImVec2 p0 = corner(-halfW, -halfH);
        const ImVec2 p1 = corner( halfW, -halfH);
        const ImVec2 p2 = corner( halfW,  halfH);
        const ImVec2 p3 = corner(-halfW,  halfH);
        ImVec2 shapeMinimum=p0,shapeMaximum=p0;
        bool shapedText=false;
        const float opacity = state.opacity * channel.opacity * m_masterOpacity *
                              effectOpacity;
        const ImDrawCallback blendCallback =
            isolated ? nullptr : blendCallbackFor(static_cast<int>(layer.blend));
        if (blendCallback) draw->AddCallback(blendCallback, nullptr);
        if (layer.type == LayerType::Stage && stageReady) {
            // El Stage llega en espacio logico FNF (1280x720). Primero se
            // aplica SU camara/scroll y despues la transformacion de la capa,
            // igual que si toda la escena fuera un clip anidado de video.
            const Camera& camera = stageScene.camera;
            const auto stagePoint = [&](const DrawCmd& command,
                                        float worldX, float worldY) {
                constexpr float sx = kCanvasWidth * 0.5f;
                constexpr float sy = kCanvasHeight * 0.5f;
                const float rawX = worldX - (camera.x - sx) * command.scrollX;
                const float rawY = worldY - (camera.y - sy) * command.scrollY;
                float logicalX = (rawX - sx) * camera.zoom + sx;
                float logicalY = (rawY - sy) * camera.zoom + sy;
                if (command.zoomFactor != 1.0f && camera.zoom != 0.0f) {
                    const float requested = std::max(
                        1.0f + (camera.zoom - 1.0f) * command.zoomFactor, 0.0f);
                    const float difference = requested / camera.zoom;
                    logicalX = (logicalX - sx) * difference + sx;
                    logicalY = (logicalY - sy) * difference + sy;
                }
                if (camera.angle != 0.0f) {
                    const float cameraRadians = camera.angle * 0.01745329252f;
                    const float cameraCos = std::cos(cameraRadians);
                    const float cameraSin = std::sin(cameraRadians);
                    const float dx = logicalX - sx, dy = logicalY - sy;
                    logicalX = dx * cameraCos - dy * cameraSin + sx;
                    logicalY = dx * cameraSin + dy * cameraCos + sy;
                }
                const float localX = (logicalX - sx) * state.scaleX *
                                     autoScale * effectScale * fit;
                const float localY = (logicalY - sy) * state.scaleY *
                                     autoScale * effectScale * fit;
                const auto at = proj.map(center.x, center.y, localX * cosine - localY * sine,
                                         localX * sine + localY * cosine);
                return ImVec2(at[0], at[1]);
            };
            for (const DrawCmd& command : stageScene.cmds) {
                if (!command.visible || command.alpha <= 0.001f) continue;
                float worldX[4], worldY[4], perspective[4];
                drawCmdCorners(command, worldX, worldY, perspective);
                ImVec2 points[4];
                for (int cornerIndex = 0; cornerIndex < 4; ++cornerIndex)
                    points[cornerIndex] = stagePoint(
                        command, worldX[cornerIndex], worldY[cornerIndex]);
                std::array<float, 4> commandTint{{
                    state.color[0] * command.colorR,
                    state.color[1] * command.colorG,
                    state.color[2] * command.colorB,
                    state.color[3],
                }};
                const ImU32 tint = colorU32(
                    commandTint, opacity * command.alpha);
                if (command.texture == DrawCmd::SolidTexture) {
                    draw->AddConvexPolyFilled(points, 4, tint);
                    continue;
                }
                if (command.texture < 0 ||
                    command.texture >= static_cast<int>(stageScene.textures.size()) ||
                    !host.renderer)
                    continue;
                const GlRenderer::PreviewImage image = host.renderer->previewImage(
                    stageScene.textures[static_cast<std::size_t>(command.texture)]);
                if (!image.ok || image.width <= 0 || image.height <= 0) continue;
                float u0 = command.sx / static_cast<float>(image.width);
                float v0 = command.sy / static_cast<float>(image.height);
                float u1 = (command.sx + command.sw) /
                           static_cast<float>(image.width);
                float v1 = (command.sy + command.sh) /
                           static_cast<float>(image.height);
                if (command.flipX) std::swap(u0, u1);
                if (command.flipY) std::swap(v0, v1);
                draw->AddImageQuad(
                    ImTextureRef(static_cast<ImTextureID>(image.texture)),
                    points[0], points[1], points[2], points[3],
                    ImVec2(u0, v0), ImVec2(u1, v0),
                    ImVec2(u1, v1), ImVec2(u0, v1), tint);
            }
        } else if (texture != 0) {
            const ImTextureRef ref(static_cast<ImTextureID>(texture));
            ImVec2 tl(uv0x, uv0y), tr(uv1x, uv0y);
            ImVec2 br(uv1x, uv1y), bl(uv0x, uv1y);
            if (layer.type == LayerType::Character && characterFrame.valid) {
                if (characterFrame.rotated) {
                    tl = {uv1x, uv0y}; tr = {uv1x, uv1y};
                    br = {uv0x, uv1y}; bl = {uv0x, uv0y};
                }
                if (characterFrame.flipX) { std::swap(tl, tr); std::swap(bl, br); }
                if (characterFrame.flipY) { std::swap(tl, bl); std::swap(tr, br); }
            }
            // El volteo de la CAPA se aplica encima del que traiga el frame:
            // un personaje que ya mira a la izquierda por su animacion se
            // puede voltear igual, y el resultado es el esperado -dos volteos
            // se cancelan, como en cualquier editor-.
            if (layer.flipX) { std::swap(tl, tr); std::swap(bl, br); }
            if (layer.flipY) { std::swap(tl, bl); std::swap(tr, br); }
            if (effectGlow > 0.05f) {
                // Halo aditivo alrededor de la silueta. A diferencia del blur,
                // este conserva el original nitido y suma luz por fuera.
                draw->AddCallback(blendAdd, nullptr);
                const float reach = effectGlow * fit;
                const float glowAlpha = clamp01(opacity) * std::clamp(
                    0.08f + effectGlow / 180.0f, 0.08f, 0.42f);
                std::array<float, 4> glowColor = state.color;
                glowColor[3] = 1.0f;
                const ImU32 glowTint = colorU32(glowColor, glowAlpha);
                for (int tap = 0; tap < 8; ++tap) {
                    const float angle = 6.2831853f * static_cast<float>(tap) / 8.0f;
                    const float ox = std::cos(angle) * reach;
                    const float oy = std::sin(angle) * reach;
                    draw->AddImageQuad(ref,
                        ImVec2(p0.x + ox, p0.y + oy), ImVec2(p1.x + ox, p1.y + oy),
                        ImVec2(p2.x + ox, p2.y + oy), ImVec2(p3.x + ox, p3.y + oy),
                        tl, tr, br, bl, glowTint);
                }
                draw->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
                if (blendCallback) draw->AddCallback(blendCallback, nullptr);
            }
            if (effectBlur > 0.05f) {
                // Un desenfoque es un PROMEDIO. La primera version dibujaba las
                // copias debajo y luego el original a opacidad COMPLETA encima:
                // eso no promedia nada -el original tapa las copias y la imagen
                // se queda igual de nitida-, que es exactamente lo que se veia.
                // El centro tiene que pesar lo mismo que cualquier otra muestra,
                // asi que el dibujo normal no va aparte: es una muestra mas.
                const float reach = effectBlur * fit;
                const int ringTaps = 8;
                const int total = ringTaps * 2 + 1;
                // Con mezcla alfa, N capas a alfa `a` cubren 1-(1-a)^N, no N*a.
                // Repartir opacidad/N deja el resultado muy por debajo: con 12
                // muestras salia alfa 7 de 255, o sea invisible.
                const float target = clamp01(state.color[3] * opacity);
                const float perTap = 1.0f - std::pow(
                    1.0f - target, 1.0f / static_cast<float>(total));
                std::array<float, 4> tapColor = state.color;
                tapColor[3] = 1.0f;
                const ImU32 tint = colorU32(tapColor, perTap);
                for (int tap = 0; tap < total; ++tap) {
                    float ox = 0.0f;
                    float oy = 0.0f;
                    if (tap > 0 && (effectBlurX < 0.001f || effectBlurY < 0.001f)) {
                        // Un eje apagado: las muestras en linea por el otro,
                        // repartidas de -alcance a +alcance. Es un barrido, no
                        // una estrella aplastada.
                        const float unit = static_cast<float>(tap) /
                                           static_cast<float>(total - 1) * 2.0f - 1.0f;
                        if (effectBlurX < 0.001f) oy = unit * reach * effectBlurY;
                        else ox = unit * reach * effectBlurX;
                    } else if (tap > 0) {
                        // Dos anillos y no uno: un radio unico se lee como
                        // vision doble, no como suavidad. El de fuera va medio
                        // paso girado para que las muestras no queden alineadas
                        // en radios y se noten como rayos.
                        const int ring = (tap - 1) / ringTaps;
                        const int step = (tap - 1) % ringTaps;
                        const float radius = reach * (ring == 0 ? 0.55f : 1.0f);
                        const float angle = 6.2831853f *
                            (static_cast<float>(step) + (ring == 0 ? 0.0f : 0.5f)) /
                            static_cast<float>(ringTaps);
                        ox = std::cos(angle) * radius * effectBlurX;
                        oy = std::sin(angle) * radius * effectBlurY;
                    }
                    draw->AddImageQuad(ref,
                        ImVec2(p0.x + ox, p0.y + oy), ImVec2(p1.x + ox, p1.y + oy),
                        ImVec2(p2.x + ox, p2.y + oy), ImVec2(p3.x + ox, p3.y + oy),
                        tl, tr, br, bl, tint);
                }
            } else if(layer.type==LayerType::Text && layer.textShapeEnabled) {
                shapedText=true;
                std::array<float,8> shape{};
                for(int i=0;i<8;++i) shape[i]=sampleProperty(layer,static_cast<LayerProperty>(static_cast<int>(LayerProperty::TextBend)+i),atMs);
                const float depth=std::clamp(shape[7],0.f,80.f),angle=layer.textDepthAngle*.01745329252f;
                const int slices=std::min(24,static_cast<int>(std::ceil(depth)));
                const auto point=[&](float u,float v,float d) {
                    const auto q=viz::textShapePoint(u,v,shape);
                    const ImVec2 pos=corner(q[0]*halfW*2+d*std::cos(angle)*state.scaleX*autoScale*effectScale*fit,
                        q[1]*halfH*2+d*std::sin(angle)*state.scaleY*autoScale*effectScale*fit);
                    shapeMinimum.x=std::min(shapeMinimum.x,pos.x);shapeMinimum.y=std::min(shapeMinimum.y,pos.y);shapeMaximum.x=std::max(shapeMaximum.x,pos.x);shapeMaximum.y=std::max(shapeMaximum.y,pos.y);return pos;
                };
                if(layer.textBoxSet) {
                    // Keep the existing readable plate behind the warped title.
                    const float pad=layer.textBoxPadding*fit;
                    for(int y=0;y<=6;++y) for(int x=0;x<=32;++x) point(x/32.f,y/6.f,depth);
                    draw->AddRectFilled({shapeMinimum.x-pad,shapeMinimum.y-pad},{shapeMaximum.x+pad,shapeMaximum.y+pad},colorU32(layer.textBoxColor,opacity));
                }
                for(int slice=slices;slice>=0;--slice) {
                    const float d=slices ? depth*slice/slices : 0;
                    for(int y=0;y<6;++y) for(int x=0;x<32;++x) {
                        const float u0=x/32.f,u1=(x+1)/32.f,v0=y/6.f,v1=(y+1)/6.f;
                        const ImVec2 positions[]={point(u0,v0,d),point(u1,v0,d),point(u1,v1,d),point(u0,v1,d)};
                        const ImVec2 tex[]={ImVec2(tl.x+(tr.x-tl.x)*u0,tl.y+(bl.y-tl.y)*v0),ImVec2(tl.x+(tr.x-tl.x)*u1,tl.y+(bl.y-tl.y)*v0),ImVec2(tl.x+(tr.x-tl.x)*u1,tl.y+(bl.y-tl.y)*v1),ImVec2(tl.x+(tr.x-tl.x)*u0,tl.y+(bl.y-tl.y)*v1)};
                        const auto tint=[&](float v){auto c=slice>0 ? layer.textDepthColor : state.color;
                            if(slice>0) {c[3]*=state.color[3];const float light=.65f+.35f*(1-static_cast<float>(slice)/std::max(1,slices));for(int i=0;i<3;++i)c[i]*=light;}
                            else if(layer.textGradientSet) for(int i=0;i<3;++i)c[i]=state.color[i]*(1-v)+layer.textGradientColor[i]*v;
                            return colorU32(c,opacity);};
                        draw->PushTextureID(ref);draw->PrimReserve(6,4);const ImDrawIdx base=static_cast<ImDrawIdx>(draw->_VtxCurrentIdx);
                        for(int i=0;i<4;++i)draw->PrimWriteVtx(positions[i],tex[i],tint(i<2 ? v0 : v1));
                        for(int i:{0,1,2,0,2,3})draw->PrimWriteIdx(static_cast<ImDrawIdx>(base+i));draw->PopTextureID();
                    }
                }
            } else if (layer.type == LayerType::Text &&
                       (layer.textGradientSet || layer.textBoxSet)) {
                // LA CAJA DE FONDO: el mismo cuadrilatero, agrandado el
                // margen a lo largo de sus propios ejes, para que gire y se
                // escale con el rotulo.
                if (layer.textBoxSet) {
                    const ImVec2 ax((p1.x - p0.x), (p1.y - p0.y));
                    const ImVec2 ay((p3.x - p0.x), (p3.y - p0.y));
                    const float lenX = std::max(1e-3f, std::sqrt(ax.x * ax.x + ax.y * ax.y));
                    const float lenY = std::max(1e-3f, std::sqrt(ay.x * ay.x + ay.y * ay.y));
                    const float pad = layer.textBoxPadding * fit * effectScale;
                    const ImVec2 ux(ax.x / lenX * pad, ax.y / lenX * pad);
                    const ImVec2 uy(ay.x / lenY * pad, ay.y / lenY * pad);
                    const ImVec2 b0(p0.x - ux.x - uy.x, p0.y - ux.y - uy.y);
                    const ImVec2 b1(p1.x + ux.x - uy.x, p1.y + ux.y - uy.y);
                    const ImVec2 b2(p2.x + ux.x + uy.x, p2.y + ux.y + uy.y);
                    const ImVec2 b3(p3.x - ux.x + uy.x, p3.y - ux.y + uy.y);
                    draw->AddQuadFilled(b0, b1, b2, b3,
                        colorU32(layer.textBoxColor, opacity * layer.textBoxColor[3]));
                }
                // EL DEGRADADO se hace con los colores de los vertices: arriba
                // el color de la capa -animable, como siempre- y abajo el
                // segundo. Sin degradado los cuatro son el mismo y es el quad
                // de siempre.
                const ImU32 top = colorU32(state.color, opacity);
                std::array<float, 4> bottomColor = layer.textGradientSet
                    ? layer.textGradientColor : state.color;
                if (layer.textGradientSet) bottomColor[3] *= state.color[3];
                const ImU32 bottom = colorU32(bottomColor, opacity);
                projectedImage(ref, tl, tr, br, bl, top, bottom);
            } else {
                const ImU32 tint = colorU32(state.color, opacity);
                projectedImage(ref, tl, tr, br, bl, tint, tint);
            }
        } else {
            const ImU32 placeholder = IM_COL32(48, 54, 68,
                static_cast<int>(clamp01(opacity) * 255.0f));
            const ImVec2 points[4] = {p0, p1, p2, p3};
            draw->AddConvexPolyFilled(points, 4, placeholder);
            const std::string label = layer.type == LayerType::Stage &&
                                      !stageError.empty()
                ? stageError : layer.type == LayerType::Video && !layer.videoFrameReady
                ? std::string("Preparando fotograma: ") + layer.name
                : layer.type == LayerType::Text && layer.fontSource.empty()
                    ? uiText("Choose a font from the mod") : layer.name;
            draw->AddText(ImVec2(center.x - ImGui::CalcTextSize(label.c_str()).x * 0.5f,
                                 center.y - ImGui::GetTextLineHeight() * 0.5f),
                          IM_COL32(215, 220, 232, 230), label.c_str());
        }
        // Devolver el estado al backend en cuanto la capa termina: si se
        // quedara puesto, la siguiente capa -y la propia interfaz- heredarian
        // una mezcla que nadie pidio.
        if (blendCallback)
            draw->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
        const float minimumX = std::min({p0.x, p1.x, p2.x, p3.x});
        const float minimumY = std::min({p0.y, p1.y, p2.y, p3.y});
        const float maximumX = std::max({p0.x, p1.x, p2.x, p3.x});
        const float maximumY = std::max({p0.y, p1.y, p2.y, p3.y});
        // Sin lista de impactos no hay raton al que responder: al
        // exportar se pasa nula y la composicion sale igual.
        const ImVec2 positionScreen(origin.x + (state.x + effectX) * fit,
                                    origin.y + (state.y + effectY) * fit);
        const auto projectedPosition = proj.map(positionScreen.x, positionScreen.y, 0.0f, 0.0f);
        if (hits) hits->push_back({index, shapedText ? shapeMinimum : ImVec2(minimumX,minimumY),
                                   shapedText ? shapeMaximum : ImVec2(maximumX,maximumY),
                                   ImVec2(projectedPosition[0], projectedPosition[1])});
        if (selection && index == m_selected) {
            selection->valid = true;
            const auto projectedCentre = proj.map(center.x, center.y, 0.0f, 0.0f);
            selection->center = ImVec2(projectedCentre[0], projectedCentre[1]);
            selection->scale3D = proj.scaleAt(center.x, center.y);
            selection->corners[0] = p0;
            selection->corners[1] = p1;
            selection->corners[2] = p2;
            selection->corners[3] = p3;
            selection->sides[0] = corner(0.0f, -halfH);
            selection->sides[1] = corner(halfW, 0.0f);
            selection->sides[2] = corner(0.0f, halfH);
            selection->sides[3] = corner(-halfW, 0.0f);
            selection->radians = radians;
            selection->unitW = std::max(0.001f,
                width * autoScale * effectScale * fit);
            selection->unitH = std::max(0.001f,
                height * autoScale * effectScale * fit);
            selection->scaleX = state.scaleX;
            selection->scaleY = state.scaleY;
            // La POSICION, que en un personaje no coincide con el centro de la
            // caja: el frame lleva su desplazamiento y ese desplazamiento crece
            // con la escala. Guardarla permite estirar sujetando el lado
            // contrario y devolver la posicion que deja el otro extremo quieto.
            selection->position = ImVec2(projectedPosition[0], projectedPosition[1]);
            // El tirador de giro va por encima del borde superior, separado,
            // para que no compita con las esquinas al apuntar.
            const float reach = halfH + 26.0f;
            selection->rotateHandle = corner(0.0f, -reach);
        }
    }

    if(m_renderParent>=0 || m_phasePreviewRendering) return;
    if(m_orderedEffects) appendOrderedEffects(host,draw,origin,fit,atMs,m_masterEffects,-1,
        ImVec2(m_canvasWidth*.5f,m_canvasHeight*.5f),outputWidth,outputHeight,hits,selection);
    else drawEffectGenerators(host,draw,origin,fit,atMs,m_masterEffects.data(),m_masterEffects.size());
}

void VisualizerEditor::drawEffectGenerators(VisualizerHost& host,ImDrawList* draw,
        const ImVec2& origin,float fit,float atMs,const Effect* effects,size_t count) {
    const ImVec2 canvasEnd(origin.x + static_cast<float>(m_canvasWidth) * fit,
                           origin.y + static_cast<float>(m_canvasHeight) * fit);
    const ImVec2 canvasCenter((origin.x + canvasEnd.x) * 0.5f,
                              (origin.y + canvasEnd.y) * 0.5f);
    const float canvasDiagonal = std::sqrt(
        static_cast<float>(m_canvasWidth * m_canvasWidth +
                           m_canvasHeight * m_canvasHeight)) * fit;
    for (size_t i=0;i<count;++i) {
        const Effect& effect=effects[i];
        if (!previewAllowsEffect(effect) || !effect.enabled || atMs < effect.startMs || atMs >= effect.endMs)
            continue;
        if (effect.type != EffectType::BeatFlash &&
            effect.type != EffectType::Ripple &&
            effect.type != EffectType::BeatParticles) continue;
        if(effect.type==EffectType::BeatParticles && effect.particleEngine) {drawParticlesV2(host,draw,origin,fit,atMs,effect);continue;}
        const auto effectColour=effectColorAt(effect,atMs);
        // UN DESTELLO usa la envolvente del ritmo como FORMA: es un golpe de
        // luz y se apaga con ella. Un anillo y un puñado de particulas NO: son
        // un estallido que NACE en el compas y VIVE su ciclo, y su vida ya la
        // cuenta `progress` mas abajo.
        //
        // Pasarlos por la envolvente ademas los apagaba DOS VECES, y con la
        // MISMA FASE que los mueve: brillaban solo mientras seguian amontonados
        // en el centro y para cuando habian viajado algo ya no se veian. Es la
        // razon de que las particulas parecieran no dibujarse.
        const bool burst = effect.type != EffectType::BeatFlash;
        float amount = burst
            ? evaluateEffectAmount(effect, atMs) *
                  effectAudioDrive(host, effect, atMs)*refinedClipGain(effect,atMs)
            : drivenEffectAmount(host, effect, atMs);
        if (amount <= 0.0001f) continue;
        double cyclePosition = effect.beatSync
            ? (sourceBeatAtMs(atMs) + effect.phaseBeats) /
                std::max(0.0625f, effect.beatsPerCycle)
            : atMs * 0.001 * std::max(0.01f,
                evaluateEffectProperty(effect, EffectProperty::Speed, atMs));
        long long cycleIndex = static_cast<long long>(std::floor(cyclePosition));
        if (burst && (effect.patternId >= 0 || effect.triggerLaneId>=0)) {
            auto hit=m_patterns.latest(effect.patternId,atMs,effect.patternLane);
            if(effect.patternId<0) if(const auto* lane=triggerLaneById(effect.triggerLaneId)) {const float last=lastTriggerAt(*lane,atMs);hit.valid=last>=0;hit.atMs=last;hit.velocity=1;hit.eventId=static_cast<int>(last);}
            if (!hit.valid) continue;
            cyclePosition=(atMs-hit.atMs)/std::max(1.0f,evaluateEffectProperty(effect,EffectProperty::Attack,atMs)+evaluateEffectProperty(effect,EffectProperty::Decay,atMs));
            if (cyclePosition>=1) continue;
            cycleIndex=hit.eventId; amount*=hit.velocity;
        } else cyclePosition -= std::floor(cyclePosition);
        const float progress = static_cast<float>(cyclePosition);
        if (effect.type == EffectType::BeatFlash) {
            if(effect.refined) {
                const ImVec2 centre(canvasCenter.x+evaluateEffectProperty(effect,paramProperty(10),atMs)*fit,canvasCenter.y+evaluateEffectProperty(effect,paramProperty(11),atMs)*fit);
                const float radius=canvasDiagonal*.5f*evaluateEffectProperty(effect,paramProperty(9),atMs);
                for(int ring=20;ring>=1;--ring) draw->AddCircleFilled(centre,radius*ring/20,colorU32(effectColour,clamp01(amount)*effectColour[3]/12),64);
                continue;
            }
            draw->AddRectFilled(origin, canvasEnd,
                colorU32(effectColour, clamp01(amount) * effectColour[3]));
            continue;
        }
        if (effect.type == EffectType::Ripple) {
            const float width = std::max(1.0f, evaluateEffectProperty(
                effect, EffectProperty::ParameterA, atMs) * fit);
            const float radius = canvasDiagonal * (0.04f + progress * (effect.refined ? evaluateEffectProperty(effect,paramProperty(10),atMs) : .55f));
            // Se apaga hacia el final, no desde el principio: un anillo que
            // empieza a desvanecerse en cuanto nace no llega a leerse.
            const float alpha = clamp01(amount) *
                                clamp01((1.0f - progress) * 1.8f);
            // El radio por eje, cada uno con su rombo: 1/1 redondos, 1/0.5
            // elipses tumbadas.
            float radiusX = 1.0f, radiusY = 1.0f;
            effectPair(effect, EffectProperty::ParameterB, paramProperty(2), atMs,
                       radiusX, radiusY);
            const ImVec2 radii(radius * std::max(0.05f, radiusX),
                               radius * std::max(0.05f, radiusY));
            // De donde salen: el centro del lienzo mas su desplazamiento.
            const ImVec2 ringCenter(
                canvasCenter.x + evaluateEffectProperty(effect, paramProperty(3), atMs) * fit,
                canvasCenter.y + evaluateEffectProperty(effect, paramProperty(4), atMs) * fit);
            if(effect.refined) {
                const int rings=std::clamp(static_cast<int>(evaluateEffectProperty(effect,paramProperty(9),atMs)),1,6);
                const float halo=std::clamp(evaluateEffectProperty(effect,paramProperty(11),atMs),0.f,1.f);
                for(int n=0;n<rings;++n) {const float ratio=std::pow(.72f,static_cast<float>(n)),fade=std::pow(.6f,static_cast<float>(n));const ImVec2 size(radii.x*ratio,radii.y*ratio);
                    draw->AddEllipse(ringCenter,size,colorU32(effectColour,alpha*fade*.12f*halo),0,96,width*3);
                    draw->AddEllipse(ringCenter,size,colorU32(effectColour,alpha*fade),0,96,width);}
                continue;
            }
            draw->AddEllipse(ringCenter, radii,
                colorU32(effectColour, alpha * effectColour[3]), 0.0f, 96, width);
            draw->AddEllipse(ringCenter, ImVec2(radii.x * 0.72f, radii.y * 0.72f),
                colorU32(effectColour, alpha * 0.32f * effectColour[3]),
                0.0f, 96, std::max(1.0f, width * 0.55f));
            continue;
        }

        const int count = std::clamp(static_cast<int>(std::round(
            evaluateEffectProperty(effect, EffectProperty::ParameterA, atMs))),
            4, 128);
        const float travel = std::max(0.1f, evaluateEffectProperty(
            effect, EffectProperty::ParameterB, atMs));
        const float grain = std::max(0.05f, evaluateEffectProperty(
            effect, paramProperty(2), atMs));
        const float spread = std::clamp(evaluateEffectProperty(
            effect, paramProperty(3), atMs), 10.0f, 360.0f) * 0.01745329252f;
        const float drift = std::clamp(evaluateEffectProperty(
            effect, paramProperty(4), atMs), -1.5f, 1.5f);
        const float fade = std::max(0.2f, evaluateEffectProperty(
            effect, paramProperty(5), atMs));
        // `fade` decide cuanto vive. Alto = se apaga al final; bajo = se va
        // enseguida. Antes era 2.4 fijo y no habia forma de tocarlo.
        const float alpha = clamp01(amount) *
                            clamp01((1.0f - progress) * (0.6f + fade));
        const auto noise = [](unsigned int value) {
            value ^= value >> 16; value *= 0x7feb352du;
            value ^= value >> 15; value *= 0x846ca68bu;
            value ^= value >> 16;
            return static_cast<float>(value & 0xffffu) / 65535.0f;
        };
        for (int particle = 0; particle < count; ++particle) {
            const unsigned int seed = static_cast<unsigned int>(
                effect.id * 2654435761u + particle * 2246822519u +
                static_cast<unsigned int>(cycleIndex) * 3266489917u);
            // El cono se abre HACIA ARRIBA desde el centro. Con 360 vuelve a
            // ser un circulo entero, que es como estaba; con 150 sale un
            // abanico, y con 30 un chorro.
            const float angle = -1.5707963f +
                (noise(seed) - 0.5f) * spread+(effect.refined ? evaluateEffectProperty(effect,paramProperty(9),atMs)*.01745329252f : 0);
            // Arranca rapido y frena, como algo lanzado. Pero el recorrido
            // sale de `travel` y por defecto es la mitad que antes: la mezcla
            // de salida rapida Y recorrido largo era lo que se leia como
            // violento.
            const float eased = 1.0f - (1.0f - progress) * (1.0f - progress);
            const float distance = canvasDiagonal * (0.02f +
                (0.10f + 0.26f * noise(seed + 17u)) * travel * eased);
            // La deriva es vertical y crece con el cuadrado del avance: al
            // principio no se nota y al final curva el recorrido. Recto es lo
            // que parece una esquirla; curvo, algo que flota.
            const float pull = drift * canvasDiagonal * 0.10f *
                               progress * progress;
            const ImVec2 center(canvasCenter.x + std::cos(angle) * distance+(effect.refined ? evaluateEffectProperty(effect,paramProperty(10),atMs)*fit : 0),
                                canvasCenter.y + std::sin(angle) * distance + pull+(effect.refined ? evaluateEffectProperty(effect,paramProperty(11),atMs)*fit : 0));
            // El tamano tampoco se va desde el primer fotograma: encoge en el
            // tramo final, cuando ya ha recorrido su camino.
            const float radius = std::max(1.0f,
                (2.5f + 5.5f * noise(seed + 31u)) * grain * fit *
                clamp01((1.0f - progress) * 2.0f));
            draw->AddCircleFilled(center, radius,
                colorU32(effectColour, alpha * effectColour[3]), 12);
        }
    }
}
void VisualizerEditor::drawCanvas(VisualizerHost& host) {
    captureKeyboardArea(viz::VisualKeyArea::Canvas);
    drawPreviewTools(host.renderer);
    const ImVec2 available = ImGui::GetContentRegionAvail();
    const ImVec2 canvasSize(std::max(160.0f, available.x),
                            std::max(120.0f, available.y));
    const ImVec2 panelAt = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##visualizer-canvas", canvasSize,
                           ImGuiButtonFlags_MouseButtonLeft |
                           ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered = ImGui::IsItemHovered();
    const bool canvasPointerActive=ImGui::IsItemActive();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(panelAt, ImVec2(panelAt.x + canvasSize.x, panelAt.y + canvasSize.y),
                        IM_COL32(14, 16, 22, 255));

    const float baseFit = std::max(0.01f, std::min(
        (canvasSize.x - 20.0f) / static_cast<float>(m_canvasWidth),
        (canvasSize.y - 20.0f) / static_cast<float>(m_canvasHeight)));
    const float fit = baseFit * std::clamp(m_canvasZoom, 0.1f, 12.0f);
    const ImVec2 origin(panelAt.x + (canvasSize.x - m_canvasWidth * fit) * 0.5f +
                            m_canvasPan[0] * fit,
                        panelAt.y + (canvasSize.y - m_canvasHeight * fit) * 0.5f +
                            m_canvasPan[1] * fit);
    const ImVec2 frameEnd(origin.x + m_canvasWidth * fit,
                          origin.y + m_canvasHeight * fit);
    // Rueda para acercar, con Ctrl o sin el: sobre un lienzo la rueda no tiene
    // otro trabajo que hacer. Amplia SOBRE el cursor, que es lo que evita
    // perder de vista lo que estabas mirando.
    if (hovered && ImGui::GetIO().MouseWheel != 0.0f) {
        // La rueda es del lienzo: se reclama para que ImGui no la reenvie
        // ademas al scroll del panel, que movia la ventana entera mientras se
        // ampliaba.
        ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const float before = m_canvasZoom;
        m_canvasZoom = std::clamp(
            m_canvasZoom * (1.0f + ImGui::GetIO().MouseWheel * 0.14f), 0.1f, 12.0f);
        if (m_canvasZoom != before) {
            // El punto del lienzo bajo el cursor tiene que quedarse quieto.
            const float pointX = (mouse.x - origin.x) / fit;
            const float pointY = (mouse.y - origin.y) / fit;
            const float after = baseFit * m_canvasZoom;
            const ImVec2 centered(
                panelAt.x + (canvasSize.x - m_canvasWidth * after) * 0.5f,
                panelAt.y + (canvasSize.y - m_canvasHeight * after) * 0.5f);
            m_canvasPan[0] = (mouse.x - centered.x - pointX * after) / after;
            m_canvasPan[1] = (mouse.y - centered.y - pointY * after) / after;
        }
    }
    // Rueda del medio para desplazar. Es el gesto de cualquier lienzo, y deja
    // el boton izquierdo libre para lo que ya hace: seleccionar y mover.
    if (hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f)) {
        m_canvasPan[0] += ImGui::GetIO().MouseDelta.x / fit;
        m_canvasPan[1] += ImGui::GetIO().MouseDelta.y / fit;
    }
    // Con fondo no opaco, un tablero de ajedrez detras. Sin el no hay forma de
    // distinguir «fondo transparente» de «fondo del color del panel», y se
    // exporta creyendo una cosa y sale la otra.
    if (m_background[3] < 0.999f) {
        const float square = 12.0f;
        for (float y = origin.y; y < frameEnd.y; y += square)
            for (float x = origin.x; x < frameEnd.x; x += square) {
                const bool dark = (static_cast<int>((x - origin.x) / square) +
                                   static_cast<int>((y - origin.y) / square)) % 2 == 0;
                draw->AddRectFilled(ImVec2(x, y),
                    ImVec2(std::min(x + square, frameEnd.x),
                           std::min(y + square, frameEnd.y)),
                    dark ? IM_COL32(58, 58, 62, 255) : IM_COL32(78, 78, 84, 255));
            }
    }
    draw->AddRectFilled(origin, frameEnd, colorU32(m_background));
    draw->AddRect(origin, frameEnd, IM_COL32(132, 142, 164, 255), 0.0f, 0, 1.5f);
    draw->PushClipRect(origin, frameEnd, true);

    // Destino del arrastre. Se comprueba aqui, ya con `origin` y `fit`
    // calculados, porque hace falta convertir el punto del raton a
    // coordenadas del lienzo. Los dibujos intermedios no crean items, asi que
    // el destino sigue siendo el boton invisible de arriba.
    const auto canvasPoint = [&](const ImVec2& screen) {
        return ImVec2(std::clamp((screen.x - origin.x) / fit, 0.0f,
                                 static_cast<float>(m_canvasWidth)),
                      std::clamp((screen.y - origin.y) / fit, 0.0f,
                                 static_cast<float>(m_canvasHeight)));
    };
    if (ImGui::BeginDragDropTarget()) {
        if(acceptMediaDrop(host.positionMs ? static_cast<float>(host.positionMs()) : m_playheadMs) &&
            host.playing && host.playing() && host.togglePlay) host.togglePlay();
        if (const ImGuiPayload* dropped =
                ImGui::AcceptDragDropPayload(kAssetPayload)) {
            const int assetIndex = *static_cast<const int*>(dropped->Data);
            if (assetIndex >= 0 &&
                assetIndex < static_cast<int>(m_modAssets.size())) {
                const ImVec2 where = canvasPoint(ImGui::GetIO().MousePos);
                dropModAsset(host, m_modAssets[static_cast<std::size_t>(assetIndex)],
                             where.x, where.y, -1);
            }
        }
        ImGui::EndDragDropTarget();
    }

    const float atMs = static_cast<float>(host.positionMs ? host.positionMs() : 0.0);
    // El cabezal se consulta desde sitios que no reciben el host -el menu
    // contextual, por ejemplo-, asi que se anota una vez por frame.
    m_playheadMs = atMs;

    std::vector<CanvasHit> hits;
    // Los tiradores tienen que resolver la escala en las MISMAS unidades en que
    // se dibujo el cuadro; si no, arrastrar una esquina da un numero que no
    // corresponde con lo que ves. `unitW` son los pixeles de pantalla que
    // ocupa una unidad de escala en X.
    CanvasSelection selection;
    composeMonitorPreview(host, draw, origin, fit, atMs, &hits, &selection);
    m_compositionBounds.clear();m_canvasParentTransforms.clear(); m_compositionAtMs=atMs;
    const auto viewTransform=masterTransform(host,atMs);
    m_compositionScale=m_orderedEffects ? 1 : viewTransform.scale; m_compositionRotation=m_orderedEffects ? 0 : viewTransform.rotation;
    for(const auto& hit:hits) if(hit.index>=0 && hit.index<static_cast<int>(m_layers.size())) {
        m_canvasParentTransforms[m_layers[hit.index].id]=hit.parentTransform;
        m_compositionBounds.push_back({m_layers[hit.index].id,
            (hit.minimum.x-origin.x)/fit,(hit.minimum.y-origin.y)/fit,
            (hit.maximum.x-origin.x)/fit,(hit.maximum.y-origin.y)/fit,
            (hit.pivot.x-origin.x)/fit,(hit.pivot.y-origin.y)/fit});
    }
    // Here rather than the parent window: the detached monitor has its own focus.
    const auto& canvasIO=ImGui::GetIO();
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
        viz::visualArrowAction(m_keyboardArea,true,canvasIO.KeyAlt,
            canvasIO.WantTextInput || ImGui::IsAnyItemActive() || canvasIO.KeyCtrl)==viz::VisualArrowAction::Nudge) {
        const float step=canvasIO.KeyShift ? 10.0f : 1.0f;
        const float dx=(ImGui::IsKeyPressed(ImGuiKey_RightArrow,true) ? step : 0)-
            (ImGui::IsKeyPressed(ImGuiKey_LeftArrow,true) ? step : 0);
        const float dy=(ImGui::IsKeyPressed(ImGuiKey_DownArrow,true) ? step : 0)-
            (ImGui::IsKeyPressed(ImGuiKey_UpArrow,true) ? step : 0);
        if(dx!=0 || dy!=0) nudgeCanvasSelection(dx,dy,atMs);
    }
    queueEffectPreviewCapture(host,draw,origin,fit);
    // Las guias pertenecen al editor, no al video. Se dibujan despues del
    // postproceso para que un blur, grano o grade Master no vuelva borrosos los
    // tiradores que el usuario tiene que acertar con el raton.
    // Fantasma del activo que traes: ver DONDE va a caer antes de soltar es la
    // diferencia entre colocar y adivinar. Se dibuja dentro del recorte del
    // encuadre, para que se vea exactamente lo que entrara en el video.
    const ImGuiPayload* carrying = ImGui::GetDragDropPayload();
    if (hovered && carrying && carrying->IsDataType(kAssetPayload) &&
        carrying->Data) {
        const int assetIndex = *static_cast<const int*>(carrying->Data);
        if (assetIndex >= 0 && assetIndex < static_cast<int>(m_modAssets.size())) {
            const VisualizerAsset& asset =
                m_modAssets[static_cast<std::size_t>(assetIndex)];
            unsigned int ghost = 0;
            float ghostWidth = 0.0f;
            float ghostHeight = 0.0f;
            std::string ghostSource = asset.source;
            float g0x = asset.uv0x, g0y = asset.uv0y;
            float g1x = asset.uv1x, g1y = asset.uv1y;
            if (asset.kind == VisualizerAssetKind::Character && host.characterFrame) {
                const std::string animation = asset.animations.empty()
                    ? std::string("idle") : asset.animations.front().name;
                const VisualizerFrame frame =
                    host.characterFrame(asset.id, animation, 0);
                if (frame.valid) {
                    ghostSource = frame.source;
                    g0x = frame.uv0x; g0y = frame.uv0y;
                    g1x = frame.uv1x; g1y = frame.uv1y;
                    ghostWidth = frame.width;
                    ghostHeight = frame.height;
                }
            }
            if (!ghostSource.empty() && host.renderer) {
                const GlRenderer::PreviewImage image =
                    host.renderer->previewImage(ghostSource);
                if (image.ok) {
                    ghost = image.texture;
                    if (ghostWidth <= 0.0f) {
                        ghostWidth = static_cast<float>(image.width) *
                                     std::abs(g1x - g0x);
                        ghostHeight = static_cast<float>(image.height) *
                                      std::abs(g1y - g0y);
                    }
                }
            }
            const ImVec2 at = ImGui::GetIO().MousePos;
            if (ghost != 0 && ghostWidth > 0.0f && ghostHeight > 0.0f) {
                const float half = 0.5f * fit;
                draw->AddImage(ImTextureRef(static_cast<ImTextureID>(ghost)),
                               ImVec2(at.x - ghostWidth * half,
                                      at.y - ghostHeight * half),
                               ImVec2(at.x + ghostWidth * half,
                                      at.y + ghostHeight * half),
                               ImVec2(g0x, g0y), ImVec2(g1x, g1y),
                               IM_COL32(255, 255, 255, 150));
            }
            // La cruz marca el punto exacto en el que caera el centro, que es
            // lo que la silueta translucida no puede decir por si sola.
            draw->AddLine(ImVec2(at.x - 9.0f, at.y), ImVec2(at.x + 9.0f, at.y),
                          IM_COL32(255, 196, 74, 230), 1.5f);
            draw->AddLine(ImVec2(at.x, at.y - 9.0f), ImVec2(at.x, at.y + 9.0f),
                          IM_COL32(255, 196, 74, 230), 1.5f);
        }
    }
    draw->PopClipRect();

    // El cuadro de seleccion se dibuja FUERA del recorte del encuadre.
    //
    // Antes iba dentro, y una capa colocada fuera de cuadro -que es lo normal
    // mientras se prepara una entrada- perdia el cuadro y los tiradores: se
    // podian seguir agarrando, porque eso se prueba aqui abajo, pero a ciegas.
    // El cuadro es del EDITOR, no del video: pertenece al panel entero.
    if (selection.valid) {
        draw->AddPolyline(selection.corners, 4,
                          IM_COL32(255, 196, 74, 255),
                          ImDrawFlags_Closed, 2.0f);
        const ImVec2 top((selection.corners[0].x + selection.corners[1].x) * 0.5f,
                         (selection.corners[0].y + selection.corners[1].y) * 0.5f);
        draw->AddLine(top, selection.rotateHandle,
                      IM_COL32(255, 196, 74, 150), 1.0f);
        draw->AddCircleFilled(selection.rotateHandle, 4.5f,
                              IM_COL32(255, 196, 74, 255));
        for (const ImVec2& handle : selection.corners)
            draw->AddRectFilled(ImVec2(handle.x - 4.0f, handle.y - 4.0f),
                                ImVec2(handle.x + 4.0f, handle.y + 4.0f),
                                IM_COL32(255, 196, 74, 255));
        // Los de lado, mas pequenos: estiran UN eje. Se ven distintos porque
        // hacen algo distinto.
        for (const ImVec2& handle : selection.sides)
            draw->AddRectFilled(ImVec2(handle.x - 3.0f, handle.y - 3.0f),
                                ImVec2(handle.x + 3.0f, handle.y + 3.0f),
                                IM_COL32(255, 214, 130, 235));
        // Y si tampoco cabe en el panel, una flecha en el borde que apunta
        // hacia donde se fue, con su distancia. Sin esto, alejar una capa de
        // mas la pierde: no queda nada en pantalla a lo que volver.
        const ImVec2 panelEnd(panelAt.x + canvasSize.x, panelAt.y + canvasSize.y);
        if (selection.center.x < panelAt.x || selection.center.x > panelEnd.x ||
            selection.center.y < panelAt.y || selection.center.y > panelEnd.y) {
            const ImVec2 edge(
                std::clamp(selection.center.x, panelAt.x + 14.0f, panelEnd.x - 14.0f),
                std::clamp(selection.center.y, panelAt.y + 14.0f, panelEnd.y - 14.0f));
            const float dx = selection.center.x - edge.x;
            const float dy = selection.center.y - edge.y;
            const float length = std::max(0.001f, std::sqrt(dx * dx + dy * dy));
            const float ux = dx / length, uy = dy / length;
            const ImVec2 tip(edge.x + ux * 9.0f, edge.y + uy * 9.0f);
            const ImVec2 wing[3] = {
                tip,
                ImVec2(edge.x - uy * 6.0f, edge.y + ux * 6.0f),
                ImVec2(edge.x + uy * 6.0f, edge.y - ux * 6.0f)};
            draw->AddTriangleFilled(wing[0], wing[1], wing[2],
                                    IM_COL32(255, 196, 74, 235));
            char away[32];
            std::snprintf(away, sizeof away, "%.0f px", length / std::max(0.01f, fit));
            draw->AddText(ImVec2(edge.x + 10.0f, edge.y - 6.0f),
                          IM_COL32(255, 196, 74, 200), away);
        }
    }

    // Los tiradores se prueban ANTES que la seleccion: si no, coger la esquina
    // de la capa de arriba seleccionaria la de abajo que hay debajo del raton.
    if (selection.valid && hovered) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const float grip = 8.0f;
        const auto closeTo = [&](const ImVec2& point) {
            return std::abs(mouse.x - point.x) <= grip &&
                   std::abs(mouse.y - point.y) <= grip;
        };
        CanvasGrab over = CanvasGrab::None;
        for (int corner = 0; corner < 4; ++corner)
            if (closeTo(selection.corners[corner])) {
                over = static_cast<CanvasGrab>(
                    static_cast<int>(CanvasGrab::ScaleTL) + corner);
                break;
            }
        // Los lados se prueban DESPUES: en una caja pequena el tirador de lado
        // cae cerca de dos esquinas, y la esquina es el gesto mas comun.
        if (over == CanvasGrab::None)
            for (int side = 0; side < 4; ++side)
                if (closeTo(selection.sides[side])) {
                    over = static_cast<CanvasGrab>(
                        static_cast<int>(CanvasGrab::ScaleT) + side);
                    break;
                }
        if (over == CanvasGrab::None && closeTo(selection.rotateHandle))
            over = CanvasGrab::Rotate;
        if (over != CanvasGrab::None) {
            // El cursor dice que hace cada tirador antes de tocarlo.
            ImGuiMouseCursor shape = ImGuiMouseCursor_ResizeNWSE;
            if (over == CanvasGrab::Rotate) shape = ImGuiMouseCursor_Hand;
            else if (over == CanvasGrab::ScaleTR || over == CanvasGrab::ScaleBL)
                shape = ImGuiMouseCursor_ResizeNESW;
            else if (over == CanvasGrab::ScaleT || over == CanvasGrab::ScaleB)
                shape = ImGuiMouseCursor_ResizeNS;
            else if (over == CanvasGrab::ScaleL || over == CanvasGrab::ScaleR)
                shape = ImGuiMouseCursor_ResizeEW;
            ImGui::SetMouseCursor(shape);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) m_canvasGrab = over;
        }
    }
    const auto editSelection=localCanvasSelection(selection);
    if (m_canvasGrab != CanvasGrab::None) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            m_canvasGrab = CanvasGrab::None;
        } else if (editSelection.valid && m_selected >= 0 &&
                   m_selected < static_cast<int>(m_layers.size())) {
            Layer& layer = m_layers[static_cast<std::size_t>(m_selected)];
            if (!layerEditingLocked(layer.id)) {
                const ImGuiIO& io = ImGui::GetIO();
                const auto localMouse=selection.parentTransform.inverse()->point(io.MousePos.x,io.MousePos.y);
                const float dx = localMouse[0] - editSelection.center.x;
                const float dy = localMouse[1] - editSelection.center.y;
                if (m_canvasGrab == CanvasGrab::Rotate) {
                    float degrees = std::atan2(dy, dx) * 57.2957795f + 90.0f;
                    // El iman del lienzo tambien vale para el giro: 15 grados
                    // son los angulos que se buscan a proposito.
                    if (m_canvasSnap && !io.KeyAlt)
                        degrees = std::round(degrees / 15.0f) * 15.0f;
                    applyPropertyEdit(layer, LayerProperty::Rotation, degrees, atMs);
                } else {
                    // Estirar sujetando el lado CONTRARIO, que es como se
                    // estira en cualquier editor: antes se escalaba respecto al
                    // centro, asi que agarrar una esquina movia las cuatro y no
                    // habia forma de dejar un borde donde estaba.
                    //
                    // Y cada tirador dice QUE EJES toca: una esquina los dos,
                    // un lado solo el suyo. Sin los tiradores de lado, apagar
                    // la escala proporcional no cambiaba nada visible -una
                    // esquina arrastra los dos ejes a la vez- y por eso parecia
                    // que el interruptor no hacia nada.
                    const int grab = static_cast<int>(m_canvasGrab);
                    const int corner = grab - static_cast<int>(CanvasGrab::ScaleTL);
                    const int side = grab - static_cast<int>(CanvasGrab::ScaleT);
                    // Signo de cada eje: +1 el borde de la derecha/abajo, -1 el
                    // de la izquierda/arriba, 0 el eje que ese tirador no toca.
                    float ex = 0.0f, ey = 0.0f;
                    if (corner >= 0 && corner < 4) {
                        ex = (corner == 1 || corner == 2) ? 1.0f : -1.0f;
                        ey = (corner == 2 || corner == 3) ? 1.0f : -1.0f;
                    } else if (side >= 0 && side < 4) {
                        if (side == 0) ey = -1.0f;
                        else if (side == 1) ex = 1.0f;
                        else if (side == 2) ey = 1.0f;
                        else ex = -1.0f;
                    }

                    const float cosine = std::cos(-editSelection.radians);
                    const float sine = std::sin(-editSelection.radians);
                    const float localX = dx * cosine - dy * sine;
                    const float localY = dx * sine + dy * cosine;
                    const float halfW = editSelection.unitW * editSelection.scaleX * 0.5f;
                    const float halfH = editSelection.unitH * editSelection.scaleY * 0.5f;
                    // El ancla es el borde de enfrente; la nueva media medida
                    // es la mitad de lo que hay del ancla al raton.
                    float newHalfW = halfW;
                    float newHalfH = halfH;
                    if (ex != 0.0f) newHalfW = std::abs(localX + ex * halfW) * 0.5f;
                    if (ey != 0.0f) newHalfH = std::abs(localY + ey * halfH) * 0.5f;
                    float sx = newHalfW * 2.0f / editSelection.unitW;
                    float sy = newHalfH * 2.0f / editSelection.unitH;
                    // Con la escala enlazada -o con Shift- los dos ejes valen
                    // lo mismo: manda el que se esta arrastrando, y en una
                    // esquina el mayor de los dos.
                    if (layer.scaleLinked || io.KeyShift) {
                        const float uniform = ex != 0.0f && ey != 0.0f
                            ? std::max(sx, sy) : (ex != 0.0f ? sx : sy);
                        sx = uniform;
                        sy = uniform;
                        newHalfW = sx * editSelection.unitW * 0.5f;
                        newHalfH = sy * editSelection.unitH * 0.5f;
                    }
                    sx = std::clamp(sx, 0.01f, 40.0f);
                    sy = std::clamp(sy, 0.01f, 40.0f);
                    newHalfW = sx * editSelection.unitW * 0.5f;
                    newHalfH = sy * editSelection.unitH * 0.5f;

                    // Mantener el ancla quieta mueve el centro, y con el la
                    // posicion. En un personaje la posicion NO es el centro
                    // -el frame lleva su desplazamiento, que crece con la
                    // escala-, asi que se recalcula con la escala nueva.
                    const float forwardCos = std::cos(editSelection.radians);
                    const float forwardSin = std::sin(editSelection.radians);
                    const float growX = ex * (newHalfW - halfW);
                    const float growY = ey * (newHalfH - halfH);
                    const float centerX = editSelection.center.x +
                        growX * forwardCos - growY * forwardSin;
                    const float centerY = editSelection.center.y +
                        growX * forwardSin + growY * forwardCos;
                    const float offX = editSelection.center.x - editSelection.position.x;
                    const float offY = editSelection.center.y - editSelection.position.y;
                    const float offLocalX = offX * cosine - offY * sine;
                    const float offLocalY = offX * sine + offY * cosine;
                    const float ratioX = editSelection.scaleX != 0.0f
                        ? sx / editSelection.scaleX : 1.0f;
                    const float ratioY = editSelection.scaleY != 0.0f
                        ? sy / editSelection.scaleY : 1.0f;
                    const float newOffLocalX = offLocalX * ratioX;
                    const float newOffLocalY = offLocalY * ratioY;
                    const float newOffX =
                        newOffLocalX * forwardCos - newOffLocalY * forwardSin;
                    const float newOffY =
                        newOffLocalX * forwardSin + newOffLocalY * forwardCos;
                    const float positionX = centerX - newOffX;
                    const float positionY = centerY - newOffY;

                    applyPropertyEdit(layer, LayerProperty::ScaleX, sx, atMs);
                    applyPropertyEdit(layer, LayerProperty::ScaleY, sy, atMs);
                    if (fit > 0.0f) {
                        applyPropertyEdit(layer, LayerProperty::X,
                            sampleProperty(layer, LayerProperty::X, atMs) +
                                (positionX - editSelection.position.x) / fit, atMs);
                        applyPropertyEdit(layer, LayerProperty::Y,
                            sampleProperty(layer, LayerProperty::Y, atMs) +
                                (positionY - editSelection.position.y) / fit, atMs);
                    }
                    // Decir cuanto mide mientras se estira: es lo que se mira
                    // al cuadrar un personaje contra el encuadre.
                    ImGui::SetTooltip("%.3f x %.3f", sx, sy);
                }
            }
        }
    }
    // Click derecho en el lienzo. Primero elige la capa que hay DEBAJO del
    // cursor y despues abre su menu: sin lo primero, el menu hablaria de la
    // capa que quedo seleccionada antes y no de la que estas senalando, que es
    // el error mas facil de cometer con un menu contextual.
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const int picked=pickCanvasLayer(hits,mouse,ImGui::GetIO().KeyAlt);
        if(picked>=0 && isMultiSelected(picked)) m_selected=picked;
        else selectLayer(picked);
        ImGui::OpenPopup("##canvas-context");
    }
    anchorNextPopup();
    if (ImGui::BeginPopup("##canvas-context")) {
        if (m_selected >= 0 && m_selected < static_cast<int>(m_layers.size())) {
            ImGui::TextDisabled("%s",
                m_layers[static_cast<std::size_t>(m_selected)].name.c_str());
            ImGui::Separator();
            drawLayerContextMenu(m_selected);
            ImGui::Separator();
        }
        // Sobre el vacio el menu sigue sirviendo para algo: es donde uno mira
        // cuando quiere anadir y no sabe por donde.
        if (ImGui::BeginMenu(uiText("Add here"))) {
            if (ImGui::MenuItem(uiText("Text"))) addText();
            if (ImGui::BeginMenu(uiText("Audio visualizer"))) {
                if (ImGui::MenuItem(uiText("Custom / basic spectrum"))) addSpectrum(0);
                if (ImGui::MenuItem(uiText("CRT oscilloscope"))) addOscilloscope();
                if (ImGui::MenuItem(uiText("Gradient background"))) addGradient();
                if (ImGui::MenuItem(uiText("Orbit pulse ring"))) addSpectrum(1);
                if (ImGui::MenuItem(uiText("Neon arc"))) addSpectrum(2);
                if (ImGui::MenuItem(uiText("Mirror ribbon"))) addSpectrum(3);
                if (ImGui::MenuItem(uiText("Double wave"))) addSpectrum(4);
                ImGui::EndMenu();
            }
            if (ImGui::MenuItem(uiText("Note Field"))) addNoteField();
            if (ImGui::MenuItem(uiText("Gameplay source"))) addGameplay();
            if (ImGui::MenuItem(uiText("Image...")) && host.requestImageImport)
                host.requestImageImport();
            if (ImGui::MenuItem(uiText("Video...")) && host.requestVideoImport)
                host.requestVideoImport();
            ImGui::EndMenu();
        }
        ImGui::EndPopup();
    }
    if (m_canvasGrab == CanvasGrab::None &&
        hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        // Clic en el vacio = deseleccionar. No habia ninguna forma de soltar la
        // seleccion, y con una capa siempre seleccionada las flechas y Supr
        // apuntan a algo aunque no quieras tocar nada.
        const int picked=pickCanvasLayer(hits,mouse,ImGui::GetIO().KeyAlt);
        if (ImGui::GetIO().KeyCtrl && picked >= 0) {
            // Ctrl+clic: entra o sale del grupo, y el inspector ensena este.
            selectLayerRow(m_layers[static_cast<std::size_t>(picked)].id,false,true);
        } else if (picked >= 0 && isMultiSelected(picked)) {
            // Clic sobre un miembro del grupo: el grupo se queda y este manda
            // el arrastre. Es lo que permite mover varios a la vez cogiendo
            // cualquiera.
            m_selected = picked;
            m_selectedEffectId = -1;
            m_selectedMarker = -1;
            m_selectedChannel = -1;
        } else {
            selectLayer(picked);
            // Desde el vacio nace el cuadro. Si no llega a moverse cuatro
            // pixeles, fue un clic y ya deseleccionó; si se mueve, selecciona
            // lo que toque.
            if (picked < 0) {
                m_canvasMarqueeActive = true;
                m_canvasMarqueeFrom = mouse;
            }
        }
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || m_canvasGrab!=CanvasGrab::None)
        m_canvasMoveLayer=-1;
    if (m_canvasGrab == CanvasGrab::None &&
        (canvasPointerActive || m_canvasMoveLayer>=0) && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f) &&
        m_selected >= 0 && m_selected < static_cast<int>(m_layers.size())) {
        int moveLeader=m_selected;
        for(int id:m_multiLayers) if(descendantOf(m_layers[moveLeader].id,id)) {
            const int parent=layerIndexById(id);if(parent>=0) moveLeader=parent;
        }
        Layer& layer = m_layers[static_cast<std::size_t>(moveLeader)];
        if (!layerEditingLocked(layer.id) && !m_canvasMarqueeActive) {
            Keyframe state = evaluateLayer(layer, atMs);
            const float leaderX = state.x;
            const float leaderY = state.y;
            state.atMs = atMs;
            // Accumulate the FREE pointer position. Accumulating from the last
            // snapped value trapped slow movements inside the magnet forever.
            if (m_canvasMoveLayer!=layer.id) {
                m_canvasMoveLayer=layer.id;
                m_canvasFreePosition={{state.x,state.y}};
            }
            const float reach=fit*std::max(0.05f,selection.scale3D);
            const auto pointerDelta=canvasLayerDelta(layer.id,ImGui::GetIO().MouseDelta.x/reach,
                ImGui::GetIO().MouseDelta.y/reach,atMs,true);
            m_canvasFreePosition[0]+=pointerDelta[0];
            m_canvasFreePosition[1]+=pointerDelta[1];
            state.x=m_canvasFreePosition[0]; state.y=m_canvasFreePosition[1];
            // Iman del lienzo: rejilla en pixeles y guias del encuadre. No es
            // el iman al compas del timeline y por eso tiene su interruptor.
            float guideX = -1.0f;
            float guideY = -1.0f;
            if (m_canvasSnap && !ImGui::GetIO().KeyAlt) {
                std::vector<float> targetsX{0,static_cast<float>(m_canvasWidth),m_canvasWidth*.5f,m_canvasWidth/3.0f,m_canvasWidth*2.0f/3};
                std::vector<float> targetsY{0,static_cast<float>(m_canvasHeight),m_canvasHeight*.5f,m_canvasHeight/3.0f,m_canvasHeight*2.0f/3};
                std::vector<viz::VisualBounds> moving;
                for (const auto& box:m_compositionBounds) {
                    const int index=layerIndexById(box.id); if(index<0) continue;
                    if(box.id==layer.id || (isLayerIdMultiSelected(box.id) && !m_layers[index].locked)) {
                        moving.push_back(box); continue;
                    }
                    targetsX.insert(targetsX.end(),{box.left,(box.left+box.right)*.5f,box.right});
                    targetsY.insert(targetsY.end(),{box.top,(box.top+box.bottom)*.5f,box.bottom});
                }
                if(!moving.empty()) {
                    const auto box=viz::boundsUnion(moving);
                    const auto freeDelta=canvasLayerDelta(layer.id,state.x-leaderX,state.y-leaderY,atMs,false);
                    const auto x=viz::snapBounds({box.left+freeDelta[0],(box.left+box.right)*.5f+freeDelta[0],box.right+freeDelta[0]},
                        fit,m_canvasSnapDistance,targetsX,m_canvasGridSnap,m_canvasSnapStep);
                    const auto y=viz::snapBounds({box.top+freeDelta[1],(box.top+box.bottom)*.5f+freeDelta[1],box.bottom+freeDelta[1]},
                        fit,m_canvasSnapDistance,targetsY,m_canvasGridSnap,m_canvasSnapStep);
                    const auto correction=canvasLayerDelta(layer.id,x.value,y.value,atMs,true);
                    state.x+=correction[0]; state.y+=correction[1];
                    if(x.snapped) guideX=x.guide;
                    if(y.snapped) guideY=y.guide;
                }
            }
            // Colocar un personaje arrastrandolo NO debe dejarlo animado. Si su
            // posicion no tiene rombo encendido, esto mueve la capa entera; si
            // lo tiene, escribe la clave del instante actual. Era el caso mas
            // molesto del modelo anterior.
            applyPropertyEdit(layer, LayerProperty::X, state.x, atMs);
            applyPropertyEdit(layer, LayerProperty::Y, state.y, atMs);
            // EL GRUPO VA CON EL LIDER, el mismo desplazamiento -ya con el
            // iman aplicado, para que todos se muevan lo que se movio el que
            // agarraste y no lo que se movio el raton-.
            nudgeMultiSelectionBy(state.x - leaderX, state.y - leaderY, layer.id, atMs);
            if (multiSelectionHasOthers(layer.id, -1)) m_pendingLabel = uiText("Move selection");
            // Decir donde estas MIENTRAS arrastras. Antes habia que soltar y
            // mirar el inspector para saber cuanto llevabas movido, y ese ir y
            // venir es la mitad de la sensacion de que el editor no acompana.
            const auto positionOffset=viz::canvasAnchorOffset(layer.canvasAnchor,
                static_cast<float>(m_canvasWidth),static_cast<float>(m_canvasHeight));
            ImGui::SetTooltip("X %.0f    Y %.0f", state.x+positionOffset[0], state.y+positionOffset[1]);
            // Una guia que esta siempre no informa. Estas aparecen en el
            // instante en que el iman engancha y desaparecen al soltarlo.
            if (guideX >= 0.0f)
                draw->AddLine(ImVec2(origin.x + guideX * fit, origin.y),
                              ImVec2(origin.x + guideX * fit, frameEnd.y),
                              IM_COL32(255, 196, 74, 160), 1.0f);
            if (guideY >= 0.0f)
                draw->AddLine(ImVec2(origin.x, origin.y + guideY * fit),
                              ImVec2(frameEnd.x, origin.y + guideY * fit),
                              IM_COL32(255, 196, 74, 160), 1.0f);
        }
    }
    // Los demas miembros del grupo, con un contorno: el lider ya lleva el suyo
    // con tiradores; estos solo dicen «yo tambien me muevo».
    for (const CanvasHit& hit : hits) {
        if (hit.index == m_selected || !isMultiSelected(hit.index)) continue;
        draw->AddRect(hit.minimum, hit.maximum, IM_COL32(255, 218, 121, 200),
                      0.0f, 0, 1.5f);
    }
    // El cuadro del lienzo. El mismo gesto que en el timeline: desde el vacio,
    // y lo que toque entra en el grupo.
    if (m_canvasMarqueeActive) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const ImVec2 lo(std::min(m_canvasMarqueeFrom.x, mouse.x),
                        std::min(m_canvasMarqueeFrom.y, mouse.y));
        const ImVec2 hi(std::max(m_canvasMarqueeFrom.x, mouse.x),
                        std::max(m_canvasMarqueeFrom.y, mouse.y));
        draw->AddRectFilled(lo, hi, IM_COL32(255, 207, 102, 34), 2.0f);
        draw->AddRect(lo, hi, IM_COL32(255, 207, 102, 190), 2.0f, 0, 1.2f);
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            m_canvasMarqueeActive = false;
            if (hi.x - lo.x >= 4.0f || hi.y - lo.y >= 4.0f) {
                clearMultiSelection();
                for (const CanvasHit& hit : hits) {
                    const bool touches = hit.minimum.x <= hi.x && hit.maximum.x >= lo.x &&
                                         hit.minimum.y <= hi.y && hit.maximum.y >= lo.y;
                    if (!touches) continue;
                    const Layer& layer = m_layers[static_cast<std::size_t>(hit.index)];
                    if (layerEditingLocked(layer.id)) continue;
                    m_multiLayers.push_back(layer.id);
                }
                if (!m_multiLayers.empty()) {
                    m_selected = layerIndexById(m_multiLayers.front());
                    m_selectedEffectId = -1;
                    char picked[96];
                    std::snprintf(picked, sizeof picked, "%s: %d",
                                  uiText("Selected with the box"),
                                  static_cast<int>(m_multiLayers.size()));
                    m_status = picked;
                }
            }
        }
    }
    // Un zoom que no se ve no se puede deshacer: si te has ido al 400% sin
    // querer, tiene que haber un sitio donde volver.
    ImGui::SetCursorScreenPos(ImVec2(panelAt.x + 8.0f, panelAt.y + 8.0f));
    ImGui::SetNextItemWidth(110.0f);
    float zoomPercent = m_canvasZoom * 100.0f;
    if (ImGui::DragFloat("##canvas-zoom", &zoomPercent, 1.0f, 10.0f, 1200.0f,
                         "%.0f%%"))
        m_canvasZoom = std::clamp(zoomPercent * 0.01f, 0.1f, 12.0f);
    ImGui::SameLine();
    if (ImGui::SmallButton(uiText("Fit"))) {
        m_canvasZoom = 1.0f;
        m_canvasPan = {{0.0f, 0.0f}};
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", uiText(
            "Wheel to zoom, middle button to pan."));

    // El rotulo decia siempre 1280x720 aunque el lienzo fuera otro.
    const std::string canvasLabel = std::to_string(m_canvasWidth) + " × " +
                                    std::to_string(m_canvasHeight);
    draw->AddText(ImVec2(frameEnd.x - 155.0f, frameEnd.y + 3.0f),
                  IM_COL32(145, 152, 168, 255), canvasLabel.c_str());
}

// Cuando una pila de efectos necesita un carril por efecto. Uno solo cabe como
// barra fina al pie de su clip y asi la fila queda compacta, que es para lo que
// existe plegar. Dos o mas en esa misma barra se dibujan ENCIMA UNO DE OTRO -no
// se ve cual es cual ni donde empieza ninguno-, asi que a partir de ahi cada
// uno se lleva su linea aunque la pila este plegada.
//
// La misma regla decide el ALTO reservado y el DIBUJO. Si difirieran, los
// carriles se saldrian de su sitio y pisarian la capa siguiente.
static bool effectsNeedLanes(bool expanded, std::size_t count) {
    return expanded || count > 1;
}

#include "VisualizerTimeline.inl"

void VisualizerEditor::addImportedAudio(
        const std::vector<std::string>& absolutePaths) {
    if (absolutePaths.empty()) return;
    m_audioImported = absolutePaths;
    // La cancion del mod deja de mandar: si quedara puesta, al reabrir el
    // documento se volveria a resolver y pisaria lo importado.
    m_audioSongId.clear();
    m_audioDifficulty.clear();
    // La etiqueta es el nombre del primer fichero, y cuantos hay. Poner la ruta
    // entera no cabe en la barra y no dice mas.
    const std::filesystem::path first(absolutePaths.front());
    m_audioLabel = first.filename().u8string();
    if (absolutePaths.size() > 1)
        m_audioLabel += " +" + std::to_string(absolutePaths.size() - 1);
    m_audioAttempted = false;   // fuerza la carga en el proximo frame
    markDirty();
}

void VisualizerEditor::ensureAudioLayers() {
    for (std::size_t track = 0; track < m_audioTrackNames.size(); ++track) {
        const int index = static_cast<int>(track);
        // Si ya hay un clip de esa pista no se toca: puedes haberla cortado o
        // movida, y meter una copia entera cada vez que se recargue el audio
        // te desharia el montaje.
        // Una pista que ya tiene clip -de audio, o el propio video del que
        // salio- no se vuelve a traer.
        const bool present = std::any_of(m_layers.begin(), m_layers.end(),
            [&](const Layer& layer) {
                return feedsAudio(layer) && layer.audioTrack == index;
            });
        if (present) continue;
        addAudioTrack(index, m_audioTrackNames[track]);
    }
}

bool VisualizerEditor::applyDocumentAudio(VisualizerHost& host) {
    m_audioAttempted = true;
    const bool contextReady = applyDocumentSongContext(host);
    if (!host.loadOwnAudio) return contextReady;

    // EL SONIDO DE LOS VIDEOS VA DETRAS DE LA BASE. La base es lo importado o
    // los stems de la cancion; despues, un WAV por cada video que ya lo tenga
    // extraido, en el orden de las capas. Asi el indice de pista de cada
    // video es conocido sin guardarlo: base + su posicion.
    std::vector<std::string> videoWavs;
    std::vector<Layer*> videoOwners;
    for (Layer& layer : m_layers) {
        layer.audioTrack = layer.type == LayerType::Video ? -1 : layer.audioTrack;
        if (layer.type != LayerType::Video || layer.videoAudioWav.empty()) continue;
        if (!std::filesystem::is_regular_file(layer.videoAudioWav)) continue;
        videoWavs.push_back(layer.videoAudioWav);
        videoOwners.push_back(&layer);
    }
    auto loadBank = [&](std::vector<std::string> base, const std::string& label) -> bool {
        const std::size_t baseCount = base.size();
        base.insert(base.end(), videoWavs.begin(), videoWavs.end());
        if (base.empty()) return false;
        // LA MISMA LISTA NO SE RECARGA. Deshacer reconstruye el documento, y
        // con el se pierde el WAV de cada video; el sincronizador lo vuelve a
        // ver y pide el banco otra vez. Si es el que ya suena, solo hay que
        // volver a apuntar las pistas de los videos.
        if (base == m_audioBankPaths && host.ownAudioReady && host.ownAudioReady()) {
            for (std::size_t k = 0; k < videoOwners.size(); ++k)
                videoOwners[k]->audioTrack = static_cast<int>(baseCount + k);
            return true;
        }
        // Y cuando si cambia, el cabezal y la reproduccion son del usuario,
        // no del banco: el host pone el reloj a cero al cargar, y eso es lo
        // que mandaba al principio cada vez que entraba el sonido de un video.
        // Otro documento si empieza por el principio y parado.
        const double keepAt = m_transportRestart ? 0.0
            : (host.positionMs ? host.positionMs() : 0.0);
        const bool keepPlaying = !m_transportRestart && host.playing && host.playing();
        std::string error;
        if (!host.loadOwnAudio(base, error)) {
            m_status = std::string(uiText("Could not load the audio")) + ": " + error;
            m_audioBankPaths.clear();
            return false;
        }
        m_audioBankPaths = base;
        if (host.seek) seekTimeline(host,keepAt);
        if (keepPlaying && host.togglePlay && !(host.playing && host.playing()))
            host.togglePlay();
        for (std::size_t k = 0; k < videoOwners.size(); ++k)
            videoOwners[k]->audioTrack = static_cast<int>(baseCount + k);
        // El banco acaba de cambiar: la onda y los stems cacheados tienen que
        // salir de ESTE reproductor ahora.
        const std::size_t detail = static_cast<std::size_t>(
            std::clamp(m_waveDetail, 200.0f, 6000.0f));
        m_waveform = host.waveformPeaks ? host.waveformPeaks(detail)
                                        : std::vector<float>{};
        m_audioTrackNames = host.audioTracks ? host.audioTracks()
                                             : std::vector<std::string>{};
        m_trackWaveforms.clear();
        if (host.trackWaveformPeaks)
            for (std::size_t track = 0; track < m_audioTrackNames.size(); ++track)
                m_trackWaveforms.push_back(
                    host.trackWaveformPeaks(detail, static_cast<int>(track)));
        refreshAudioPeaks(host);
        // Una pista sin capa no aparece en el timeline. Al importar se crean
        // solas -una por fichero-, porque haber elegido los ficheros ya es
        // haber dicho que los quieres. Las de los videos no: su clip es el
        // propio video.
        ensureAudioLayers();
        m_status = std::string(uiText("Audio")) + ": " + label;
        return true;
    };

    // Lo importado manda. Es una decision explicita del usuario sobre un
    // fichero concreto; una cancion del indice es una referencia que se
    // resuelve, y resolver no puede ganarle a elegir.
    if (!m_audioImported.empty()) {
        std::vector<std::string> present;
        for (const std::string& path : m_audioImported)
            if (std::filesystem::is_regular_file(path)) present.push_back(path);
        if (present.empty()) {
            // Se dice que faltan, y no se borran de la lista: el fichero puede
            // estar en un disco que ahora no esta conectado, y olvidarlo
            // convertiria un problema temporal en perdida de trabajo.
            m_status = uiText("The imported audio files are not where they were");
            return false;
        }
        return loadBank(present, m_audioLabel);
    }
    if (m_audioSongId.empty() || !host.songStems) {
        // Sin cancion ni importacion, el sonido de los videos sigue siendo
        // sonido: entra solo.
        if (!videoWavs.empty()) loadBank({}, uiText("video"));
        return contextReady;
    }
    const std::vector<VisualizerAudioStem> stems =
        host.songStems(m_audioSongId, m_audioDifficulty);
    std::vector<std::string> chosen;
    for (const VisualizerAudioStem& stem : stems) {
        if (stem.instrumental ? !m_audioWantsInstrumental : !m_audioWantsVocals)
            continue;
        if (!stem.realPath.empty()) chosen.push_back(stem.realPath);
    }
    if (chosen.empty() && videoWavs.empty()) {
        m_status = uiText("The chosen tracks did not resolve to any file");
        return false;
    }
    loadBank(chosen, m_audioLabel);
    return contextReady;
}

// El sonido de cada video, pedido al host cada cuadro. El trabajo de sacarlo
// solo se lanza la primera vez; aqui solo se mira si ya esta, y cuando esta,
// el banco se recarga para que la pista entre.
void VisualizerEditor::syncVideoAudio(VisualizerHost& host) {
    if (!host.videoAudio) return;
    bool reload = false;
    for (Layer& layer : m_layers) {
        if (layer.type != LayerType::Video || layer.source.empty()) continue;
        const VisualizerVideoAudio audio = host.videoAudio(layer.source);
        layer.videoAudioState = audio.state;
        layer.videoAudioError = audio.error;
        if (audio.state == VisualizerVideoAudio::State::Ready &&
            layer.videoAudioWav != audio.wavPath) {
            layer.videoAudioWav = audio.wavPath;
            reload = true;
        }
    }
    if (reload) m_audioAttempted = false;   // el proximo cuadro recarga el banco
}

void VisualizerEditor::drawAudioPicker(VisualizerHost& host) {
    const std::string title =
        std::string(uiText("Insert audio")) + "###vis-audio-picker";
    if (m_audioPickerOpen && !ImGui::IsPopupOpen("###vis-audio-picker")) {
        m_songChoices = host.songChoices ? host.songChoices()
                                         : std::vector<VisualizerSongChoice>{};
        ImGui::OpenPopup(title.c_str());
    }
    ImGui::SetNextWindowSize(ImVec2(520.0f, 420.0f), ImGuiCond_Appearing);
    centerNextModal();
    if (!ImGui::BeginPopupModal(title.c_str(), nullptr)) return;

    ImGui::TextWrapped("%s", uiText(
        "Pick the song this visualizer runs on. It is loaded into the "
        "visualizer's own player, so it does not change what is open in the "
        "rest of FML."));
    ImGui::Separator();
    // Primero la salida del corpus, no enterrada al final: un visualizador no
    // tiene por que ser de una cancion del mod.
    if (ImGui::Button(uiText("Import audio files..."), ImVec2(220.0f, 0.0f)) &&
        host.requestAudioImport) {
        host.requestAudioImport();
        m_audioPickerOpen = false;
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%s", uiText("ogg, wav, mp3 - any file, not only the mod's"));
    if (!m_audioImported.empty()) {
        ImGui::TextDisabled("%s %s", uiText("now using:"), m_audioLabel.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton(uiText("Forget"))) {
            m_audioImported.clear();
            m_audioLabel.clear();
            if (host.clearOwnAudio) host.clearOwnAudio();
            markDirty();
        }
    }
    ImGui::Separator();

    if (m_songChoices.empty()) {
        ImGui::TextDisabled("%s", uiText("The project has no songs indexed"));
    } else {
        // La lista es alta a proposito: elegir cancion en un desplegable de
        // sesenta entradas es peor que en una lista donde se ve el vecindario.
        ImGui::BeginChild("##picker-songs", ImVec2(230.0f, 250.0f),
                          ImGuiChildFlags_Borders);
        for (int index = 0; index < static_cast<int>(m_songChoices.size()); ++index) {
            const VisualizerSongChoice& choice = m_songChoices[
                static_cast<std::size_t>(index)];
            if (ImGui::Selectable(choice.label.c_str(), m_pickerSong == index)) {
                m_pickerSong = index;
                m_pickerDifficulty = 0;
            }
        }
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("##picker-detail", ImVec2(0.0f, 250.0f));
        if (m_pickerSong >= 0 &&
            m_pickerSong < static_cast<int>(m_songChoices.size())) {
            const VisualizerSongChoice& choice = m_songChoices[
                static_cast<std::size_t>(m_pickerSong)];
            ImGui::TextUnformatted(uiText("Difficulty"));
            for (int d = 0; d < static_cast<int>(choice.difficulties.size()); ++d) {
                ImGui::PushID(d);
                if (ImGui::RadioButton(choice.difficulties[
                        static_cast<std::size_t>(d)].c_str(),
                        m_pickerDifficulty == d))
                    m_pickerDifficulty = d;
                ImGui::PopID();
            }
            if (choice.difficulties.empty())
                ImGui::TextDisabled("%s", uiText("no difficulties"));
            ImGui::Separator();
            // La eleccion que pediste: la base sola, o la mezcla completa. Un
            // visualizador que reacciona a la voz necesita las voces; uno que
            // acompana a un gameplay grabado suele querer solo el inst.
            ImGui::TextUnformatted(uiText("Tracks"));
            ImGui::Checkbox(uiText("Instrumental"), &m_pickerInstrumental);
            ImGui::Checkbox(uiText("Voices"), &m_pickerVocals);
            if (!m_pickerInstrumental && !m_pickerVocals)
                ImGui::TextDisabled("%s", uiText("Pick at least one"));
            // Se dice QUE hay antes de cargarlo, para no elegir a ciegas.
            if (host.songStems && !choice.difficulties.empty()) {
                const std::vector<VisualizerAudioStem> stems = host.songStems(
                    choice.songId, choice.difficulties[static_cast<std::size_t>(
                        std::clamp(m_pickerDifficulty, 0,
                                   static_cast<int>(choice.difficulties.size()) - 1))]);
                ImGui::Separator();
                if (stems.empty())
                    ImGui::TextDisabled("%s", uiText("no audio resolved"));
                for (const VisualizerAudioStem& stem : stems)
                    ImGui::TextDisabled("%s  %s", stem.instrumental ? "[inst]"
                                                                   : "[voice]",
                                        stem.label.c_str());
            }
        } else {
            ImGui::TextDisabled("%s", uiText("Pick a song on the left"));
        }
        ImGui::EndChild();
    }

    ImGui::Separator();
    const bool valid = m_pickerSong >= 0 &&
        m_pickerSong < static_cast<int>(m_songChoices.size()) &&
        !m_songChoices[static_cast<std::size_t>(m_pickerSong)].difficulties.empty() &&
        (m_pickerInstrumental || m_pickerVocals);
    ImGui::BeginDisabled(!valid);
    if (ImGui::Button(uiText("Insert"), ImVec2(130.0f, 0.0f))) {
        const VisualizerSongChoice& choice = m_songChoices[
            static_cast<std::size_t>(m_pickerSong)];
        const int d = std::clamp(m_pickerDifficulty, 0,
            static_cast<int>(choice.difficulties.size()) - 1);
        m_audioSongId = choice.songId;
        m_audioDifficulty = choice.difficulties[static_cast<std::size_t>(d)];
        // Elegir una cancion del mod es cambiar de fuente, asi que lo importado
        // se retira: dejarlo haria que la seleccion no tuviera efecto y no
        // habria forma de entender por que.
        m_audioImported.clear();
        m_audioLabel = choice.label + " [" + m_audioDifficulty + "]";
        m_audioWantsInstrumental = m_pickerInstrumental;
        m_audioWantsVocals = m_pickerVocals;
        applyDocumentAudio(host);
        markDirty();
        m_audioPickerOpen = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(uiText("Work without audio"), ImVec2(190.0f, 0.0f))) {
        // Se puede componer sin audio: el documento tiene su propio reloj y su
        // propia duracion. Obligar a elegir cancion para abrir el editor seria
        // volver a atarlo a una.
        m_audioPickerOpen = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

bool VisualizerEditor::renderFrameRgba(VisualizerHost& host, float atMs,
                                       int width, int height,
                                       std::vector<unsigned char>& rgba,bool deferredReadback) {
    if (!host.renderer || width <= 0 || height <= 0) return false;
    ParameterAudioScope parameterAudioScope(*this,host);
    // Direct/offline renders must not rely on a preceding editor UI frame.
    publishAudioClips(host);
    syncTextLayers(host);
    const size_t firstExportContext=m_layerPostContexts.size();
    struct ReleaseExportContexts {
        std::deque<PostCallbackContext>& contexts;size_t keep;
        ~ReleaseExportContexts(){contexts.resize(keep);}
    } releaseExportContexts{m_layerPostContexts,firstExportContext};
    m_postprocessFailed=false;
    // La composicion se dibuja en coordenadas de LIENZO y luego se escala al
    // tamano pedido, para que exportar a 4K de un lienzo 1280x720 no recoloque
    // nada: es el mismo encuadre, con mas pixeles.
    const float fit = static_cast<float>(width) /
                      std::max(1.0f, static_cast<float>(m_canvasWidth));

    // Una lista de dibujo propia, no la de la ventana: lo que se exporta no
    // puede depender de donde este el panel ni de que haya encima.
    ImDrawList list(ImGui::GetDrawListSharedData());
    list._ResetForNewFrame();
    list.PushTextureID(ImGui::GetIO().Fonts->TexRef);
    list.PushClipRect(ImVec2(0.0f, 0.0f),
                      ImVec2(static_cast<float>(width),
                             static_cast<float>(height)), false);
    // Fondo del documento primero: el lienzo lo pinta igual en pantalla.
    list.AddRectFilled(ImVec2(0.0f, 0.0f),
                       ImVec2(static_cast<float>(width),
                              static_cast<float>(height)),
                       colorU32(m_background));
    composeLayers(host, &list, ImVec2(0.0f, 0.0f), fit, atMs, nullptr, nullptr,width,height);
    PostCallbackContext exportPost;
    exportPost.renderer = host.renderer;
    exportPost.failed=&m_postprocessFailed;
    exportPost.state = m_orderedEffects ? PostProcessState{} : masterPostProcess(host, atMs);
    exportPost.x = 0;
    exportPost.y = 0;
    exportPost.width = width;
    exportPost.height = height;
    exportPost.viewportW = width;
    exportPost.viewportH = height;
    for (auto& pass : exportPost.state.creative) pass.pixelScale=fit;
    exportPost.state.blurPx *= fit;
    exportPost.state.grainSizePx = std::max(1.0f,
        exportPost.state.grainSizePx * fit);
    exportPost.state.chromaticPx *= fit;
    exportPost.state.scanlineSizePx = std::max(1.0f,
        exportPost.state.scanlineSizePx * fit);
    exportPost.state.pixelSize = std::max(1.0f, exportPost.state.pixelSize * fit);
    exportPost.state.pixelOffsetX *= fit;
    exportPost.state.pixelOffsetY *= fit;
    exportPost.state.scanlineOffsetX *= fit;
    exportPost.state.scanlineOffsetY *= fit;
    exportPost.state.vignetteCenterX *= fit;
    exportPost.state.vignetteCenterY *= fit;
    if (exportPost.state.active) {
        list.AddCallback(postProcessDrawCallback, &exportPost);
        list.AddCallback(ImDrawCallback_ResetRenderState, nullptr);
    }
    list.PopClipRect();
    list.PopTextureID();

    ImDrawData data;
    data.Clear();
    data.Valid = true;
    data.DisplayPos = ImVec2(0.0f, 0.0f);
    data.DisplaySize = ImVec2(static_cast<float>(width),
                              static_cast<float>(height));
    data.FramebufferScale = ImVec2(1.0f, 1.0f);
    // Sin esta lista el backend no sabe que texturas tiene que subir o
    // actualizar antes de dibujar, y las que se hubieran creado en este mismo
    // frame saldrian en blanco.
    data.Textures = &ImGui::GetPlatformIO().Textures;
    data.AddDrawList(&list);

    if (!host.renderer->beginOffscreenFrame(width, height)) return false;
    prepareStagedTextures(list);
    ImGui_ImplOpenGL3_RenderDrawData(&data);
    const bool captured=deferredReadback ? host.renderer->endOffscreenFrameDeferred():host.renderer->endOffscreenFrame(rgba);
    if (m_postprocessFailed) m_status="Un filtro no pudo renderizarse. No se exportara un frame sin sus efectos.";
    return captured && !m_postprocessFailed;
}

std::filesystem::path VisualizerEditor::uniqueExportPath(
        const std::filesystem::path& folder, const std::string& base,
        const std::string& extension) const {
    // Perder un render de veinte minutos por repetir un nombre no es un
    // descuido que se pueda dejar pasar, asi que aqui no se sobrescribe nada:
    // si el sitio esta ocupado se busca el siguiente libre.
    //
    // El numero va entre parentesis, como en Filmora y como en el propio
    // explorador de Windows, y dice cuantas veces esta ya ese nombre en la
    // carpeta: con el original puesto, el siguiente es el (1). Si borraste uno
    // intermedio se reutiliza ese hueco en vez de seguir contando, que es
    // tambien lo que hace el explorador.
    std::error_code ec;
    const std::filesystem::path plain = folder / (base + extension);
    if (!std::filesystem::exists(plain, ec)) return plain;
    for (int index = 1; index < 10000; ++index) {
        const std::filesystem::path candidate =
            folder / (base + " (" + std::to_string(index) + ")" + extension);
        if (!std::filesystem::exists(candidate, ec)) return candidate;
    }
    // Con diez mil homonimos desempata la hora, que no se repite.
    return folder / (base + " (" + std::to_string(
        static_cast<long long>(std::time(nullptr))) + ")" + extension);
}

#include "VisualizerExportAudio.inl"
#include "VisualizerFfmpegExport.inl"
#include "VisualizerExportReadback.inl"

bool VisualizerEditor::feedExportAudio(VisualizerHost& host) {
    if (!m_export.wantsAudio || !m_mp4 || !host.renderAudioMix) return true;
    const int rate = host.audioSampleRate ? host.audioSampleRate() : 48000;
    if (rate <= 0) return true;
    // Cuantas muestras deberian existir cuando termine ESTE fotograma.
    const std::int64_t wanted = static_cast<std::int64_t>(
        static_cast<double>(m_export.frame + 1) * static_cast<double>(rate) /
        static_cast<double>(std::max(1, m_export.fps)));
    const std::int64_t missing = wanted - m_export.audioFrames;
    if (missing <= 0) return true;
    const double atMs = static_cast<double>(m_export.fromMs) +
        static_cast<double>(m_export.audioFrames) * 1000.0 /
        static_cast<double>(rate);
    // Las mismas ganancias que se le dan al motor durante la preview: lo que
    // suena y lo que se escribe salen de la misma regla, no de dos parecidas.
    std::vector<float> gains(m_audioTrackNames.size(), 0.0f);
    std::vector<float> pans(m_audioTrackNames.size(), 0.0f);
    for (std::size_t track = 0; track < gains.size(); ++track) {
        gains[track] = audioTrackGainAt(static_cast<int>(track),
                                        static_cast<float>(atMs));
        pans[track] = audioTrackPanAt(static_cast<int>(track),
                                      static_cast<float>(atMs));
    }
    std::vector<short> pcm;
    host.renderAudioMix(atMs, static_cast<std::size_t>(missing), gains, pans, pcm);
    const int channels=host.audioChannels ? host.audioChannels() : 2;
    if(channels<=0 || static_cast<std::uint64_t>(missing)>SIZE_MAX/std::size_t(channels) ||
       pcm.size()!=static_cast<std::size_t>(missing)*std::size_t(channels)) {
        m_export.error=uiText("Audio mixer returned an incomplete or invalid block.");return false;
    }
    std::string error;
    if (!m_mp4->writeAudio(pcm.data(), static_cast<std::size_t>(missing), error)) {
        // Un video cuyo audio se corto a la mitad es peor que uno que no se
        // entrega: se para aqui y se dice por que.
        m_export.error = error;
        return false;
    }
    m_export.audioFrames = wanted;
    return true;
}

void VisualizerEditor::noteExportVideoStalls() {
    if (m_exportVideoStalls <= 0) return;
    m_status += "  (" + std::to_string(m_exportVideoStalls) + " " +
                uiText("frames kept the previous video image") + ")";
}

void VisualizerEditor::finishExport(VisualizerHost& host) {
    m_exportGpuPending=false;std::vector<unsigned char>().swap(m_exportPixels);
    m_export.running = false;
    // El dialogo de exportacion se retira AQUI. Si se queda abierto, el frame
    // siguiente lo reabre -su condicion es «esta pedido y no esta abierto»- y
    // se pone a pelear con el aviso de fin: cada uno cierra al otro, la ventana
    // queda bloqueada por un modal que nunca llega a dibujarse y no aparece
    // ningun mensaje. Dos modales a la vez no es un adorno mal puesto: es un
    // cuelgue.
    m_exportDialogOpen = false;
    if (host.renderer) host.renderer->releaseOffscreenFrame();
    std::error_code ec;

    if (m_export.format == ExportFormat::PngSequence) {
        // La secuencia ya esta escrita, y en una carpeta suya: no hay nada que
        // publicar ni nada anterior que haya podido tocar.
        m_exportResult = ExportResult();
        m_exportResult.ok = m_export.error.empty();
        m_exportResult.folder = true;
        m_exportResult.path = m_export.finalPath;
        m_exportResult.durationMs =
            static_cast<double>(m_export.toMs - m_export.fromMs);
        for (const std::filesystem::directory_entry& entry :
             std::filesystem::directory_iterator(m_export.finalPath, ec))
            if (entry.is_regular_file(ec))
                m_exportResult.bytes += entry.file_size(ec);
        m_exportResultOpen = m_exportResult.ok;
        m_status = m_exportResult.ok ? uiText("Export finished") : m_export.error;
        if (m_exportResult.ok) noteExportVideoStalls();
        onExportCompleted();
        return;
    }

    std::error_code audioEc;
    if (!m_exportAudioTemp.empty()) {
        std::filesystem::remove(m_exportAudioTemp, audioEc);
        m_exportAudioTemp.clear();
    }
    if (m_export.format == ExportFormat::WebM ||
        m_export.format == ExportFormat::ProRes) {
        const std::string extension =
            m_export.format == ExportFormat::ProRes ? ".mov" : ".webm";
        std::string webmError;
        const bool closed = m_ffmpeg && m_ffmpeg->finish(webmError);
        const std::string log = m_ffmpeg ? m_ffmpeg->log() : std::string();
        m_ffmpeg.reset();
        std::error_code ec;
        if (!closed) {
            m_export.error = webmError.empty()
                ? std::string(uiText("Could not close the video")) : webmError;
            if (!log.empty()) m_export.error += ": " + log;
            std::filesystem::remove(m_export.tempPath, ec);
            m_status = m_export.error;
            return;
        }
        // Se publica igual que el MP4: nombre resuelto ahora y movimiento que
        // no puede reemplazar. Lo que cambia es quien escribio el fichero.
        std::filesystem::path target;
        bool published = false;
        for (int attempt = 0; attempt < 8 && !published; ++attempt) {
            target = uniqueExportPath(m_export.folder, m_export.baseName, extension);
            published = moveWithoutReplacing(m_export.tempPath, target);
        }
        if (!published) {
            m_export.error = std::string(uiText("Could not publish the exported video")) +
                             ": " + m_export.tempPath.u8string();
            m_status = m_export.error;
            return;
        }
        m_exportResult = ExportResult();
        m_exportResult.ok = true;
        m_exportResult.path = target;
        m_exportResult.durationMs =
            static_cast<double>(m_export.toMs - m_export.fromMs);
        m_exportResult.bytes = std::filesystem::file_size(target, ec);
        m_exportResult.hasAudio = m_export.wantsAudio;
        m_exportResult.renamed =
            target.filename().u8string() != m_export.baseName + extension;
        m_exportResultOpen = true;
        m_status = std::string(uiText("Export finished")) + ": " +
                   target.filename().u8string();
        noteExportVideoStalls();
        onExportCompleted();
        return;
    }

    std::string error;
    // Cerrar el contenedor es obligatorio: un MP4 sin finalizar no tiene
    // indice y no lo abre ningun reproductor.
    const bool closed = m_mp4 && m_mp4->isOpen() && m_mp4->finish(error);
    const bool wantedAudio = m_export.wantsAudio;
    m_mp4.reset();
    if (!closed) {
        if (m_export.error.empty())
            m_export.error = error.empty()
                ? std::string(uiText("Could not close the video")) : error;
        std::filesystem::remove(m_export.tempPath, ec);
        m_status = m_export.error;
        return;
    }

    // Y antes de anunciarlo, se abre y se mira. Un fichero con bytes dentro
    // puede no reproducirse en ningun sitio, y eso no se puede descubrir
    // despues, al ir a usarlo.
    Mp4Info info;
    std::string why;
    if (!inspectMp4(m_export.tempPath, info, why)) {
        m_export.error =
            std::string(uiText("The exported video cannot be opened")) + ": " + why;
        std::filesystem::remove(m_export.tempPath, ec);
        m_status = m_export.error;
        return;
    }

    // Publicacion. El nombre definitivo se resuelve AHORA y no al empezar, y el
    // movimiento no puede reemplazar: si mientras tanto apareciera un fichero
    // con ese nombre, el movimiento falla en vez de pisarlo y se busca el
    // siguiente libre. Ocho intentos son de sobra para una carrera que dura
    // microsegundos; si fallan todos es que el problema es otro -permisos,
    // disco lleno- y se dice.
    std::filesystem::path target;
    bool published = false;
    bool replaced = false;
    // Reemplazo aceptado: se retira el fichero que el usuario nombro y se
    // publica en su sitio. El movimiento sigue sin poder pisar, asi que si algo
    // volviera a ocupar ese nombre no se destruye por sorpresa: se numera.
    if (!m_export.replaceTarget.empty()) {
        std::filesystem::remove(m_export.replaceTarget, ec);
        published = moveWithoutReplacing(m_export.tempPath, m_export.replaceTarget);
        if (published) {
            target = m_export.replaceTarget;
            replaced = true;
        }
    }
    for (int attempt = 0; attempt < 8 && !published; ++attempt) {
        target = uniqueExportPath(m_export.folder, m_export.baseName, ".mp4");
        published = moveWithoutReplacing(m_export.tempPath, target);
    }
    if (!published) {
        // El temporal NO se borra: contiene el render completo y valido. Antes
        // de tirar veinte minutos de trabajo es mejor decir donde esta.
        m_export.error = std::string(uiText("Could not publish the exported video")) +
                         ": " + m_export.tempPath.u8string();
        m_status = m_export.error;
        return;
    }

    m_exportResult = ExportResult();
    m_exportResult.ok = true;
    m_exportResult.path = target;
    m_exportResult.durationMs = info.durationMs > 1.0 ? info.durationMs
        : static_cast<double>(m_export.toMs - m_export.fromMs);
    m_exportResult.bytes = std::filesystem::file_size(target, ec);
    m_exportResult.hasAudio = info.hasAudio;
    m_exportResult.mutedByEncoder = wantedAudio && !info.hasAudio;
    m_exportResult.replaced = replaced;
    m_exportResult.renamed =
        target.filename().u8string() != m_export.baseName + ".mp4";
    m_export.replaceTarget.clear();
    m_exportResultOpen = true;
    m_status = std::string(uiText("Export finished")) + ": " +
               target.filename().u8string();
    noteExportVideoStalls();
    onExportCompleted();
}

void VisualizerEditor::drawExportResultDialog(VisualizerHost& host) {
    const std::string title =
        std::string(uiText("Export finished")) + "###vis-export-done";
    if (m_exportResultOpen && !ImGui::IsPopupOpen("###vis-export-done"))
        ImGui::OpenPopup(title.c_str());
    ImGui::SetNextWindowSize(ImVec2(540.0f, 0.0f), ImGuiCond_Appearing);
    centerNextModal();
    if (!ImGui::BeginPopupModal(title.c_str(), nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize)) return;
    const std::string path = m_exportResult.path.u8string();
    ImGui::TextWrapped("%s", path.c_str());
    ImGui::Separator();
    ImGui::Text("%s   %.1f MB", formatTime(m_exportResult.durationMs).c_str(),
                static_cast<double>(m_exportResult.bytes) / (1024.0 * 1024.0));
    if (m_exportResult.renamed)
        ImGui::TextDisabled("%s", uiText(
            "That name was taken, so the previous export was left untouched "
            "and this one got a new number."));
    if (m_exportResult.replaced)
        ImGui::TextDisabled("%s", uiText(
            "It replaced the previous file, as you confirmed."));
    if (m_exportResult.mutedByEncoder)
        ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.35f, 1.0f), "%s", uiText(
            "The video came out with no sound: this Windows has no AAC "
            "encoder."));
    else if (m_exportResult.hasAudio)
        ImGui::TextDisabled("%s", uiText("Sound included in the same file"));
    ImGui::Separator();
    if (!m_exportResult.folder) {
        if (ImGui::Button(uiText("Open video"), ImVec2(150.0f, 0.0f)) &&
            host.openPath)
            host.openPath(path);
        ImGui::SameLine();
    }
    if (ImGui::Button(uiText("Show in folder"), ImVec2(150.0f, 0.0f))) {
        // Una carpeta se abre; un fichero se selecciona dentro de la suya.
        if (m_exportResult.folder) { if (host.openPath) host.openPath(path); }
        else if (host.revealPath) host.revealPath(path);
    }
    ImGui::SameLine();
    if (ImGui::Button(uiText("Copy path"), ImVec2(120.0f, 0.0f)))
        ImGui::SetClipboardText(path.c_str());
    ImGui::SameLine();
    // La carpeta aparte de la ruta: pegar el directorio en otro programa es
    // otro gesto distinto de pegar el fichero, y son dos clics distintos.
    if (ImGui::Button(uiText("Copy folder"), ImVec2(130.0f, 0.0f))) {
        const std::filesystem::path where = m_exportResult.folder
            ? m_exportResult.path : m_exportResult.path.parent_path();
        ImGui::SetClipboardText(where.u8string().c_str());
    }
    ImGui::SameLine();
    if (ImGui::Button(uiText("Close"), ImVec2(90.0f, 0.0f))) {
        m_exportCompletion.cancel();
        m_exportResultOpen = false;
        ImGui::CloseCurrentPopup();
    }
    if(m_exportResultOpen) drawExportCompletionCountdown();
    ImGui::EndPopup();
}

void VisualizerEditor::stepExport(VisualizerHost& host) {
    if (!m_export.running) return;
    if(m_exportAudioJob) {
        if(!stepExportAudioFile(host)) {
            if(!m_export.error.empty()){cancelExport(host.renderer);m_status=m_export.error;}
            return;
        }
        if(!startFfmpegExport()){cancelExport(host.renderer);m_status=m_export.error;}
        return; // Let the preparation UI update before rendering any video.
    }
    for (int done = 0; done < std::max(1, m_export.perTick); ++done) {
        #include "VisualizerExportPump.inl"
        if (m_export.frame >= m_export.total) {
            finishExport(host);
            return;
        }
        const float atMs = m_export.fromMs +
            1000.0f * static_cast<float>(m_export.frame) /
            static_cast<float>(std::max(1, m_export.fps));
        const int pixels=prepareExportPixels(host,atMs);
        if(pixels==0)return;
        if(pixels<0){cancelExport(host.renderer);m_status=m_export.error;return;}
        auto& rgba=m_exportPixels;
        if (m_export.format == ExportFormat::Mp4) {
            // H.264 no tiene canal alfa. Lo transparente hay que aplanarlo
            // contra algo, y ese algo es el color de fondo SIN su
            // transparencia: es el que ya elegiste, asi que no hay un ajuste
            // mas que aprender, y no sale negro por accidente.
            if (m_background[3] < 0.999f) {
                const unsigned char matte[3] = {
                    static_cast<unsigned char>(clamp01(m_background[0]) * 255.0f),
                    static_cast<unsigned char>(clamp01(m_background[1]) * 255.0f),
                    static_cast<unsigned char>(clamp01(m_background[2]) * 255.0f),
                };
                for (std::size_t at = 0; at + 3 < rgba.size(); at += 4) {
                    const unsigned int alpha = rgba[at + 3];
                    if (alpha == 255) continue;
                    for (int channel = 0; channel < 3; ++channel)
                        rgba[at + channel] = static_cast<unsigned char>(
                            (static_cast<unsigned int>(rgba[at + channel]) * alpha +
                             static_cast<unsigned int>(matte[channel]) * (255u - alpha) +
                             127u) / 255u);
                    rgba[at + 3] = 255;
                }
            }
            std::string error;
            if (!m_mp4 || !m_mp4->writeFrameRgba(rgba.data(), error) ||
                !feedExportAudio(host)) {
                if (m_export.error.empty())
                    m_export.error = error.empty()
                        ? std::string(uiText("Could not write the frame")) : error;
                m_export.running = false;
                // Se aborta y se tira el temporal. Lo que hubiera exportado
                // antes con ese nombre sigue exactamente donde estaba.
                if (m_mp4) m_mp4->abort();
                m_mp4.reset();
                std::error_code ec;
                std::filesystem::remove(m_export.tempPath, ec);
                host.renderer->releaseOffscreenFrame();
                m_status = m_export.error;
                return;
            }
        } else if (m_export.format == ExportFormat::WebM ||
                   m_export.format == ExportFormat::ProRes) {
            // RGBA de arriba abajo, que es exactamente lo que produce
            // `endOffscreenFrame` y lo que espera `-f rawvideo -pix_fmt rgba`.
            // Sin conversiones por el camino: cualquiera de ellas se comeria la
            // alfa que se viene a conservar.
            std::string error;
            const auto state=m_ffmpeg ? m_ffmpeg->tryWrite(rgba.data(),rgba.size(),error):FfmpegQueueState::Failed;
            if(state==FfmpegQueueState::Busy)return;
            if (state==FfmpegQueueState::Failed) {
                m_export.error = error.empty()
                    ? std::string(uiText("Could not write the frame")) : error;
                if (m_ffmpeg) {
                    const std::string log = m_ffmpeg->log();
                    if (!log.empty()) m_export.error += ": " + log;
                }
                cancelExport(host.renderer);
                m_status = m_export.error;
                return;
            }
        } else {
            char name[320];
            std::snprintf(name, sizeof name, "%s_%05d.png",
                          m_export.baseName.c_str(), m_export.frame);
            const std::filesystem::path target = m_export.finalPath / name;
            if (!stbi_write_png(target.u8string().c_str(), m_export.width,
                                m_export.height, 4, rgba.data(),
                                m_export.width * 4)) {
                m_export.error = std::string(uiText("Could not write")) + " " + name;
                m_export.running = false;
                host.renderer->releaseOffscreenFrame();
                return;
            }
        }
        ++m_export.frame;
        m_exportPixels.clear();
    }
}

void VisualizerEditor::drawExportDialog(VisualizerHost& host) {
    const std::string title = std::string(uiText("Export video")) + "###vis-export";
    if (m_exportDialogOpen && !ImGui::IsPopupOpen("###vis-export")) {
        if (m_export.width <= 0) {
            m_export.width = m_canvasWidth;
            m_export.height = m_canvasHeight;
        }
        // Cada apertura parte del rango efectivo: el `In/Out` si lo hay y, si
        // no, de cero al final real del contenido. Conservar aqui un valor
        // viejo exportaria la cola muerta que se acaba de recortar.
        m_export.fromMs = static_cast<float>(exportRangeStartMs());
        m_export.toMs = static_cast<float>(exportRangeEndMs());
        if (m_export.folder.empty())
            m_export.folder = m_storageRoot / "export";
        if (m_export.baseName.empty())
            m_export.baseName = safeStem(m_documentName);
        ImGui::OpenPopup(title.c_str());
    }
    ImGui::SetNextWindowSize(ImVec2(470.0f, 0.0f), ImGuiCond_Appearing);
    centerNextModal();
    if (!ImGui::BeginPopupModal(title.c_str(), nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize)) return;
    // Retirado mientras estaba abierto -al terminar la exportacion, por
    // ejemplo-: se cierra de verdad aqui, que es el unico sitio donde este
    // popup es el actual.
    if (!m_exportDialogOpen) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    if (m_export.running) {
        if(m_exportAudioJob) {
            ImGui::TextUnformatted(uiText("Preparing export audio... You can cancel."));
            const auto& writer=m_exportAudioJob->writer;
            ImGui::ProgressBar(writer.totalFrames() ? float(double(writer.writtenFrames())/writer.totalFrames()) : 0.f,ImVec2(-1,0));
        } else {
        const float ratio = m_export.total > 0
            ? static_cast<float>(m_export.frame) /
              static_cast<float>(m_export.total)
            : 0.0f;
        ImGui::Text("%d / %d", m_export.frame, m_export.total);
        ImGui::ProgressBar(ratio, ImVec2(-1.0f, 0.0f));
        if(m_ffmpeg) {
            if(m_export.frame>=m_export.total)ImGui::TextUnformatted(uiText("Finalizing video file... You can still cancel."));
            else if(m_exportGpuPending)ImGui::TextUnformatted(uiText("Waiting for the GPU frame... You can cancel."));
            else ImGui::Text(uiText("Frames queued for the encoder: %d"),int(m_ffmpeg->queueStats().queuedPackets));
        }
        }
        ImGui::TextDisabled("%s", m_export.folder.u8string().c_str());
        if (ImGui::Button(uiText("Cancel"), ImVec2(130.0f, 0.0f))) {
            cancelExport(host.renderer);
            if (host.renderer) host.renderer->releaseOffscreenFrame();
            // Cancelar tira el temporal y no publica nada. Entregar un video a
            // medias como si fuera el resultado enganaria; lo que si esta
            // garantizado es que la exportacion anterior sigue intacta.
            m_status = uiText("Export cancelled");
        }
        ImGui::EndPopup();
        return;
    }

    ImGui::TextWrapped("%s", uiText(
        "Renders the composition at canvas resolution. It is not a screen "
        "recording: the panel size and anything on top of it do not affect "
        "the result."));
    ImGui::Separator();
    // ffmpeg se busca UNA vez, al abrir el dialogo por primera vez: lanzar un
    // proceso por frame para saber si esta instalado seria absurdo.
    drawExportCompletionOptions();
    const auto sourceWarning=exportSourceWarning(host);
    if(!sourceWarning.empty()) ImGui::TextWrapped("%s",sourceWarning.c_str());
    if (!m_ffmpegProbed) {
        m_ffmpegProbed = true;
        m_ffmpegInfo = probeFfmpeg({});
    }
    const bool webm = m_ffmpegInfo.present;
    int format = static_cast<int>(m_export.format);
    const std::string formatText[] = {
        uiText("MP4 (H.264)"), uiText("PNG sequence"),
        uiText("WebM VP9 (for the web, no transparency)"),
        uiText("MOV ProRes 4444 (keeps transparency)"),
    };
    const char* formatNames[] = {formatText[0].c_str(), formatText[1].c_str(),
                                 formatText[2].c_str(), formatText[3].c_str()};
    const int formatCount = webm ? 4 : 2;
    if (format >= formatCount) {
        // Un .fmlviz guardado con WebM en una maquina que si tenia ffmpeg no
        // puede dejar el dialogo en un formato que aqui no existe.
        format = 0;
        m_export.format = ExportFormat::Mp4;
    }
    if (ImGui::Combo(uiText("Format"), &format, formatNames, formatCount))
        m_export.format = static_cast<ExportFormat>(
            std::clamp(format, 0, formatCount - 1));
    if(host.renderer && (m_export.format==ExportFormat::WebM || m_export.format==ExportFormat::ProRes)) {
        bool responsive=host.renderer->asyncReadbackEnabled();
        if(ImGui::Checkbox(uiText("Responsive GPU transfer"),&responsive))
            host.renderer->setAsyncReadbackEnabled(responsive);
        if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",uiText("Yields while a GPU frame is pending. Turn off to use classic transfer; export speed depends on the GPU."));
    }
    if (!webm) {
        ImGui::TextDisabled("%s", uiText(
            "Install ffmpeg and put it on the PATH to also export WebM -for the "
            "web- and ProRes 4444, which is the only video format here that "
            "keeps transparency."));
    } else {
        ImGui::TextDisabled("%s", m_ffmpegInfo.version.c_str());
        if (m_export.format == ExportFormat::ProRes)
            ImGui::TextDisabled("%s", uiText(
                "Big files: ProRes barely compresses. It is what an editor "
                "expects, not what you upload."));
        else if (m_export.format == ExportFormat::WebM && m_background[3] < 0.999f)
            ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.35f, 1.0f), "%s", uiText(
                "This WebM will NOT keep the transparency: VP9 alpha does not "
                "survive in this ffmpeg. Use ProRes 4444 or the PNG sequence."));
    }
    if (m_export.format == ExportFormat::Mp4 ||
        m_export.format == ExportFormat::WebM) {
        // ProRes no lleva bitrate: lo fija su perfil.
        ImGui::SliderInt(uiText("Bitrate (Mb/s)"), &m_export.bitrateMbps, 1, 60);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", uiText(
                "Uses the H.264 encoder built into Windows. No ffmpeg needed."));
    } else {
        ImGui::TextDisabled("%s", uiText(
            "One PNG per frame. Assemble it with ffmpeg or any editor."));
    }
    int size[2] = {m_export.width, m_export.height};
    if (ImGui::DragInt2(uiText("Resolution"), size, 1.0f, 16, 7680)) {
        m_export.width = std::max(16, size[0]);
        m_export.height = std::max(16, size[1]);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("1x")) {
        m_export.width = m_canvasWidth;
        m_export.height = m_canvasHeight;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("2x")) {
        m_export.width = m_canvasWidth * 2;
        m_export.height = m_canvasHeight * 2;
    }
    ImGui::SliderInt(uiText("Frames per second"), &m_export.fps, 1, 60);
    float range[2] = {m_export.fromMs / 1000.0f, m_export.toMs / 1000.0f};
    if (ImGui::DragFloat2(uiText("Range (s)"), range, 0.1f, 0.0f,
                          static_cast<float>(m_durationMs / 1000.0), "%.2f")) {
        m_export.fromMs = std::max(0.0f, range[0] * 1000.0f);
        m_export.toMs = std::max(m_export.fromMs + 100.0f, range[1] * 1000.0f);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton(uiText("Whole document"))) {
        m_export.fromMs = 0.0f;
        m_export.toMs = static_cast<float>(m_durationMs);
    }
    // Decir cuanto dura lo que va a salir, y de donde sale ese numero. Con
    // `Ajustar al contenido` termina en el ultimo clip activo; con un `In/Out`
    // puesto a mano, donde tu digas.
    ImGui::TextDisabled("%s %s  -  %s", uiText("Will export"),
        formatTime(m_export.toMs - m_export.fromMs).c_str(),
        m_exportRangeSet ? uiText("manual In/Out")
                         : uiText("effective content"));
    std::string base = inputBuffer(m_export.baseName, 128);
    if (ImGui::InputText(uiText("Name"), base.data(), base.size()))
        m_export.baseName = safeStem(std::string(base.c_str()));
    ImGui::TextDisabled("%s", m_export.folder.u8string().c_str());

    const int frames = static_cast<int>(
        (m_export.toMs - m_export.fromMs) * 0.001f *
        static_cast<float>(m_export.fps));
    // Decir cuantos ficheros y cuanto ocupan ANTES de empezar: una secuencia a
    // 60 fps de tres minutos son diez mil PNG, y eso conviene saberlo antes y
    // no a mitad.
    const double megabytes = m_export.format == ExportFormat::Mp4
        // El MP4 sale del bitrate, que es exacto por definicion.
        ? static_cast<double>(frames) / std::max(1, m_export.fps) *
          static_cast<double>(m_export.bitrateMbps) / 8.0
        // Los PNG comprimen; 0.45 es una estimacion, no una promesa.
        : static_cast<double>(frames) * static_cast<double>(m_export.width) *
          m_export.height * 4.0 / (1024.0 * 1024.0) * 0.45;
    ImGui::TextDisabled("%d %s  ~%.0f MB", frames, uiText("frames"), megabytes);
    // Si el nombre esta ocupado se dice AQUI como se va a llamar el fichero,
    // antes de empezar: nadie tiene que descubrir despues que su render
    // anterior sigue donde estaba pero el nuevo se llama de otra forma.
    const std::string extension =
        m_export.format == ExportFormat::Mp4 ? ".mp4" : "";
    const std::filesystem::path planned =
        uniqueExportPath(m_export.folder, m_export.baseName, extension);
    if (planned.filename().u8string() != m_export.baseName + extension) {
        ImGui::TextDisabled("%s %s", uiText("Name taken; it will be saved as"),
                            planned.filename().u8string().c_str());
        // Sustituir el que ya hay se puede, pero no por descuido. Para la
        // secuencia PNG no se ofrece: ahi «reemplazar» seria borrar una carpeta
        // entera de ficheros, y eso no cabe en una casilla.
        if (m_export.format == ExportFormat::Mp4)
            ImGui::Checkbox(uiText("Replace the existing file instead"),
                            &m_exportReplace);
    } else {
        m_exportReplace = false;
    }
    if (m_export.format != ExportFormat::PngSequence) {
        const bool sound = host.renderAudioMix && !m_audioTrackNames.empty() &&
                           (!host.ownAudioReady || host.ownAudioReady());
        ImGui::TextDisabled("%s", sound
            ? uiText("The Audio Master mix goes inside the same file")
            : uiText("No audio loaded: the video will be silent"));
    }
    if (!m_export.error.empty())
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s",
                           m_export.error.c_str());

    ImGui::Separator();
    // Reemplazar exige un si aparte, y ese si lleva la ruta exacta delante:
    // un clic de mas no puede borrar un render.
    const std::filesystem::path exact =
        m_export.folder / (m_export.baseName + ".mp4");
    if (m_confirmReplaceOpen) {
        ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.45f, 1.0f), "%s",
                           uiText("This deletes the file that is already there:"));
        ImGui::TextWrapped("%s", exact.u8string().c_str());
        ImGui::TextDisabled("%s", uiText("It cannot be recovered."));
        if (ImGui::Button(uiText("Replace it"), ImVec2(150.0f, 0.0f))) {
            m_export.replaceTarget = exact;
            m_confirmReplaceOpen = false;
            beginExport(host);
        }
        ImGui::SameLine();
        if (ImGui::Button(uiText("Keep both"), ImVec2(150.0f, 0.0f))) {
            m_exportReplace = false;
            m_export.replaceTarget.clear();
            m_confirmReplaceOpen = false;
            beginExport(host);
        }
        ImGui::SameLine();
        if (ImGui::Button(uiText("Cancel"), ImVec2(110.0f, 0.0f)))
            m_confirmReplaceOpen = false;
        ImGui::EndPopup();
        return;
    }
    ImGui::BeginDisabled(frames <= 0);
    if (ImGui::Button(uiText("Export"), ImVec2(130.0f, 0.0f))) {
        std::error_code ec;
        if (m_exportReplace && m_export.format == ExportFormat::Mp4 &&
            std::filesystem::exists(exact, ec)) {
            m_confirmReplaceOpen = true;
        } else {
            m_export.replaceTarget.clear();
            beginExport(host);
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(uiText("Close"), ImVec2(110.0f, 0.0f))) {
        m_exportDialogOpen = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void VisualizerEditor::beginExport(VisualizerHost& host) {
    if(m_export.running)return;
    m_exportGpuPending=false;m_exportPixels.clear();
    m_exportCompletion.begin();
    m_exportResultOpen=false;
    m_exportResult=ExportResult();
    const uint64_t frameBytes=uint64_t(m_export.width>0?m_export.width:m_canvasWidth)*
        uint64_t(m_export.height>0?m_export.height:m_canvasHeight)*4;
    if((m_export.format==ExportFormat::WebM || m_export.format==ExportFormat::ProRes) && frameBytes>128ull*1024*1024) {
        m_export.error=uiText("This resolution exceeds the encoder frame budget. Choose a smaller output size.");
        m_status=m_export.error;m_exportCompletion.cancel();return;
    }
    static std::atomic<unsigned long long> exportSerial{0};
    const auto exportTag=".exportando-"+std::to_string(GetCurrentProcessId())+"-"+
        std::to_string(GetTickCount64())+"-"+std::to_string(++exportSerial);
    const auto sourceWarning=exportSourceWarning(host);
    if(!sourceWarning.empty()) {
        m_export.error=sourceWarning;m_status=sourceWarning;m_exportCompletion.cancel();return;
    }
    m_exportVideoStalls = 0;
    // Exportar mueve el cabezal fotograma a fotograma. Si la cancion sigue
    // sonando, el reloj del audio pelea con el del exportador y ademas suena
    // mientras se renderiza, que es lo primero que se nota.
    if (host.playing && host.playing() && host.togglePlay) host.togglePlay();
    // Los fotogramas se recuentan aqui y no se heredan del dialogo: este
    // arranque tambien se llega desde la confirmacion de reemplazo, y un
    // numero calculado en otro sitio es un numero que se puede quedar viejo.
    const int frames = static_cast<int>(
        (m_export.toMs - m_export.fromMs) * 0.001f *
        static_cast<float>(m_export.fps));
    if (frames <= 0) return;
    {
        std::error_code ec;
        std::filesystem::create_directories(m_export.folder, ec);
        if (ec) {
            m_export.error = uiText("Could not create the destination folder");
        } else if (m_export.format == ExportFormat::Mp4) {
            Mp4Settings settings;
            settings.width = m_export.width;
            settings.height = m_export.height;
            settings.fps = m_export.fps;
            settings.bitrate = m_export.bitrateMbps * 1000000;
            // El audio del documento va DENTRO del mismo fichero. Entregar un
            // video mudo y pedirle al usuario que le pegue el sonido en otro
            // programa no es exportar: es dejar el trabajo a medias.
            m_export.wantsAudio = host.renderAudioMix && !m_audioTrackNames.empty() &&
                                  (!host.ownAudioReady || host.ownAudioReady());
            if (m_export.wantsAudio) {
                settings.audioChannels = host.audioChannels ? host.audioChannels() : 2;
                settings.audioSampleRate =
                    host.audioSampleRate ? host.audioSampleRate() : 48000;
            }
            // Se escribe en un temporal. El fichero definitivo no existe hasta
            // que el video esta cerrado, comprobado y completo.
            m_export.tempPath =
                m_export.folder / (m_export.baseName + exportTag + ".mp4");
            std::filesystem::remove(m_export.tempPath, ec);
            m_mp4 = std::make_unique<Mp4Writer>();
            std::string error;
            if (!m_mp4->open(m_export.tempPath, settings, error)) {
                m_export.error = error;
                m_mp4.reset();
            } else {
                // El codificador puede redondear a par: si el lienzo era impar,
                // el fotograma que se le entregue tiene que medir lo que el
                // espera y no lo que se pidio.
                m_export.width = settings.width & ~1;
                m_export.height = settings.height & ~1;
                // Si el sistema no trae codificador AAC el video sale mudo,
                // pero sale. Se anota para poder decirlo al terminar.
                m_export.wantsAudio = m_mp4->hasAudioStream();
                m_export.audioFrames = 0;
                m_export.error.clear();
                m_export.frame = 0;
                m_export.total = frames;
                m_export.running = true;
                m_status = uiText("Exporting...");
            }
        } else if (m_export.format == ExportFormat::WebM ||
                   m_export.format == ExportFormat::ProRes) {
            const bool prores = m_export.format == ExportFormat::ProRes;
            m_export.tempPath = m_export.folder /
                (m_export.baseName + exportTag + (prores ? ".mov" : ".webm"));
            std::filesystem::remove(m_export.tempPath, ec);
            m_export.frame=0;m_export.total=frames;m_export.audioFrames=0;
            if(beginExportAudioFile(host)) {
                m_export.running=true;m_status=uiText("Preparing export audio... You can cancel.");
            } else if(m_export.error.empty()) {
                m_export.running=startFfmpegExport();
            }
            if(!m_export.running){cancelExport(host.renderer);m_status=m_export.error;}
        } else {
            // Cada secuencia PNG en su propia carpeta: asi no se mezclan los
            // fotogramas de dos intentos ni se pisan los del anterior.
            m_export.finalPath =
                uniqueExportPath(m_export.folder, m_export.baseName, "");
            std::filesystem::create_directories(m_export.finalPath, ec);
            if (ec) {
                m_export.error = uiText("Could not create the destination folder");
            } else {
                m_export.error.clear();
                m_export.frame = 0;
                m_export.total = frames;
                m_export.running = true;
                m_status = uiText("Exporting...");
            }
        }
    }
}

// GUARDAR UN FOTOGRAMA EN EL STAGE. Se compone el instante del cabezal a
// la resolucion del lienzo -el mismo camino que la exportacion, con su
// alfa recta- y se le da al host, que es quien sabe donde vive el mod.
bool VisualizerEditor::saveFrameToStage(VisualizerHost& host) {
    if (!host.saveFrameToStage || !host.renderer) {
        m_status = uiText("The stage writer is unavailable");
        return false;
    }
    std::string stem = safeStem(m_stageSaveName.data());
    if (stem.empty()) stem = "visualizer";
    std::string sourceError;
    if(!prepareGameplayExport(host,m_playheadMs,sourceError)) {
        m_status=sourceError.empty() ? uiText("Could not render the frame") : sourceError;return false;
    }
    const std::string priorExportError=m_export.error;
    const bool sourceReady=syncVideoLayersAt(host,m_playheadMs,false,true);
    sourceError=m_export.error;m_export.error=priorExportError;
    if(!sourceReady) {m_status=sourceError;return false;}
    std::vector<unsigned char> rgba;
    if (!renderFrameRgba(host, m_playheadMs, m_canvasWidth, m_canvasHeight, rgba) ||
        rgba.size() != static_cast<std::size_t>(m_canvasWidth) * m_canvasHeight * 4) {
        m_status = uiText("Could not render the frame");
        return false;
    }
    std::error_code ec;
    const fs::path folder = m_storageRoot / "stage-frames";
    fs::create_directories(folder, ec);
    const fs::path png = folder / (stem + ".png");
    if (!stbi_write_png(png.u8string().c_str(), m_canvasWidth, m_canvasHeight, 4,
                        rgba.data(), m_canvasWidth * 4)) {
        m_status = uiText("Could not write the frame");
        return false;
    }
    std::string error;
    if (!host.saveFrameToStage(png.u8string(), m_canvasWidth, m_canvasHeight, stem,
                               m_sourceStageId, m_stageSaveCover, m_stageSaveXml, error)) {
        m_status = std::string(uiText("Could not save the frame into the stage")) +
                   (error.empty() ? std::string() : ": " + error);
        return false;
    }
    m_status = std::string(uiText("Frame saved into the stage as")) + " images/visualizer/" + stem + ".png";
    return true;
}

void VisualizerEditor::drawStageSaveDialog(VisualizerHost& host) {
    const std::string title = uiWindowTitle("Save frame into the stage", "viz-stage-save");
    if (m_stageSaveOpen && !ImGui::IsPopupOpen(title.c_str())) ImGui::OpenPopup(title.c_str());
    centerNextModal(460.0f);
    if (!ImGui::BeginPopupModal(title.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextWrapped("%s", uiText(
        "The frame at the playhead is written into the mod as images/visualizer/<name>.png "
        "and added as a sprite to the stage open in the stage editor, or to the source song's stage."));
    ImGui::InputText(uiText("Name"), m_stageSaveName.data(), m_stageSaveName.size());
    if (ImGui::RadioButton(uiText("Cover the camera (fixed background)"), m_stageSaveCover)) m_stageSaveCover = true;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", uiText("scroll 0 and zoomfactor 0: it stays glued to the screen whatever the camera does."));
    if (ImGui::RadioButton(uiText("In the world, where the camera starts"), !m_stageSaveCover)) m_stageSaveCover = false;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", uiText("Centred on the stage's starting camera point; it scrolls with the scenery."));
    ImGui::Checkbox(uiText("Also save the stage XML now"), &m_stageSaveXml);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", uiText("Off, the sprite stays as a draft in the stage editor until you save the scene."));
    ImGui::TextDisabled("%s %s", uiText("Playhead"), formatTime(m_playheadMs).c_str());
    if (ImGui::Button(uiText("Save"), ImVec2(120.0f, 0.0f))) {
        saveFrameToStage(host);
        m_stageSaveOpen = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button(uiText("Cancel"), ImVec2(120.0f, 0.0f))) {
        m_stageSaveOpen = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void VisualizerEditor::drawSaveDialogs() {
    // Cerrar con cambios sin guardar. Esta pregunta solo tiene sentido porque
    // el documento ya no se guarda solo: si se guardara, «descartar» no
    // descartaria nada y preguntarlo seria teatro.
    const std::string closeTitle =
        std::string(uiText("Unsaved changes")) + "###vis-close";
    if (m_closeRequested && !ImGui::IsPopupOpen("###vis-close"))
        ImGui::OpenPopup(closeTitle.c_str());
    centerNextModal();
    if (ImGui::BeginPopupModal(closeTitle.c_str(), nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted(m_documentName.c_str());
        ImGui::TextDisabled("%s", uiText(
            "has changes that are not in the file yet."));
        ImGui::Separator();
        if (ImGui::Button(uiText("Save and close"), ImVec2(150.0f, 0.0f))) {
            if (saveProject()) m_open = false;
            m_closeRequested = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(uiText("Close without saving"), ImVec2(180.0f, 0.0f))) {
            // La copia de recuperacion SE QUEDA. Cerrar sin guardar es una
            // decision sobre el documento, no una orden de destruir el
            // trabajo: al volver se te ofrece recuperarlo.
            if(writeAutosave()) {
                m_dirty=false;m_open=false;m_closeRequested=false;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button(uiText("Cancel"), ImVec2(90.0f, 0.0f))) {
            m_closeRequested = false;
            ImGui::CloseCurrentPopup();
        }
        if(!m_status.empty())ImGui::TextWrapped("%s",m_status.c_str());
        ImGui::EndPopup();
    }

    // Recuperacion. Se comprueba UNA vez por documento abierto, no por frame:
    // preguntarle al disco sesenta veces por segundo para dar la misma
    // respuesta es trabajo tirado.
    const std::string recoverTitle =
        std::string(uiText("Recover unsaved work")) + "###vis-recover";
    if (m_recoveryPending && !m_recoveryOffered) {
        m_recoveryOffered = true;
        ImGui::OpenPopup(recoverTitle.c_str());
    }
    centerNextModal();
    if (ImGui::BeginPopupModal(recoverTitle.c_str(), nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("%s", uiText(
            "There is a recovery copy newer than the saved document. It is "
            "what you had when the editor was last closed or interrupted."));
        ImGui::Separator();
        if (ImGui::Button(uiText("Recover"), ImVec2(130.0f, 0.0f))) {
            if(restoreFrom(autosavePath())) {
                m_recoveryPending=false;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button(uiText("Keep the saved one"), ImVec2(170.0f, 0.0f))) {
            discardAutosave();
            m_recoveryPending = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void VisualizerEditor::draw(VisualizerHost& host) {
    if (!m_open) return;
    m_editorialEscConsumed=false;finishEditorialGesture();
    ParameterAudioScope parameterAudioScope(*this,host);
    if (m_postprocessFailed) m_status="No se pudo renderizar un filtro o aislar su objeto. Revisa el efecto y la memoria grafica.";
    m_postprocessFailed=false;
    m_layerPostContexts.clear();
    m_effectBrowserVisible=false;
    pollDocumentDialog();
    syncContext(host);
    updateEditorSourceBounds(host);
    stepCompoundBake(host);
    if (!m_welcomeVisible) {
        syncVideoLayers(host);
        syncVideoAudio(host);
        syncTextLayers(host);
        syncLooseSheets(host);
    } else if (host.playing && host.playing() && host.togglePlay) host.togglePlay();

    // Antes de dibujar nada: si el documento usa la fuente de gameplay, el
    // reloj del Preview tiene que ir con el nuestro. Se comprueba cada frame
    // porque la capa puede aparecer, ocultarse o borrarse en cualquier momento,
    // y dejar el Preview corriendo cuando ya no se usa seria gastar trabajo en
    // una imagen que nadie mira.
    if (host.driveGameplaySource) {
        bool usesGameplay = false;
        for (const Layer& layer : m_layers) {
            if (!layer.visible) continue;
            if (layer.type == LayerType::Gameplay) {
                usesGameplay = true;
                break;
            }
        }
        if (usesGameplay)
            host.driveGameplaySource(host.playing && host.playing(),
                                     host.positionMs ? host.positionMs() : 0.0);
    }

    // El cabezal se para al llegar al final. Seguir contando mas alla del
    // documento no reproduce nada -no hay contenido ahi- pero deja la barra
    // corriendo y el boton diciendo «pausa», que hace pensar que sigue pasando
    // algo. Y con el reloj propio -sin audio cargado- no habia nada que lo
    // parase: contaba hasta que alguien lo tocara.
    if (host.playing && host.playing() && host.positionMs && host.togglePlay &&
        host.positionMs() >= m_durationMs - 0.5) {
        host.togglePlay();
        if (host.seek) seekTimeline(host,m_durationMs);
    }

    ImGui::SetNextWindowPos(ImVec2(55.0f, 52.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(1420.0f, 820.0f), ImGuiCond_FirstUseEver);
    if (m_focusRequested) {
        ImGui::SetNextWindowFocus();
        m_focusRequested = false;
    }
    // El titulo dice QUE editas y si esta guardado. Un editor que no distingue
    // ambas cosas en el marco te obliga a recordarlas tu.
    const std::string title = std::string(uiText("Visualizer")) + " - " +
        (m_documentName.empty() ? std::string(uiText("Untitled")) : m_documentName) +
        (m_dirty ? " *" : "") + "###fml-visualizer";
    bool open = m_open;
    // La piel se empuja ANTES de Begin -si no, el fondo y el redondeo de la
    // ventana no la ven- y se devuelve despues de End. Todo lo que se pinte en
    // medio es del plugin; el resto de FML conserva el suyo.
    const Skin skin = pushSkin();
    // `NoDocking`: el visualizador es lo unico que NO se acopla al dockspace.
    // El resto de FML son paneles de un mismo espacio de trabajo y ahi acoplar
    // ayuda; este es una herramienta aparte que se coloca y se dimensiona a
    // mano -a menudo sobre los demas-, y que se enganche al arrimarlo a un
    // borde es justo lo que estorba.
    if (!ImGui::Begin(title.c_str(), &open,
                      ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoDocking)) {
        ImGui::End();
        popSkin(skin);
        m_open = open;
        return;
    }
    // Cerrar con cambios pendientes abre la pregunta en vez de cerrar. La
    // ventana sigue viva hasta que decidas: cancelar tiene que poder devolverte
    // exactamente donde estabas.
    if (!open && m_dirty) {
        open = true;
        m_closeRequested = true;
    }
    m_open = open;
    if (m_welcomeVisible) {
        drawWelcome(host);
        drawSaveDialogs();
        ImGui::End(); popSkin(skin); return;
    }
    drawToolbar(host);
    drawAdvancedIntro();
    // Cierre del gesto: si algo cambio y el raton ya no esta pulsado, la accion
    // termino y merece su paso de deshacer. Serializar aqui cuesta una vez por
    // accion, no una por frame.
    if (m_changedSinceSnapshot && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        // Si el gesto fue mover o recortar la barra de un efecto, cabe en un
        // comando; si no, foto. Esto corre ANTES de que el timeline cierre el
        // arrastre, asi que la barra todavia tiene su valor final: es el sitio
        // exacto donde el gesto ya termino y aun se sabe de que iba.
        if (!pushPendingTimeEdit()) pushUndoSnapshot(m_pendingLabel);
        m_changedSinceSnapshot = false;
        m_pendingLabel.clear();
    }
    // Atajos. Solo con el visualizador enfocado y nunca mientras se escribe o
    // se arrastra un control: Supr tiene que borrar la capa, pero no mientras
    // la estas renombrando.
    const ImGuiIO& io = ImGui::GetIO();
    const bool busy = io.WantTextInput || ImGui::IsAnyItemActive();
    if (!busy && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
        const bool effectSelected = selectedEffect() != nullptr;
        if(!effectSelected && m_selected>=0 && ImGui::IsKeyPressed(ImGuiKey_F2,false))
            requestLayerRename(m_layers[m_selected].id);
        // Un fotograma con las flechas, diez con Shift. Es lo que hace falta
        // para cuadrar un efecto contra un golpe: a ojo y con el raton no se
        // acierta un cuadro de 1/60 de segundo.
        if (viz::visualArrowAction(m_keyboardArea,true,io.KeyAlt,false)==viz::VisualArrowAction::Seek) {
            const double frame = m_export.fps > 0
                ? 1000.0 / static_cast<double>(m_export.fps) : 1000.0 / 60.0;
            const double step = io.KeyShift ? frame * 10.0 : frame;
            const double at = host.positionMs ? host.positionMs() : 0.0;
            if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, true) && host.seek)
                seekTimeline(host,std::clamp(at + step, 0.0, m_durationMs));
            if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true) && host.seek)
                seekTimeline(host,std::clamp(at - step, 0.0, m_durationMs));
        }
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
            if(io.KeyShift) requestDocumentSaveAs(); else saveProject();
        }
        // Las vistas del avanzado con las teclas de FL: F7 piano roll, F9
        // mezclador; F8 y F10 para las otras dos pestanas.
        if (m_advancedView && !io.KeyCtrl && !io.KeyAlt) {
            if (ImGui::IsKeyPressed(ImGuiKey_F7, false)) m_advancedPane=0;
            if (ImGui::IsKeyPressed(ImGuiKey_F8, false)) m_advancedPane=1;
            if (ImGui::IsKeyPressed(ImGuiKey_F10, false)) m_advancedPane=2;
            if (ImGui::IsKeyPressed(ImGuiKey_F9, false)) m_advancedPane=3;
        }
        if (io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Z, false)) redo();
        else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) undo();
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) redo();
        // Pattern editing must never accidentally cut/delete a video layer.
        if (m_keyboardArea!=viz::VisualKeyArea::Patterns && m_keyboardArea!=viz::VisualKeyArea::PatternRoll && m_keyboardArea!=viz::VisualKeyArea::Curves) {
        const bool block=!m_multiLayers.empty() || !m_multiEffects.empty();
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_X, false)) {
            if(block) {editTimelineBlock(PatternEdit::Copy,m_playheadMs);deleteMultiSelection();}
            else if (effectSelected) { copySelectedEffect(); deleteSelectedEffect(); }
            else cutSelected();
        }
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C, false)) {
            if(block) editTimelineBlock(PatternEdit::Copy,m_playheadMs);
            else if (effectSelected) copySelectedEffect(); else copySelected();
        }
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V, false)) {
            const float at = static_cast<float>(
                host.positionMs ? host.positionMs() : 0.0);
            if(!m_timelineClipboardLayers.empty() || !m_timelineClipboardEffects.empty()) editTimelineBlock(PatternEdit::Paste,at);
            else if (m_hasClipboardEffect &&
                (effectSelected || !m_hasClipboardLayer)) pasteEffectAt(at);
            else pasteCopiedAt(at);
        }
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D, false)) {
            if(block) editTimelineBlock(PatternEdit::Duplicate,m_playheadMs);
            else if (effectSelected) duplicateSelectedEffect();
            else duplicateSelected();
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
            if (!m_selectedKeys.empty()) {
                // Con claves seleccionadas, Supr borra las claves. Es lo que
                // el ojo espera: lo blanco es lo que se va.
                deleteSelectedKeys();
            } else if (m_selectedMarker >= 0 &&
                m_selectedMarker < static_cast<int>(m_markers.size())) {
                m_markers.erase(m_markers.begin() + m_selectedMarker);
                m_selectedMarker = -1;
                m_markerDrag = -1;
                markDirty();
            } else if (!m_multiLayers.empty() || !m_multiEffects.empty()) {
                // Con un grupo seleccionado, Supr borra el grupo. Antes borraba
                // solo lo que el inspector ensenaba, que era el primero del
                // cuadro: el resto se quedaba y parecia que el cuadro no
                // habia seleccionado nada.
                deleteMultiSelection();
            } else if (effectSelected) {
                deleteSelectedEffect();
            } else {
                removeSelected();
            }
        }
        // Escape suelta la seleccion. Es lo que todo el mundo pulsa.
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)&&!m_editorialEscConsumed) {selectLayer(-1);if(m_tool==Tool::Cut||m_tool==Tool::Slip||m_tool==Tool::Roll)m_tool=Tool::Select;m_cutAudition={};}
        // Inicio y Fin. Volver al principio arrastrando el cabezal por una
        // cancion de tres minutos es el tipo de trabajo que un atajo borra.
        if (ImGui::IsKeyPressed(ImGuiKey_Home, false) && host.seek)
            seekTimeline(host,0.0);
        if (ImGui::IsKeyPressed(ImGuiKey_End, false) && host.seek)
            seekTimeline(host,m_durationMs);
        // Las teclas de un editor de video: V selecciona, C corta, S parte por
        // el cabezal, Q y W recortan entrada y salida.
        if (ImGui::IsKeyPressed(ImGuiKey_V, false) && !io.KeyCtrl)
            m_tool = Tool::Select;
        if (ImGui::IsKeyPressed(ImGuiKey_C, false) && !io.KeyCtrl)
            m_tool = Tool::Cut;
        if (ImGui::IsKeyPressed(ImGuiKey_H, false) && !io.KeyCtrl)
            m_tool = Tool::Hand;
        if (ImGui::IsKeyPressed(ImGuiKey_Z, false) && !io.KeyCtrl)
            m_tool = Tool::Zoom;
        if(ImGui::IsKeyPressed(ImGuiKey_Y,false)&&!io.KeyCtrl)m_tool=Tool::Slip;
        if(ImGui::IsKeyPressed(ImGuiKey_R,false)&&!io.KeyCtrl)m_tool=Tool::Roll;
        if (ImGui::IsKeyPressed(ImGuiKey_M, false) && !io.KeyCtrl)
            addMarker(static_cast<float>(
                host.positionMs ? host.positionMs() : 0.0));
        if (ImGui::IsKeyPressed(ImGuiKey_S, false) && !io.KeyCtrl)
            splitLayerAt(m_selected, static_cast<float>(
                host.positionMs ? host.positionMs() : 0.0));
        if (ImGui::IsKeyPressed(ImGuiKey_Q, false))
            trimSelectedTo(static_cast<float>(
                host.positionMs ? host.positionMs() : 0.0), true);
        if (ImGui::IsKeyPressed(ImGuiKey_W, false) && !io.KeyCtrl)
            trimSelectedTo(static_cast<float>(
                host.positionMs ? host.positionMs() : 0.0), false);
        // I y O marcan entrada y salida de exportacion, como en cualquier
        // editor de video. Shift+X las olvida y se vuelve al contenido entero.
        if (ImGui::IsKeyPressed(ImGuiKey_I, false) && !io.KeyCtrl) {
            m_exportInMs = std::max(0.0f, static_cast<float>(
                host.positionMs ? host.positionMs() : 0.0));
            if (!m_exportRangeSet || m_exportOutMs <= m_exportInMs + 100.0f)
                m_exportOutMs = static_cast<float>(m_durationMs);
            m_exportRangeSet = true;
            markDirty();
        }
        if (ImGui::IsKeyPressed(ImGuiKey_O, false) && !io.KeyCtrl) {
            m_exportOutMs = std::max(100.0f, static_cast<float>(
                host.positionMs ? host.positionMs() : 0.0));
            if (!m_exportRangeSet || m_exportInMs >= m_exportOutMs - 100.0f)
                m_exportInMs = 0.0f;
            m_exportRangeSet = true;
            markDirty();
        }
        if (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_X, false) &&
            m_exportRangeSet) {
            m_exportRangeSet = false;
            markDirty();
            m_status = uiText("Export range cleared");
        }
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Space, false) && host.togglePlay)
            host.togglePlay();
    }

    if (m_advancedView) {
        drawAdvancedWorkspace(host);
    } else {
    const float splitAvailable=std::max(1.0f,ImGui::GetContentRegionAvail().y-6-ImGui::GetStyle().ItemSpacing.y*2);
    const float workspaceHeight=viz::workspacePaneHeight(splitAvailable,m_basicWorkspaceSplit,220,150);
    drawBasicWorkspace(host,workspaceHeight);
    drawWorkspaceDivider("##basic-workspace-divider",splitAvailable,workspaceHeight,m_basicWorkspaceSplit);
    drawTimeline(host);
    }
    drawDetachedMonitor(host);
    drawMidiImport(host);
    drawAudioGeneration(host);
    drawResourceReview(host);
    drawStageSaveDialog(host);
    // Copia de recuperacion, NO el documento. Es lo que hace que la pregunta
    // al cerrar signifique algo: descartar descarta de verdad, y aun asi un
    // corte de luz no se lleva el trabajo.
    if (m_dirty && ImGui::GetTime() - m_lastChangeAt > 2.0 &&
        ImGui::GetTime() - m_lastAutosaveAt > 15.0) writeAutosave();
    drawSaveDialogs();
    stepExport(host);
    drawExportDialog(host);
    drawExportResultDialog(host);
    drawPresetWizard();
    drawKeyTimingDialog();
    drawPasteAttributesDialog();
    drawPreciseEditDialog();
    drawMediaSourcePreview(host);
    drawLayerRenameDialog();
    drawGroupDialog();
    drawEffectCurveDialog(host);
    // Sin audio y sin haberlo preguntado todavia: se pregunta. Es la primera
    // decision del documento, no algo que herede de lo que hubiera abierto.
    if (!m_audioAttempted) {
        m_audioAttempted = true;
        // Lo IMPORTADO cuenta igual que una cancion elegida. Sin esta primera
        // condicion, importar -que limpia `m_audioSongId` a proposito- caia al
        // `else`, volvia a abrir el selector y no cargaba nada: parecia que el
        // programa insistia en que escogieras algo del mod.
        if (!m_audioImported.empty() || !m_audioSongId.empty())
            applyDocumentAudio(host);
        else if (!(host.ownAudioReady && host.ownAudioReady()))
            m_audioPickerOpen = true;
        // El arranque de un documento recien abierto se consume aqui, cargue
        // banco o no: si no tiene audio, el reloj propio tambien vuelve a cero.
        if (m_transportRestart) {
            m_transportRestart = false;
            if (host.playing && host.playing() && host.togglePlay) host.togglePlay();
            if (host.seek) seekTimeline(host,0.0);
        }
    }
    drawAudioPicker(host);
    ImGui::End();
    popSkin(skin);
}

}  // namespace fml
