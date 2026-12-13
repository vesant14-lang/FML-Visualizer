// fml_app — Donde se coloca un frame de atlas en una vista previa.
//
// Habia DOS colocaciones distintas para lo mismo. El visor de personaje ancla
// el encuadre al frame 0 del ATLAS -porque Flixel congela `origin` al asignar
// el atlas y no vuelve a centrar al cambiar de frame (`FlxSprite.loadGraphic`
// -> `updateHitbox`)-, mientras que la vista previa del importador de Psych
// encuadraba con el frame mas grande de la animacion elegida. El resultado:
// el mismo personaje aparecia en un sitio en el visor y en otro en el
// importador, y el offset que uno juzgaba no era el que el otro ensenaba.
//
// Esto es esa colocacion, una sola vez, para que las dos vistas no puedan
// separarse otra vez. Es geometria pura: no toca ImGui ni el proyecto abierto.
#pragma once

#include "../fml_core/Model.hpp"
#include "../fml_formats/SparrowAtlas.hpp"

#include "../../third_party/imgui/imgui.h"

#include <algorithm>
#include <cmath>

namespace fml {

// Escala «de pixel entero» para el modo nitido: por encima de 1 se baja al
// entero, por debajo se sube a 1/N. Cualquier otra escala interpola y un pixel
// art se ve sucio.
inline float pixelSnappedPreviewScale(float fit) {
    fit = std::max(0.001f, fit);
    if (fit >= 1.0f) return std::max(1.0f, std::floor(fit));
    return 1.0f / std::max(1.0f, std::ceil(1.0f / fit));
}

struct MountedPreviewPlacement {
    float  scale = 1.0f;
    ImVec2 anchor;      // el origen que conserva el motor
    ImVec2 contentAt;   // esquina del frame completo, ya con el offset restado
};

// Camera fit is separate from Flixel's stable sprite origin. Include every
// animation/offset in one envelope; never recenter on the current frame.
struct PreviewBounds {
    float left = 0, top = 0, right = 0, bottom = 0;
    void include(float x, float y) {
        left = std::min(left, x); top = std::min(top, y);
        right = std::max(right, x); bottom = std::max(bottom, y);
    }
};
inline MountedPreviewPlacement fitPreviewBounds(const ImVec2& origin, const ImVec2& canvas,
        const PreviewBounds& bounds, float contentLeft, float contentTop, bool pixelPerfect,
        float zoom = 1.0f, ImVec2 pan = ImVec2(), float padding = 16.0f) {
    const float w = std::max(1.0f, bounds.right - bounds.left);
    const float h = std::max(1.0f, bounds.bottom - bounds.top);
    padding = std::max(0.0f, padding);
    float scale = std::max(.001f, std::min(std::max(1.0f, canvas.x - 2 * padding) / w,
                                          std::max(1.0f, canvas.y - 2 * padding) / h) * zoom);
    if (pixelPerfect) scale = pixelSnappedPreviewScale(scale);
    MountedPreviewPlacement result;
    result.scale = scale;
    result.anchor = ImVec2(origin.x + (canvas.x - w * scale) * .5f - bounds.left * scale + pan.x,
                           origin.y + (canvas.y - h * scale) * .5f - bounds.top * scale + pan.y);
    result.contentAt = ImVec2(result.anchor.x + contentLeft * scale, result.anchor.y + contentTop * scale);
    return result;
}

// `contentWidth/Height` son los del frame ANCLA (el 0 del atlas), no los del
// frame que toca dibujar: el encuadre tiene que ser fijo mientras la animacion
// corre, o el personaje pega un salto en cada cambio de tamano de frame.
inline MountedPreviewPlacement fitMountedPreview(const ImVec2& origin,
                                                 const ImVec2& canvas,
                                                 float contentWidth,
                                                 float contentHeight,
                                                 const Vec2& animationOffset,
                                                 bool pixelPerfect,
                                                 float zoom,
                                                 float panX,
                                                 float panY) {
    contentWidth = std::max(1.0f, contentWidth);
    contentHeight = std::max(1.0f, contentHeight);
    // El ancla representa el origen que conserva Codename. El rectangulo del
    // frame se desplaza por frameOffset, pero el autoencuadre incluye ambos:
    // asi un offset grande nunca corta el personaje ni esconde su referencia.
    const float contentLeft = -contentWidth * 0.5f - animationOffset.x;
    const float contentTop = -contentHeight * 0.5f - animationOffset.y;
    // El ENCUADRE se calcula sin el offset de la animacion, solo con la caja
    // del ancla. El offset es de cada animacion (`frameOffset` en Codename), y
    // meterlo aqui hacia que la vista se recentrara al cambiar de animacion: el
    // personaje pegaba un salto que no existe ni en el juego ni en el GIF, donde
    // el lienzo es comun. Ahora el sprite se mueve dentro de un encuadre fijo,
    // que es justo lo que se quiere ver.
    const float anchorLeft = -contentWidth * 0.5f;
    const float anchorTop = -contentHeight * 0.5f;
    const float boundsLeft = std::min(0.0f, anchorLeft);
    const float boundsTop = std::min(0.0f, anchorTop);
    const float boundsRight = std::max(0.0f, anchorLeft + contentWidth);
    const float boundsBottom = std::max(0.0f, anchorTop + contentHeight);
    const float boundsWidth = std::max(1.0f, boundsRight - boundsLeft);
    const float boundsHeight = std::max(1.0f, boundsBottom - boundsTop);
    const float fit = std::min((canvas.x - 32.0f) / boundsWidth,
                               (canvas.y - 32.0f) / boundsHeight);
    const float requestedScale = std::max(0.001f, fit * zoom);
    const float scale = pixelPerfect ? pixelSnappedPreviewScale(requestedScale)
                                     : requestedScale;
    MountedPreviewPlacement result;
    result.scale = scale;
    result.anchor = ImVec2(
        origin.x + (canvas.x - boundsWidth * scale) * 0.5f -
            boundsLeft * scale + panX,
        origin.y + (canvas.y - boundsHeight * scale) * 0.5f -
            boundsTop * scale + panY);
    result.contentAt = ImVec2(result.anchor.x + contentLeft * scale,
                              result.anchor.y + contentTop * scale);
    return result;
}

// El frame ya colocado: donde va y con que UV. `straighten` desrota un frame
// que el packer guardo girado; sin eso la vista previa miente sobre lo que el
// juego dibuja.
struct PlacedPreviewFrame {
    ImVec2 p0, p1;                 // rectangulo en pantalla
    ImVec2 uv[4];                  // esquinas: tl, tr, br, bl (ya volteadas)
    bool   quad = false;           // true = hay que dibujarlo con AddImageQuad
    ImVec2 fullAt;                 // esquina del frame completo, para la caja
    float  fullW = 0.0f, fullH = 0.0f;
};

inline PlacedPreviewFrame placePreviewFrame(const AtlasFrame& frame,
                                            const MountedPreviewPlacement& placement,
                                            bool flipX, bool flipY,
                                            bool straighten,
                                            int textureWidth, int textureHeight) {
    PlacedPreviewFrame out;
    const float scale = placement.scale;
    const float fullWidth = static_cast<float>(frame.frameW > 0 ? frame.frameW : frame.w);
    const float fullHeight = static_cast<float>(frame.frameH > 0 ? frame.frameH : frame.h);
    out.fullAt = placement.contentAt;
    out.fullW = fullWidth;
    out.fullH = fullHeight;

    // Con `rotated`, lo que se VE tiene el ancho y el alto cambiados respecto al
    // rect del atlas (FlxAtlasFrames.hx:281-282). Todo lo que sigue -recorte,
    // volteo, caja- se mide sobre lo que se ve, no sobre lo guardado.
    const bool turn = frame.rotated && straighten;
    const float shownW = static_cast<float>(turn ? frame.h : frame.w);
    const float shownH = static_cast<float>(turn ? frame.w : frame.h);
    float logicalTrimX = static_cast<float>(-frame.frameX);
    float logicalTrimY = static_cast<float>(-frame.frameY);
    if (flipX) logicalTrimX = fullWidth - logicalTrimX - shownW;
    if (flipY) logicalTrimY = fullHeight - logicalTrimY - shownH;
    out.p0 = ImVec2(placement.contentAt.x + logicalTrimX * scale,
                    placement.contentAt.y + logicalTrimY * scale);
    out.p1 = ImVec2(out.p0.x + shownW * scale, out.p0.y + shownH * scale);

    const float width = static_cast<float>(std::max(1, textureWidth));
    const float height = static_cast<float>(std::max(1, textureHeight));
    const float u0 = static_cast<float>(frame.x) / width;
    const float v0 = static_cast<float>(frame.y) / height;
    const float u1 = static_cast<float>(frame.x + frame.w) / width;
    const float v1 = static_cast<float>(frame.y + frame.h) / height;
    if (turn) {
        // Las esquinas van una posicion corridas: lo que se ve arriba a la
        // izquierda es la esquina de arriba a la DERECHA del atlas. Es el mismo
        // giro de Scene.cpp, aqui escrito en UV porque ImGui no rota imagenes.
        ImVec2 tl(u1, v0), tr(u1, v1), br(u0, v1), bl(u0, v0);
        if (flipX) { std::swap(tl, tr); std::swap(bl, br); }
        if (flipY) { std::swap(tl, bl); std::swap(tr, br); }
        out.uv[0] = tl; out.uv[1] = tr; out.uv[2] = br; out.uv[3] = bl;
        out.quad = true;
    } else {
        const ImVec2 a(flipX ? u1 : u0, flipY ? v1 : v0);
        const ImVec2 b(flipX ? u0 : u1, flipY ? v0 : v1);
        out.uv[0] = a;
        out.uv[1] = ImVec2(b.x, a.y);
        out.uv[2] = b;
        out.uv[3] = ImVec2(a.x, b.y);
        out.quad = false;
    }
    return out;
}

}  // namespace fml
