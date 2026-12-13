// Regresion visual minima del renderer.
//
// Los checks de gameplay prueban geometria y los de shader prueban GLSL, pero
// ninguno miraba los pixeles que salen de ambos juntos. Eso permitio publicar
// una build donde un uniform interno quedaba sobrescrito con (0,0): cada
// CustomShader muestreaba siempre la esquina superior izquierda y la escena
// acababa negra o de un solo color mientras toda la suite seguia verde.
//
// Este arnes crea un contexto OpenGL oculto, sube cuatro bandas de color y las
// atraviesa por el mismo #pragma header y la misma ruta de sprite shader que la
// preview. No depende de ningun mod ni de una captura externa: los cuatro
// colores son la referencia y se comprueban en el framebuffer real.
#include "../fml_render/GlRenderer.hpp"
#include "../fml_render/ShaderLibrary.hpp"
#include "../fml_render/FxShaders.hpp"
#include "../fml_formats/ShaderDefaults.hpp"
#include "../fml_core/VisualSoftFilters.hpp"
#include "VisualizerGpuGallery.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

using namespace fml;

namespace {

int fail(const std::string& message) {
    std::printf("FAIL: %s\n", message.c_str());
    return 1;
}

std::shared_ptr<SpriteShaderBinding> bindingOf(const LoadedShader& shader) {
    auto binding = std::make_shared<SpriteShaderBinding>();
    binding->program = shader.program;
    binding->customVertex = shader.customVertex;
    binding->sourceKey = shader.virtualPath;
    for (const ShaderUniform& source : shader.uniforms) {
        SpriteShaderUniform target;
        target.name = source.name;
        target.location = source.location;
        target.type = source.type;
        target.components = source.components;
        target.valueCount = source.valueCount;
        target.arraySize = source.arraySize;
        target.matrixColumns = source.matrixColumns;
        target.isSampler = source.isSampler;
        target.assigned = source.assigned;
        std::copy(std::begin(source.value), std::end(source.value),
                  std::begin(target.value));
        binding->uniforms.push_back(std::move(target));
    }
    return binding;
}

struct Rgb { double r = 0, g = 0, b = 0; };

Rgb averageBand(const std::vector<unsigned char>& rgba, int width, int height,
                int band) {
    const int x0 = band * width / 4 + width / 40;
    const int x1 = (band + 1) * width / 4 - width / 40;
    const int y0 = height / 8;
    const int y1 = height * 7 / 8;
    Rgb result;
    std::size_t count = 0;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            const std::size_t at =
                (static_cast<std::size_t>(y) * width + x) * 4u;
            result.r += rgba[at + 0];
            result.g += rgba[at + 1];
            result.b += rgba[at + 2];
            ++count;
        }
    }
    if (count > 0) {
        result.r /= count;
        result.g /= count;
        result.b /= count;
    }
    return result;
}

bool nearBand(const Rgb& actual, const Rgb& expected) {
    return std::abs(actual.r - expected.r) < 45.0 &&
           std::abs(actual.g - expected.g) < 45.0 &&
           std::abs(actual.b - expected.b) < 45.0;
}

}  // namespace

// El shader de postproceso se arma con piezas. Antes de tocar la GPU se
// comprueba que la mascara manda de verdad: que cada pieza aparece solo cuando
// se pide, que el muestreo se encadena en el orden correcto -el blur muestrea
// A TRAVES de la aberracion, no al reves- y que sin efectos queda un pase
// identidad. Un fallo aqui saldria como una imagen rara y no como un error.
// Devuelve 0 si todo cuadra y 1 si no, como el resto del archivo: `fail`
// devuelve 1, y una funcion que devolviera `bool` convertiria ese 1 en
// `true` y daria por buena justo la comprobacion que acaba de fallar.
int checkAssembledPostShader() {
    using namespace fml;
    const std::string empty = fx::buildPostFragment(0u);
    if (empty.find("fxSample1") != std::string::npos)
        return fail("sin efectos no deberia encadenarse ningun muestreo");
    if (empty.find("uGrain") != std::string::npos ||
        empty.find("uVignette") != std::string::npos)
        return fail("sin efectos se declararon uniforms que nadie usa");

    const std::string grain = fx::buildPostFragment(fx::PostFxGrain);
    if (grain.find("fxHash21") == std::string::npos)
        return fail("el grano perdio su ayudante");
    if (grain.find("uScanlines") != std::string::npos)
        return fail("pedir grano trajo lineas de barrido");

    // El orden del encadenado es lo que hace que el blur difumine la
    // aberracion y no al reves.
    const std::string both = fx::buildPostFragment(fx::PostFxChromatic |
                                                   fx::PostFxBlur);
    // La pieza se reconoce por su expresion de desplazamiento; con X e Y
    // separados es `uChromaticPx * px * uChromaticDir`, y esto casa con ella.
    const std::size_t chromaticAt = both.find("uChromaticPx * px");
    const std::size_t blurAt = both.find("uBlurPx <= 0.01");
    if (chromaticAt == std::string::npos || blurAt == std::string::npos)
        return fail("falta una de las dos piezas de muestreo");
    if (!(chromaticAt < blurAt))
        return fail("el blur quedo por debajo de la aberracion");
    if (both.find("vec4 color = fxSample2(uv)") == std::string::npos)
        return fail("main no lee del ultimo eslabon del muestreo");

    // Con una sola pieza de muestreo, el `main` lee del primer eslabon.
    const std::string onlyBlur = fx::buildPostFragment(fx::PostFxBlur);
    if (onlyBlur.find("vec4 color = fxSample1(uv)") == std::string::npos)
        return fail("con una sola pieza el encadenado no cuadra");

    // El pixelado tiene que quedar el ULTIMO del muestreo: cuantiza la UV, y
    // todo lo que quede por fuera saldria con los bordes suaves, que es lo
    // contrario de lo que se busca.
    const std::string screen = fx::buildPostFragment(
        fx::PostFxPixelate | fx::PostFxBlur | fx::PostFxGlitch);
    const std::size_t blurAt2 = screen.find("uBlurPx <= 0.01");
    const std::size_t glitchAt = screen.find("uGlitch <= 0.001");
    const std::size_t pixelAt = screen.find("uPixelSize <= 1.0");
    if (blurAt2 == std::string::npos || glitchAt == std::string::npos ||
        pixelAt == std::string::npos)
        return fail("falta una de las tres piezas de muestreo");
    if (!(blurAt2 < glitchAt && glitchAt < pixelAt))
        return fail("el orden del muestreo dejo de ser lente-optica-senal-pantalla");
    // Y el glitch necesita el ayudante que antes solo emitia el grano.
    if (fx::buildPostFragment(fx::PostFxGlitch).find("fxHash21") == std::string::npos)
        return fail("el glitch se quedo sin su ayudante de ruido");

    // El espejo es el PRIMERO del muestreo: dobla la escena antes de la lente,
    // asi que la aberracion tiene que quedar POR ENCIMA de el en el texto.
    const std::string prism = fx::buildPostFragment(
        fx::PostFxMirror | fx::PostFxChromatic | fx::PostFxPixelate);
    const std::size_t mirrorAt = prism.find("uMirrorAmount <= 0.001");
    const std::size_t chromaAt2 = prism.find("uChromaticPx <= 0.001");
    const std::size_t pixelAt2 = prism.find("uPixelSize <= 1.0");
    if (mirrorAt == std::string::npos || chromaAt2 == std::string::npos ||
        pixelAt2 == std::string::npos)
        return fail("falta una de las tres piezas del camino de la luz");
    if (!(mirrorAt < chromaAt2 && chromaAt2 < pixelAt2))
        return fail("el espejo dejo de ir pegado a la escena");
    // Y sin espejo no se emite su uniform: el programa por mascara depende de
    // que una pieza apagada no deje rastro.
    if (fx::buildPostFragment(fx::PostFxChromatic).find("uMirror") !=
        std::string::npos)
        return fail("el espejo se cuela en una mascara que no lo pide");

    // El feedback es la unica pieza que mira un fotograma que ya no esta, y
    // por eso NO encadena muestreo: entra en la etapa de color.
    if (fx::buildPostFragment(fx::PostFxFeedback).find("uFeedback") ==
        std::string::npos)
        return fail("el feedback no emitio su textura");
    if (fx::buildPostFragment(fx::PostFxMirror).find("uFeedback") !=
        std::string::npos)
        return fail("el feedback se cuela en una mascara que no lo pide");
    {
        // Y va ANTES del grado y de la pelicula: la estela es parte de la
        // imagen, y el grano tiene que caer sobre ella.
        const std::string stack = fx::buildPostFragment(
            fx::PostFxFeedback | fx::PostFxColorFilter | fx::PostFxGrain);
        const std::size_t trailAt = stack.find("uFeedbackAmount");
        const std::size_t gradeAt = stack.find("uSaturation");
        const std::size_t grainAt = stack.find("uGrain)");
        if (trailAt == std::string::npos || gradeAt == std::string::npos)
            return fail("falta una de las piezas de la etapa de color");
        if (!(trailAt < gradeAt) || (grainAt != std::string::npos &&
                                     !(trailAt < grainAt)))
            return fail("la estela dejo de abrir la etapa de color");
    }

    if (fx::postFxCount(fx::PostFxAll) != 10)
        return fail("el catalogo de piezas de postproceso cambio de tamano");
    // Determinista: el cache por mascara depende de ello.
    if (fx::buildPostFragment(fx::PostFxAll) != fx::buildPostFragment(fx::PostFxAll))
        return fail("armar el shader dos veces dio textos distintos");
    return 0;
}

int main(int argc,char** argv) {
    if(argc>2) return fail("Usage: fml_renderpixelcheck [new-gallery-directory]");
    if (checkAssembledPostShader() != 0) return 1;
    if (!SDL_Init(SDL_INIT_VIDEO))
        return fail(std::string("SDL_Init: ") + SDL_GetError());

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE,8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE,8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE,8);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE,8);

    constexpr int width = 320;
    constexpr int height = 180;
    SDL_Window* window = SDL_CreateWindow("FML renderer pixel check", width, height,
        SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    if (!window) {
        const int result = fail(std::string("SDL_CreateWindow: ") + SDL_GetError());
        SDL_Quit();
        return result;
    }
    SDL_GLContext context = SDL_GL_CreateContext(window);
    if (!context) {
        const int result = fail(std::string("SDL_GL_CreateContext: ") + SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        return result;
    }
    SDL_GL_MakeCurrent(window, context);
    SDL_GL_SetSwapInterval(0);
    int redBits=0,samples=0,actualW=0,actualH=0;
    SDL_GL_GetAttribute(SDL_GL_RED_SIZE,&redBits);
    SDL_GL_GetAttribute(SDL_GL_MULTISAMPLESAMPLES,&samples);
    SDL_GetWindowSizeInPixels(window,&actualW,&actualH);
    std::printf("GPU fixture: red %d bits, samples %d, drawable %dx%d\n",redBits,samples,actualW,actualH);

    const int result = [&]() -> int {
        ShaderLibrary shaders;
        GlRenderer renderer;
        std::string error;
        if (!renderer.init([](const std::string&) { return std::string(); }, &error))
            return fail("renderer init: " + error);

        // BGRA8, como video y texturas dinamicas de la aplicacion. Dos columnas
        // por banda evitan depender de una unica muestra en el borde.
        constexpr int sourceWidth = 8;
        constexpr int sourceHeight = 4;
        std::vector<unsigned char> bgra(
            static_cast<std::size_t>(sourceWidth * sourceHeight * 4), 255);
        const unsigned char colors[4][4] = {
            {0,   0, 255, 255},  // rojo
            {0, 255,   0, 255},  // verde
            {255, 0,   0, 255},  // azul
            {0, 255, 255, 255},  // amarillo
        };
        for (int y = 0; y < sourceHeight; ++y) {
            for (int x = 0; x < sourceWidth; ++x) {
                const unsigned char* color = colors[x / 2];
                const std::size_t at =
                    (static_cast<std::size_t>(y) * sourceWidth + x) * 4u;
                std::copy(color, color + 4, bgra.begin() + at);
            }
        }
        const std::string texture = "runtime:pixel-check/bands";
        if (!renderer.uploadDynamicFrame(texture, bgra.data(),
                                         sourceWidth, sourceHeight))
            return fail("the deterministic texture could not be uploaded");

        DiagnosticSink sink;
        const LoadedShader* shader = shaders.load("pixel-check.frag", R"(
#pragma header
void main() {
    gl_FragColor = flixel_texture2D(bitmap, openfl_TextureCoordv);
}
)", sink);
        if (!shader || !shader->ok) {
            const std::string reason = shader ? shader->errorHuman
                                               : "no shader result";
            return fail("identity CustomShader did not compile: " + reason);
        }
        for (const ShaderUniform& uniform : shader->uniforms)
            if (uniform.name == "fml_TextureUvScale")
                return fail("renderer-owned UV scale leaked into mod uniforms");

        RenderList list;
        list.textures.push_back(texture);
        list.camera.x = kGameWidth * 0.5f;
        list.camera.y = kGameHeight * 0.5f;
        DrawCmd command;
        command.texture = 0;
        command.sx = 0;
        command.sy = 0;
        command.sw = static_cast<float>(sourceWidth);
        command.sh = static_cast<float>(sourceHeight);
        command.x = 0;
        command.y = 0;
        command.w = kGameWidth;
        command.h = kGameHeight;
        command.antialiasing = false;
        command.spriteShader = bindingOf(*shader);
        list.cmds.push_back(std::move(command));

        renderer.beginFrame(width, height, 0.0f, 0.0f, 0.0f);
        renderer.draw(list, ViewportTransform{}, width, height);
        std::vector<unsigned char> rgba;
        if (!renderer.readFramebuffer(rgba, width, height))
            return fail("the rendered framebuffer could not be read");

        const Rgb expected[4] = {
            {255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 0}
        };
        for (int band = 0; band < 4; ++band) {
            const Rgb actual = averageBand(rgba, width, height, band);
            if (!nearBand(actual, expected[band])) {
                std::printf("band %d expected %.0f/%.0f/%.0f, got %.1f/%.1f/%.1f\n",
                    band, expected[band].r, expected[band].g, expected[band].b,
                    actual.r, actual.g, actual.b);
                return fail("CustomShader output no longer matches the pixel reference");
            }
        }

        // Reproduce the import defect on the actual camera shader path: a
        // multiplier omitted from the timeline defaults to zero on the GPU.
        // Its author-provided sidecar, not a shader/song-name heuristic, must
        // restore the neutral value and all four colors.
        const auto* cameraShader = shaders.load("authored-default.frag",R"(
#pragma header
uniform float exposureScale;
void main() {
    vec4 color = flixel_texture2D(bitmap, openfl_TextureCoordv);
    gl_FragColor = vec4(color.rgb * exposureScale, color.a);
}
)",sink);
        if (!cameraShader || !cameraShader->ok) return fail("default-value camera shader did not compile");
        auto* editable = shaders.find("authored-default.frag");
        const auto renderCamera = [&]() {
            renderer.beginFrame(width,height,0,0,0);
            if (!renderer.beginSceneCapture(width,height,0,0,0)) return false;
            renderer.draw(list,ViewportTransform{},width,height);
            const std::vector<GlRenderer::ShaderPass> passes{{editable->program,&editable->uniforms}};
            return renderer.applyShaderChain(passes,ViewportTransform{},width,height) &&
                renderer.readFramebuffer(rgba,width,height);
        };
        if (!renderCamera()) return fail("camera shader pixel fixture failed");
        for (int band = 0; band < 4; ++band)
            if (!nearBand(averageBand(rgba,width,height,band),{0,0,0}))
                return fail("the missing-default fixture did not reproduce the black camera");
        const auto authoredDefaults = parseShaderDefaults("exposureScale 1\n");
        for (auto& uniform : editable->uniforms) if (authoredDefaults.values.contains(uniform.name)) {
            uniform.value[0] = authoredDefaults.values[uniform.name].get<float>();
            uniform.assigned = true;
        }
        if (!renderCamera()) return fail("camera shader defaults fixture failed");
        for (int band = 0; band < 4; ++band)
            if (!nearBand(averageBand(rgba,width,height,band),expected[band]))
                return fail("authored shader defaults did not restore the scene colors");

        // El Visualizer aplica sus acabados al fotograma ya compuesto, no a
        // cada sprite. Desaturar las cuatro bandas comprueba en una sola pasada
        // que el shader compila, copia el framebuffer correcto y vuelve a
        // escribir exactamente en el destino activo (pantalla u offscreen).
        GlRenderer::VisualizerPostProcess finish;
        finish.saturation = 0.0f;
        if (!renderer.applyVisualizerPostProcess(
                finish, 0, 0, width, height, width, height))
            return fail("the Visualizer master post-process could not run");
        rgba.clear();
        if (!renderer.readFramebuffer(rgba, width, height))
            return fail("the post-processed framebuffer could not be read");
        for (int band = 0; band < 4; ++band) {
            const Rgb actual = averageBand(rgba, width, height, band);
            if (std::abs(actual.r - actual.g) > 7.0 ||
                std::abs(actual.g - actual.b) > 7.0) {
                std::printf("post band %d expected grayscale, got %.1f/%.1f/%.1f\n",
                    band, actual.r, actual.g, actual.b);
                return fail("Visualizer saturation did not process the whole frame");
            }
        }

        // Creative bundle: actual GPU pixels, not just shader source presence.
        // Use gradients and asymmetric detail, since posterization correctly
        // leaves primary-colour bands unchanged.
        std::vector<unsigned char> detail(width*height*4,255);
        for (int y=0;y<height;++y) for (int x=0;x<width;++x) {
            auto i=(y*width+x)*4;
            detail[i]=static_cast<unsigned char>(20+y);
            detail[i+1]=static_cast<unsigned char>(15+(x+y)/3);
            detail[i+2]=static_cast<unsigned char>(10+x/2);
            if ((x-75)*(x-75)+(y-67)*(y-67)<256) detail[i]=detail[i+1]=detail[i+2]=255;
            if (x>130 && x<170 && y>70 && y<110) {detail[i]=0;detail[i+1]=255;detail[i+2]=0;}
        }
        const std::string detailPath="runtime:pixel-check/creative-detail";
        if (!renderer.uploadDynamicFrame(detailPath,detail.data(),width,height))
            return fail("creative fixture upload");
        RenderList creativeScene=list;
        creativeScene.textures[0]=detailPath;
        creativeScene.cmds[0].sw=width; creativeScene.cmds[0].sh=height;
        creativeScene.cmds[0].spriteShader.reset();
        auto creativeFrame=[&](const std::vector<fx::CreativePass>& passes, bool offscreen,
                                std::vector<unsigned char>& output) {
            if (offscreen && !renderer.beginOffscreenFrame(width,height)) return false;
            renderer.beginFrame(width,height,0,0,0);
            renderer.draw(creativeScene,ViewportTransform{},width,height);
            bool ok=true;
            for (const auto& p:passes) {
                GlRenderer::VisualizerPostProcess s; s.creative=p;
                if (p.active()) ok=renderer.applyVisualizerPostProcess(s,0,0,width,height,width,height) && ok;
            }
            return (offscreen ? renderer.endOffscreenFrame(output) : renderer.readFramebuffer(output,width,height)) && ok;
        };
        std::vector<unsigned char> reference;
        if (!creativeFrame({},false,reference)) return fail("creative identity fixture");
        std::vector<unsigned char> referenceExport;
        if (!creativeFrame({},true,referenceExport)) return fail("creative export identity fixture");
        int baselineDiff=0;
        for (std::size_t i=0;i<reference.size();++i) baselineDiff=std::max(baselineDiff,std::abs(int(reference[i])-int(referenceExport[i])));
        std::printf("Preview/export baseline maximum difference: %d\n",baselineDiff);
        int creativeChecks=0;
        {
            auto legacy=fx::creativeDefaults(fx::creativeCatalog().front());
            legacy.variant=-1;legacy.color={{1,.2f,.5f}};
            std::vector<unsigned char> preview,exported,unchanged;
            if(!creativeFrame({legacy},false,preview) || !creativeFrame({legacy},true,exported) ||
               preview!=exported || preview==reference) return fail("legacy Bloom shader replay/export");
            legacy.params[4]=0;legacy.params[5]=1;
            if(!creativeFrame({legacy},false,unchanged) || unchanged!=preview)
                return fail("legacy Bloom reinterpreted its unused controls");
            std::printf("PASS: legacy Bloom GPU compatibility and export parity\n");
        }
        {
            // A one-pixel vertical light exposes holes between sparse taps.
            std::vector<unsigned char> line(width*height*4,0);
            for(int y=0;y<height;++y) for(int x=0;x<width;++x) {
                const int at=(y*width+x)*4;line[at+3]=255;
                if(x==width/2) line[at]=line[at+1]=line[at+2]=255;
            }
            const std::string path="runtime:pixel-check/bloom-thin-line";
            if(!renderer.uploadDynamicFrame(path,line.data(),width,height)) return fail("Bloom thin-line fixture");
            creativeScene.textures[0]=path;
            auto glow=fx::creativeDefaults(fx::creativeCatalog().front());
            glow.params={{5,56,.2f,.15f,1,1}};
            std::vector<unsigned char> halo,exported;
            if(!creativeFrame({glow},false,halo)) return fail("wide Bloom thin-line preview execution");
            if(!creativeFrame({glow},true,exported)) return fail("wide Bloom thin-line export execution");
            // Export returns straight alpha; framebuffer is premultiplied.
            // Compare in one representation, allowing one 8-bit rounding step.
            if(halo.size()!=exported.size()) return fail("wide Bloom output size");
            int maximum=0;
            for(size_t i=0;i<halo.size();++i) {
                const int value=i%4==3 ? exported[i] : (int(exported[i])*exported[(i/4)*4+3]+127)/255;
                maximum=std::max(maximum,std::abs(int(halo[i])-value));
            }
            if(maximum>1) return fail("wide Bloom normalized preview/export pixels");
            const auto light=[&](int dx){return int(halo[((height/2)*width+width/2+dx)*4]);};
            if(light(3)<5) return fail("wide Bloom thin-line halo missing");
            for(int dx=4;dx<60;++dx) if(light(dx)>light(dx-1)+1)
                return fail("wide Bloom has sampling holes around thin strokes");
            creativeScene.textures[0]=detailPath;
            std::printf("PASS: wide Bloom thin-line halo is monotonic without sampling holes\n");
        }
        for(int type=10;type<=17;++type) {
            fx::CreativePass p;p.type=fx::CreativeType::ClassicFinish;p.variant=static_cast<float>(type);p.mix=1;p.time=1.37f;
            p.detail={{0,.2f,.5f,.25f,static_cast<float>(width),static_cast<float>(height)}};
            switch(type) {
            case 10:p.params={{.3f,2,0,0,0,0}};p.detail[3]=1;break;
            case 11:p.params={{.8f,.6f,1.2f,0,0,0}};p.color={{1,.75f,.6f}};p.detail[1]=.3f;break;
            case 12:p.params={{.6f,.45f,1,1,0,0}};p.detail[1]=.3f;break;
            case 13:p.params={{8,1,0,0,0,0}};p.detail[1]=.7f;p.detail[2]=1.5f;break;
            case 14:p.params={{.4f,3,1,0,0,0}};p.detail[1]=.05f;break;
            case 15:p.params={{.5f,24,1,.3f,0,0}};p.detail[1]=.4f;break;
            case 16:p.params={{12,1,1,0,0,0}};p.detail[1]=1;p.detail[2]=8;break;
            case 17:p.params={{1,0,.5f,0,0,0}};p.detail[1]=0;p.detail[2]=15;p.detail[3]=1;break;
            }
            std::vector<unsigned char> on,replay,exported,zero;
            if(!creativeFrame({p},false,on) || !creativeFrame({p},false,replay) || !creativeFrame({p},true,exported)) return fail("refined classic shader execution");
            if(on!=replay || on!=exported || on==reference) return fail("refined classic visibility/replay/export "+std::to_string(type));
            auto disabled=p;disabled.mix=0;if(!creativeFrame({disabled},false,zero) || zero!=reference) return fail("refined classic zero mix");
            p.params[0]=0;if(!creativeFrame({p},false,zero) || zero!=reference) return fail("refined classic zero intensity");
            std::printf("Refined classic %d: image change, replay, export and identity OK\n",type);
        }
        for (const auto& spec:fx::creativeCatalog()) {
            auto p=fx::creativeDefaults(spec); p.time=1.37f;
            if(spec.type==fx::CreativeType::DropShadow)p.params[5]=1; // opaque fixture: inspect shadow-only
            std::vector<unsigned char> on,again,exported,zero;
            if (!creativeFrame({p},false,on)) return fail(std::string(spec.name)+" shader did not run");
            if (!creativeFrame({p},false,again) || on!=again)
                return fail(std::string(spec.name)+" is not deterministic on seek/replay");
            if (!creativeFrame({p},true,exported)) return fail(std::string(spec.name)+" offscreen failed");
            // La exportacion deja el alfa RECTO y la preview lo deja
            // premultiplicado; con todo opaco no se nota, pero un filtro
            // geometrico deja bordes semitransparentes. Se comparan en el
            // mismo espacio, con la misma cuenta que hace endOffscreenFrame.
            // Any spatial/keying pass can introduce partial alpha.
                for (std::size_t i=0;i+3<on.size();i+=4) {
                    const unsigned int alpha=on[i+3];
                    if (alpha==0 || alpha==255) continue;
                    for (int c=0;c<3;++c) on[i+c]=static_cast<unsigned char>(std::min(255u,(static_cast<unsigned int>(on[i+c])*255u+alpha/2u)/alpha));
                }
            if (on!=exported) {
                int maxDiff=0, count=0;
                for (std::size_t i=0;i<on.size();++i) if (on[i]!=exported[i]) {
                    if (count<4) std::printf("diff at %zu: %d/%d\n",i,int(on[i]),int(exported[i]));
                    maxDiff=std::max(maxDiff,std::abs(int(on[i])-int(exported[i]))); ++count;
                }
                std::printf("%s differences %d, max %d\n",spec.name,count,maxDiff);
                return fail(std::string(spec.name)+" preview and offscreen export differ");
            }
            int changed=0;
            // La perspectiva es una transformacion geometrica: lo que sale
            // del plano es transparente a proposito, asi que el alfa cambia.
            const bool geometric=spec.type==fx::CreativeType::Perspective ||
                spec.type==fx::CreativeType::ChromaKey || spec.type==fx::CreativeType::LensDistortion ||
                spec.type==fx::CreativeType::TiltShift || spec.type==fx::CreativeType::HexMosaic || spec.type==fx::CreativeType::TubeTV ||
                spec.type==fx::CreativeType::DropShadow || spec.type==fx::CreativeType::Smudge || spec.type==fx::CreativeType::Starburst;
            for (std::size_t i=0;i<on.size();i+=4) {
                if (std::abs(int(on[i])-int(reference[i]))+std::abs(int(on[i+1])-int(reference[i+1]))+
                    std::abs(int(on[i+2])-int(reference[i+2]))>3) ++changed;
                if (!geometric && on[i+3]!=reference[i+3]) return fail(std::string(spec.name)+" damaged opaque alpha");
            }
            if (changed<width*height/100) return fail(std::string(spec.name)+" produced no meaningful pixel change");
            p.mix=0;
            if (!creativeFrame({p},false,zero) || zero!=reference)
                return fail(std::string(spec.name)+" zero mix is not identity");
            creativeChecks+=4;
        }
        auto expose=fx::creativeDefaults(fx::creativeCatalog()[9]);
        auto poster=fx::creativeDefaults(fx::creativeCatalog()[6]);
        std::vector<unsigned char> ab,ba;
        const std::vector<std::vector<fx::CreativePass>> softTests{
            fx::softBlurPasses(12,1,1,1,0),fx::softBlurPasses(24,1,.25f,.8f,35),
            {fx::softGlowPass(18,1.5f,.6f,.25f,1,1,{{.4f,.7f,1}})}};
        for(const auto& soft:softTests) {
            std::vector<unsigned char> on,again,exported,zero;
            if(!creativeFrame(soft,false,on) || on==reference) return fail("soft Blur/Glow did not change pixels");
            if(!creativeFrame(soft,false,again) || again!=on || !creativeFrame(soft,true,exported) || exported!=on)
                return fail("soft Blur/Glow preview/export/replay mismatch");
            auto muted=soft; for(auto& pass:muted) pass.mix=0;
            if(!creativeFrame(muted,false,zero) || zero!=reference) return fail("soft Blur/Glow zero mix changed pixels");
        }
        if (!creativeFrame({expose,poster},false,ab) || !creativeFrame({poster,expose},false,ba) || ab==ba)
            return fail("creative filter order was fused/ignored");
        RenderList objectScene=creativeScene;
        objectScene.cmds[0].x=kGameWidth*.25f; objectScene.cmds[0].y=kGameHeight*.25f;
        objectScene.cmds[0].w=kGameWidth*.5f; objectScene.cmds[0].h=kGameHeight*.5f;
        for (const auto& spec:fx::creativeCatalog()) {
            renderer.beginFrame(width,height,.1f,.2f,.3f);
            if (!renderer.beginVisualizerIsolation(width,height)) return fail("object target allocation");
            renderer.draw(objectScene,ViewportTransform{},width,height);
            GlRenderer::VisualizerPostProcess s; s.creative=fx::creativeDefaults(spec); s.creative.time=1.37f;
            if (!renderer.applyVisualizerPostProcess(s,0,0,width,height,width,height) || !renderer.endVisualizerIsolation())
                return fail(std::string(spec.name)+" isolated object pass");
            std::vector<unsigned char> composed;
            if (!renderer.readFramebuffer(composed,width,height)) return fail("isolated readback");
            // Colour effects may not fill transparent corners or recolour the
            // layer below; spatial filters have bounded reach at these defaults.
            const int expectedCorner[]={26,51,77};
            for (int c=0;c<3;++c) if (std::abs(int(composed[c])-expectedCorner[c])>2)
                return fail(std::string(spec.name)+" leaked through transparent object pixels");
        }
        // LA PERSPECTIVA, A MEDIDA. Sin giro tiene que ser la identidad exacta
        // -es lo que dice que la inversa esta bien-; girada en Y, el lado que
        // se aleja encoge y deja columnas transparentes mientras el otro
        // sigue lleno; y el pivote manda: girada alrededor del borde
        // izquierdo, ese borde no se mueve.
        {
            auto flat=fx::creativeDefaults(fx::creativeCatalog()[12]);
            if(flat.type!=fx::CreativeType::Perspective) return fail("perspective stable catalog entry");
            flat.params[0]=0; flat.params[1]=0; flat.params[2]=0;
            std::vector<unsigned char> same,tilted,pivoted;
            if(!creativeFrame({flat},false,same) || same!=reference) return fail("perspective without tilt is not the identity");
            auto turn=flat; turn.params[1]=40;
            if(!creativeFrame({turn},false,tilted)) return fail("tilted perspective did not run");
            int leftClear=0,rightClear=0,leftFull=0,rightFull=0;
            for(int y=0;y<height;++y) {
                const std::size_t left=(static_cast<std::size_t>(y)*width)*4, right=(static_cast<std::size_t>(y)*width+width-1)*4;
                if(tilted[left+3]==0) ++leftClear; else if(tilted[left+3]==reference[left+3]) ++leftFull;
                if(tilted[right+3]==0) ++rightClear; else if(tilted[right+3]==reference[right+3]) ++rightFull;
            }
            const bool oneSideShrank=(leftClear>height/2 && rightFull>height/2) || (rightClear>height/2 && leftFull>height/2);
            if(!oneSideShrank) return fail("a Y tilt did not shrink exactly one side of the frame");
            auto edge=turn; edge.params[4]=0;   // pivote en el borde izquierdo
            if(!creativeFrame({edge},false,pivoted)) return fail("pivoted perspective did not run");
            int leftKept=0;
            for(int y=0;y<height;++y) {
                const std::size_t left=(static_cast<std::size_t>(y)*width)*4;
                if(pivoted[left+3]==reference[left+3] && std::abs(int(pivoted[left])-int(reference[left]))<=3) ++leftKept;
            }
            if(leftKept<height*3/4) return fail("the pivot does not hold the edge it sits on");
            std::printf("PASS: perspective identity, one-sided shrink and pivot\n");
        }
        std::printf("PASS: %d creative-filter GPU checks and ordered passes\n",creativeChecks);
        std::printf("PASS: 12 isolated object filters preserve the underlying background\n");
        std::printf("PASS: soft Blur/Glow pixel changes, replay, export and zero mix\n");
        auto mixedFrame=[&](const std::vector<GlRenderer::VisualizerPostProcess>& passes,bool picture,bool offscreen,std::vector<unsigned char>& pixels) {
            if(offscreen) {if(!renderer.beginOffscreenFrame(width,height)) return false;}
            else renderer.beginFrame(width,height,0,0,0);
            if(picture) renderer.draw(creativeScene,ViewportTransform{},width,height);
            for(const auto& pass:passes) if(pass.active() && !renderer.applyVisualizerPostProcess(pass,0,0,width,height,width,height)) return false;
            return offscreen ? renderer.endOffscreenFrame(pixels) : renderer.readFramebuffer(pixels,width,height);
        };
        GlRenderer::VisualizerPostProcess grade;grade.saturation=.2f;grade.contrast=1.6f;grade.tintMix=.8f;grade.tintR=.7f;grade.tintG=.3f;grade.preserveAlpha=true;
        GlRenderer::VisualizerPostProcess bloom;bloom.creative=fx::creativeDefaults(fx::creativeCatalog()[0]);bloom.creative.params[2]=.4f;
        if(!mixedFrame({grade,bloom},true,false,ab) || !mixedFrame({bloom,grade},true,false,ba) || ab==ba)
            return fail("legacy/new filter ordering ignored");
        std::vector<unsigned char> orderedExport;
        if(!mixedFrame({grade,bloom},true,true,orderedExport) || orderedExport!=ab) return fail("mixed filter export differs");
        GlRenderer::VisualizerPostProcess affine;affine.creative.type=fx::CreativeType::Affine;affine.creative.mix=1;
        affine.creative.params={{width*.2f,0,.8f,.15f,.5f,.5f}};affine.creative.color={{1,1,1}};
        GlRenderer::VisualizerPostProcess grain;grain.grain=.5f;grain.timeSeconds=.7f;grain.preserveAlpha=true;
        if(!mixedFrame({affine,grain},true,false,ab) || !mixedFrame({grain,affine},true,false,ba) || ab==ba) return fail("transform/filter ordering ignored");
        if(!mixedFrame({affine,grain},true,true,orderedExport) || orderedExport!=ab) return fail("transform export differs");
        GlRenderer::VisualizerPostProcess feedback;feedback.feedbackAmount=.8f;feedback.feedbackKey=7001;feedback.feedbackAtMs=100;
        feedback.feedbackRevision=1;feedback.preserveAlpha=true;
        if(!mixedFrame({feedback},true,false,ab)) return fail("feedback seed failed");
        feedback.feedbackAtMs=116;
        if(!mixedFrame({feedback},false,false,ab)) return fail("feedback tail failed");
        bool visibleTail=false;
        for(size_t pixel=0;pixel<ab.size();pixel+=4) visibleTail|=ab[pixel]>0 || ab[pixel+1]>0 || ab[pixel+2]>0;
        if(!visibleTail) return fail("feedback tail disappeared");
        if(!mixedFrame({feedback},false,false,ba) || ab!=ba) return fail("paused feedback accumulated");
        auto independent=feedback;independent.feedbackKey=7002;
        std::vector<unsigned char> empty; if(!mixedFrame({},false,false,empty) || !mixedFrame({independent},false,false,ba) || empty!=ba)
            return fail("feedback histories shared between effects");
        feedback.feedbackAtMs=132;
        if(!mixedFrame({feedback},false,false,ba) || ab==ba) return fail("feedback did not advance");
        feedback.feedbackAtMs=80;
        if(!mixedFrame({feedback},false,false,ba) || ba!=empty) return fail("seek did not reset feedback");
        for(const auto& pass:{grade,grain}) {
            renderer.beginFrame(width,height,.1f,.2f,.3f);
            if(!renderer.beginVisualizerIsolation(width,height)) return fail("classic isolation failed");
            renderer.draw(objectScene,ViewportTransform{},width,height);
            if(!renderer.applyVisualizerPostProcess(pass,0,0,width,height,width,height) || !renderer.endVisualizerIsolation()) return fail("classic isolated filter failed");
            if(!renderer.readFramebuffer(ba,width,height)) return fail("classic isolated readback failed");
            const int expectedCorner[]={26,51,77};
            for(int channel=0;channel<3;++channel) if(std::abs(int(ba[channel])-expectedCorner[channel])>2) return fail("classic filter filled transparent area");
        }
        std::printf("PASS: mixed order, affine order, alpha, independent and paused feedback, seek reset, export parity\n");

        // Analytic fixtures: write premultiplied RGBA directly so these checks
        // do not depend on the sprite compositor or a visually busy test card.
        const auto startAnalytic=[&](bool offscreen,float r,float g,float b,float a) {
            if(offscreen && !renderer.beginOffscreenFrame(width,height)) return false;
            renderer.beginFrame(width,height,0,0,0);
            glDisable(GL_SCISSOR_TEST);glClearColor(r,g,b,a);glClear(GL_COLOR_BUFFER_BIT);
            return true;
        };
        const auto finishAnalytic=[&](bool offscreen,std::vector<unsigned char>& pixels) {
            if(!offscreen) return renderer.readFramebuffer(pixels,width,height);
            if(!renderer.endOffscreenFrame(pixels)) return false;
            // Export is straight RGBA; assertions use premultiplied RGBA.
            for(size_t i=0;i<pixels.size();i+=4) for(int c=0;c<3;++c)
                pixels[i+c]=static_cast<unsigned char>((unsigned(pixels[i+c])*pixels[i+3]+127)/255);
            return true;
        };
        const auto nearPixel=[&](const std::vector<unsigned char>& pixels,int x,int y,
                                 int r,int g,int b,int a,int tolerance=2) {
            const int expected[]={r,g,b,a};const size_t at=(size_t(y)*width+x)*4;
            if(at+3>=pixels.size()) return false;
            for(int c=0;c<4;++c) if(std::abs(int(pixels[at+c])-expected[c])>tolerance) return false;
            return true;
        };
        const auto premultiplied=[](const std::vector<unsigned char>& pixels) {
            for(size_t i=0;i<pixels.size();i+=4) for(int c=0;c<3;++c)
                if(pixels[i+c]>pixels[i+3]+1) return false;
            return true;
        };
        for(bool offscreen:{false,true}) {
            const auto applyAnalytic=[&](const GlRenderer::VisualizerPostProcess& pass) {
                return renderer.applyVisualizerPostProcess(pass,0,0,width,height,width,height);
            };
            std::vector<unsigned char> pixels;
            GlRenderer::VisualizerPostProcess split;split.chromaticPx=8;split.preserveAlpha=true;
            if(!startAnalytic(offscreen,0,0,0,0)) return fail("analytic RGB split target");
            glEnable(GL_SCISSOR_TEST);glScissor(width/2,0,1,height);
            glClearColor(1,1,1,1);glClear(GL_COLOR_BUFFER_BIT);glDisable(GL_SCISSOR_TEST);
            if(!applyAnalytic(split) || !finishAnalytic(offscreen,pixels) ||
               !nearPixel(pixels,width/2-8,height/2,255,0,0,255) ||
               !nearPixel(pixels,width/2,height/2,0,255,0,255) ||
               !nearPixel(pixels,width/2+8,height/2,0,0,255,255) ||
               !nearPixel(pixels,0,height/2,0,0,0,0) || !premultiplied(pixels))
                return fail("RGB split must carry coverage to both transparent fringes");

            GlRenderer::VisualizerPostProcess tear;tear.glitch=.9f;tear.glitchBands=12;
            tear.glitchTime=3;tear.preserveAlpha=true;
            const auto startStrips=[&] {
                if(!startAnalytic(offscreen,0,0,0,0)) return false;
                glEnable(GL_SCISSOR_TEST);glClearColor(1,1,1,1);
                for(int x=30;x<width-30;x+=30) {glScissor(x,0,3,height);glClear(GL_COLOR_BUFFER_BIT);}
                glDisable(GL_SCISSOR_TEST);return true;
            };
            // Unpreserved RGB is an independent coverage oracle: no grading or
            // unpremultiplication has discarded the displaced channel samples.
            auto rawTear=tear;rawTear.preserveAlpha=false;
            std::vector<unsigned char> rawChannels,discarded;
            if(!startStrips() || !applyAnalytic(rawTear) ||
               !renderer.readFramebuffer(rawChannels,width,height)) return fail("glitch channel oracle");
            if(offscreen && !renderer.endOffscreenFrame(discarded)) return fail("glitch oracle export close");
            if(!startStrips()) return fail("analytic glitch target");
            if(!applyAnalytic(tear) || !finishAnalytic(offscreen,pixels) || !premultiplied(pixels))
                return fail("glitch premultiplied coverage");
            int colouredFringes=0;
            for(size_t i=0;i<pixels.size();i+=4) {
                const int high=std::max({int(rawChannels[i]),int(rawChannels[i+1]),int(rawChannels[i+2])});
                // White strips imply alpha equals the union of sampled channels.
                if(std::abs(int(pixels[i+3])-high)>2) return fail("glitch coverage does not follow RGB union");
                for(int c=0;c<3;++c) if(std::abs(int(pixels[i+c])-int(rawChannels[i+c]))>2)
                    return fail("glitch discarded channel light outside original coverage");
                if(high>128 && rawChannels[i+3]<64) ++colouredFringes;
            }
            if(colouredFringes<10) return fail("glitch fixture failed to exercise separated fringes");

            GlRenderer::VisualizerPostProcess trail;trail.feedbackAmount=.5f;trail.preserveAlpha=true;
            trail.feedbackKey=offscreen ? 7302 : 7301;trail.feedbackRevision=1;trail.feedbackAtMs=100;
            if(!startAnalytic(offscreen,.5f,.5f,.5f,.5f) || !applyAnalytic(trail) ||
               !finishAnalytic(offscreen,pixels)) return fail("analytic feedback seed");
            trail.feedbackAtMs=116;trail.contrast=2;
            if(!startAnalytic(offscreen,0,0,0,0) || !applyAnalytic(trail) ||
               !finishAnalytic(offscreen,pixels) ||
               !nearPixel(pixels,width/2,height/2,64,64,64,64) || !premultiplied(pixels))
                return fail("fused feedback grade must process straight colour then restore coverage");
            trail.feedbackAtMs=132;trail.feedbackReset=true;trail.contrast=1;trail.brightness=.2f;
            if(!startAnalytic(offscreen,0,0,0,0) || !applyAnalytic(trail) ||
               !finishAnalytic(offscreen,pixels) ||
               !nearPixel(pixels,width/2,height/2,0,0,0,0,0) || !premultiplied(pixels))
                return fail("fused feedback brightness must not create light at zero coverage");

            GlRenderer::VisualizerPostProcess light;light.creative=fx::creativeDefaults(fx::creativeCatalog().front());
            light.creative.params={{.5f,16,0,.001f,1,0}};
            // Uniform half-covered white: original .5 + halo .25 = .75.
            // Check full effect, halfway mix, no strength, and glow-only.
            for(int mode=0;mode<4;++mode) {
                auto pass=light;
                if(mode==1) pass.creative.mix=.5f;
                if(mode==2) pass.creative.params[0]=0;
                if(mode==3) pass.creative.params[5]=1;
                const int expected=mode==0 ? 192 : mode==1 ? 160 : mode==2 ? 128 : 64;
                if(!startAnalytic(offscreen,.5f,.5f,.5f,.5f) || !applyAnalytic(pass) ||
                   !finishAnalytic(offscreen,pixels) ||
                   !nearPixel(pixels,width/2,height/2,expected,expected,expected,expected) ||
                   !premultiplied(pixels))
                    return fail("Bloom lost additive light/coverage or violated mix/zero/glow-only contract");
            }
        }
        std::printf("PASS: analytic RGB/glitch coverage, fused feedback grade, translucent Bloom and normalized export\n");
        for(bool offscreen:{false,true}) {
            std::vector<unsigned char> original,full,half,pixels;
            for(int step=0;step<3;++step) {
                if(!startAnalytic(offscreen,0,0,0,1)) return fail("normalized blur target");
                glEnable(GL_SCISSOR_TEST);glScissor(width/2-3,height/2-3,7,7);
                glClearColor(1,1,1,1);glClear(GL_COLOR_BUFFER_BIT);glDisable(GL_SCISSOR_TEST);
                GlRenderer::VisualizerPostProcess pass;
                pass.creative=fx::normalizedBlurPass(24,1,1,step==0 ? 0.f : step==1 ? 1.f : .5f,23);
                if((step>0 && !renderer.applyVisualizerPostProcess(pass,0,0,width,height,width,height)) ||
                    !finishAnalytic(offscreen,pixels)) return fail("normalized blur render");
                (step==0 ? original : step==1 ? full : half)=pixels;
            }
            for(size_t i=0;i<half.size();++i)
                if(std::abs(int(half[i])-(int(original[i])+int(full[i]))*.5f)>2)
                    return fail("blur mix must apply once after both axes");
            for(int radius:{32,56}) {
                if(!startAnalytic(offscreen,0,0,0,1)) return fail("faint Bloom target");
                glEnable(GL_SCISSOR_TEST);glScissor(width/2,height/2,radius==32 ? 1 : 2,radius==32 ? 1 : 2);
                glClearColor(1,1,1,1);glClear(GL_COLOR_BUFFER_BIT);glDisable(GL_SCISSOR_TEST);
                GlRenderer::VisualizerPostProcess pass;
                pass.creative=fx::creativeDefaults(fx::creativeCatalog().front());
                pass.creative.params={{5,float(radius),.2f,.15f,1,1}};
                if(!renderer.applyVisualizerPostProcess(pass,0,0,width,height,width,height) ||
                    !finishAnalytic(offscreen,pixels)) return fail("faint Bloom render");
                int maximum=0;for(size_t i=0;i<pixels.size();i+=4) maximum=std::max(maximum,int(pixels[i]));
                if(maximum<1 || maximum>4) return fail("faint Bloom lost its sub-byte intermediate light");
            }
        }
        std::printf("PASS: normalized two-axis Blur midpoint and RGBA16F faint Bloom preview/export\n");

        // La HUD continua conserva la ultima textura residente cuando un mod
        // sustituye el objeto y el PNG nuevo sigue en la cola. El rol visual
        // (iconP1) es estable aunque cambie el runtimeObjectId.
        RenderList retained;
        retained.textures.push_back(texture);
        retained.camera = list.camera;
        DrawCmd retainedIcon;
        retainedIcon.texture = 0;
        retainedIcon.sx = 0; retainedIcon.sy = 0;
        retainedIcon.sw = static_cast<float>(sourceWidth);
        retainedIcon.sh = static_cast<float>(sourceHeight);
        retainedIcon.x = 0; retainedIcon.y = 0;
        retainedIcon.w = kGameWidth; retainedIcon.h = kGameHeight;
        retainedIcon.antialiasing = false;
        retainedIcon.debugName = "iconP1";
        retainedIcon.runtimeObjectId = "runtime:old-icon";
        retainedIcon.renderCameraId = "camera:hud";
        retainedIcon.retainTextureWhileLoading = true;
        retained.cmds.push_back(retainedIcon);
        renderer.beginFrame(width, height, 0.0f, 0.0f, 0.0f);
        renderer.draw(retained, ViewportTransform{}, width, height);

        retained.textures[0] = "images/icons/new-not-resident.png";
        retained.cmds[0].runtimeObjectId = "runtime:new-icon";
        renderer.beginFrame(width, height, 0.0f, 0.0f, 0.0f);
        renderer.draw(retained, ViewportTransform{}, width, height);
        rgba.clear();
        if (!renderer.readFramebuffer(rgba, width, height))
            return fail("the retained HUD framebuffer could not be read");
        for (int band = 0; band < 4; ++band)
            if (!nearBand(averageBand(rgba, width, height, band), expected[band]))
                return fail("a HUD icon blinked while its replacement was not resident");
        if (!renderer.takeTextureResidencyMisses().empty())
            return fail("retaining the previous HUD texture reported a false miss");

        // Si no existe una textura previa, el descarte ya no es mudo y solo
        // habla una vez por ruta aunque se repita durante varios frames.
        retained.cmds[0].debugName = "iconP2";
        retained.cmds[0].runtimeObjectId = "runtime:first-opponent-icon";
        renderer.beginFrame(width, height, 0.0f, 0.0f, 0.0f);
        renderer.draw(retained, ViewportTransform{}, width, height);
        const auto misses = renderer.takeTextureResidencyMisses();
        if (misses.size() != 1 ||
            misses[0].path != "images/icons/new-not-resident.png")
            return fail("a dropped continuous HUD texture stayed silent");
        renderer.beginFrame(width, height, 0.0f, 0.0f, 0.0f);
        renderer.draw(retained, ViewportTransform{}, width, height);
        if (!renderer.takeTextureResidencyMisses().empty())
            return fail("continuous texture diagnostics were not deduplicated by path");

        if(argc==2 && !writeVisualizerGpuGallery(renderer,std::filesystem::u8path(argv[1])))
            return fail("GPU gallery generation or deterministic replay check failed");
        if(argc==2) std::printf("PASS: six 1280x720 GPU gallery frames with deterministic replay: %s\n",argv[1]);
        renderer.shutdown();
        shaders.clear();
        std::printf("PASS: renderer pixels, authored camera shader defaults, Visualizer post-process, and HUD texture retention\n");
        return 0;
    }();

    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return result;
}
