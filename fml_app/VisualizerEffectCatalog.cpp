#include "Visualizer.hpp"
#include "../fml_core/VisualClassicFx.hpp"
#include <algorithm>
namespace fml {
const std::vector<VisualizerEditor::FxDescriptor>& VisualizerEditor::fxCatalog() {
    static const std::vector<FxDescriptor> catalog = [] {
        std::vector<FxDescriptor> out;
        out.reserve(15);

        auto add = [&out](EffectType type, const char* id, const char* name,
                          FxKind kind, bool masterOnly, unsigned int lane)
                -> FxDescriptor& {
            FxDescriptor d;
            d.type = type; d.id = id; d.name = name;
            d.kind = kind; d.masterOnly = masterOnly; d.laneColor = lane;
            // El rango por defecto de la intensidad, que es el que tenia el
            // `switch` antes de sus casos particulares.
            d.amount.property = EffectProperty::Amount;
            d.amount.label = "Intensity";
            d.amount.step = 0.05f; d.amount.min = 0.0f; d.amount.max = 100.0f;
            d.amount.format = "%.3f";
            out.push_back(d);
            return out.back();
        };
        // Los que se miden de 0 a 1 comparten paso y tope; se dice una vez.
        auto unitAmount = [](FxDescriptor& d) {
            d.amount.max = 1.0f; d.amount.step = 0.005f;
        };
        auto param = [](FxDescriptor& d, int slot, EffectProperty property,
                        const char* label, float step, float min, float max,
                        const char* format) {
            d.extra[slot].property = property; d.extra[slot].label = label;
            d.extra[slot].step = step; d.extra[slot].min = min;
            d.extra[slot].max = max; d.extra[slot].format = format;
        };

        {
            FxDescriptor& d = add(EffectType::Shake, "shake", "Shake",
                                  FxKind::Transform, false,
                                  IM_COL32(235, 113, 85, 255));
            d.amount.max = 160.0f; d.amount.step = 0.1f;
            d.amount.format = "%.2f px";
            // X e Y por separado, cada uno con su rombo: cuanto de la
            // amplitud va a cada eje. 1/1 es la sacudida de siempre; 1/0 un
            // golpe horizontal. Un selector de eje compartido no dejaba, por
            // ejemplo, un temblor casi todo horizontal con un poco de vertical.
            param(d, 0, EffectProperty::ParameterA, "Shake X",
                  0.01f, 0.0f, 2.0f, "%.2f");
            param(d, 1, EffectProperty::ParameterB, "Shake Y",
                  0.01f, 0.0f, 2.0f, "%.2f");
            d.defaults.params[0] = 1.0f; d.defaults.params[1] = 1.0f;
            d.suggestBase = 4.0f; d.freeSpeed = true;
            d.defaults.amount = 8.0f; d.defaults.speed = 8.0f;
            d.category = "Motion";
            d.detail = "Small beat-driven camera movement.";
        }
        {
            FxDescriptor& d = add(EffectType::Pulse, "pulse", "Pulse",
                                  FxKind::Transform, false,
                                  IM_COL32(97, 194, 229, 255));
            d.amount.label = "Scale pulse"; d.amount.max = 0.5f;
            d.amount.step = 0.001f;
            // El punto hacia el que late, en pixeles desde el centro del
            // lienzo. Cero es el centro: lo de siempre.
            param(d, 0, EffectProperty::ParameterA, "Center X",
                  1.0f, -4000.0f, 4000.0f, "%+.0f px");
            param(d, 1, EffectProperty::ParameterB, "Center Y",
                  1.0f, -4000.0f, 4000.0f, "%+.0f px");

            d.suggestBase = 0.03f; d.freeSpeed = true;
            param(d,2,paramProperty(2),"Response (0 classic, 1 soft, 2 spring)",1,0,2,"%.0f");
            param(d,3,paramProperty(3),"Hold",1,0,1000,"%.0f ms");
            param(d,4,paramProperty(4),"Rebound",.01f,0,1,"%.2f");
            param(d,5,paramProperty(5),"Oscillations",.05f,.1f,5,"%.2f");
            d.defaults.params[2]=1; d.defaults.params[4]=.65f; d.defaults.params[5]=1.5f;
            // New instances start gently; loading keeps the saved amount and
            // zero response parameters keep the published classic envelope.
            d.defaults.amount = 0.03f; d.defaults.speed = 2.0f;
            d.defaults.beatSync = true;
            d.defaults.waveform = EffectWaveform::BeatKick;
            d.defaults.audioBand = EffectAudioBand::Bass;
            d.defaults.audioThreshold = 0.08f; d.defaults.audioGain = 1.35f;
            // Smooth finite return instead of a sharp corner at the peak.
            d.defaults.attackMs = 45.0f; d.defaults.decayMs = 360.0f;
            d.defaults.audioWeight = 0.55f;
            d.category = "Motion";
            d.detail = "Musical scale impulse with bass detection.";
        }
        {
            FxDescriptor& d = add(EffectType::Blur, "blur", "Blur",
                                  FxKind::Post, false,
                                  IM_COL32(150, 138, 226, 255));
            d.amount.label = "Blur radius"; d.amount.max = 64.0f;
            d.amount.step = 0.1f; d.amount.format = "%.2f px";
            // Cuanto del radio va a cada eje, cada uno con su rombo. 1/1 es
            // el desenfoque de siempre; 1/0 es un barrido horizontal.
            param(d, 0, EffectProperty::ParameterA, "Blur X",
                  0.01f, 0.0f, 1.0f, "%.2f");
            param(d, 1, EffectProperty::ParameterB, "Blur Y",
                  0.01f, 0.0f, 1.0f, "%.2f");
            d.defaults.params[0] = 1.0f; d.defaults.params[1] = 1.0f;
            d.suggestBase = 8.0f;
            param(d,2,paramProperty(2),"Filter mix",.01f,0,1,"%.2f");
            param(d,3,paramProperty(3),"Kernel angle",.5f,-180,180,"%.1f deg");
            param(d,5,paramProperty(5),"Quality mode",1,0,1,"%.0f");
            d.defaults.params[2]=1; d.defaults.params[5]=1;
            d.defaults.amount = 10.0f; d.defaults.speed = 0.0f;
            d.category = "Focus";
            d.detail = "Soft mode uses two weighted image passes; Classic preserves old projects. X/Y control the two rotated axes.";
        }
        {
            FxDescriptor& d = add(EffectType::Spin, "spin", "Spin",
                                  FxKind::Transform, false,
                                  IM_COL32(238, 173, 71, 255));
            d.amount.max = 360.0f; d.amount.step = 0.1f;
            d.amount.format = "%.2f deg";
            d.freeSpeed = true;
            d.defaults.amount = 8.0f; d.defaults.speed = 1.0f;
            d.category = "Motion";
            d.detail = "Rotation modulation.";
        }
        {
            FxDescriptor& d = add(EffectType::Flicker, "flicker", "Flicker",
                                  FxKind::Transform, false,
                                  IM_COL32(228, 106, 177, 255));
            unitAmount(d);
            d.freeSpeed = true;
            d.defaults.amount = 0.25f; d.defaults.speed = 6.0f;
            d.category = "Light";
            d.detail = "Opacity modulation or short beat gate.";
        }
        {
            FxDescriptor& d = add(EffectType::Glow, "glow", "Glow",
                                  FxKind::Transform, false,
                                  IM_COL32(100, 224, 164, 255));
            d.amount.max = 160.0f; d.amount.step = 0.1f;
            d.amount.format = "%.2f px";
            d.suggestBase = 10.0f;
            d.defaults.amount = 10.0f; d.defaults.speed = 0.0f;
            d.suggestFullBand = true;
            d.amount.label="Glow radius";
            param(d,0,paramProperty(0),"Light strength",.01f,0,5,"%.2fx");
            param(d,1,paramProperty(1),"Highlight threshold",.005f,0,1,"%.3f");
            param(d,2,paramProperty(2),"Soft knee",.005f,.001f,1,"%.3f");
            param(d,3,paramProperty(3),"Spread",.01f,.1f,3,"%.2fx");
            param(d,4,paramProperty(4),"Filter mix",.01f,0,1,"%.2f");
            param(d,5,paramProperty(5),"Quality mode",1,0,1,"%.0f");
            d.defaults.params={{1.2f,.55f,.25f,1,1,1}};
            d.colorLabel="Light colour";
            d.category = "Light";
            d.detail = "Soft mode extracts image highlights with threshold, knee and coloured light. Classic keeps the old outline halo.";
        }
        {
            FxDescriptor& d = add(EffectType::CameraZoom, "camera-zoom",
                                  "Camera Zoom", FxKind::Transform, false,
                                  IM_COL32(88, 205, 188, 255));
            d.amount.label = "Zoom offset"; d.amount.min = -0.90f;
            d.amount.max = 2.0f; d.amount.step = 0.002f;
            d.amount.format = "%+.3f";
            // EL PUNTO HACIA EL QUE EMPUJA EL ZOOM, en pixeles desde el centro
            // del lienzo, X e Y por separado y cada uno con su rombo: un zoom
            // que se acerca a la cara en vez de al centro, o que se pasea. Cero
            // es el centro, o sea lo de siempre. Y el zoom vuelve a ser
            // uniforme: un eje que estira no es un zoom, es una deformacion.
            param(d, 0, EffectProperty::ParameterA, "Center X",
                  1.0f, -4000.0f, 4000.0f, "%+.0f px");
            param(d, 1, EffectProperty::ParameterB, "Center Y",
                  1.0f, -4000.0f, 4000.0f, "%+.0f px");
            // LA ROTACION QUE FALTABA. Grados a plena intensidad, alrededor
            // del mismo punto y con el mismo compas, audio o claves que el
            // zoom: el golpe de camara que acerca y ladea a la vez. Cero es lo
            // de siempre.
            param(d, 2, paramProperty(2), "Rotation", 0.5f, -180.0f, 180.0f, "%.1f deg");

            d.defaults.amount = 0.08f; d.defaults.speed = 0.0f;
            d.category = "Motion";
            d.detail = "Camera push/pull, with a rotation that follows it; keyframe it for reveals.";
        }
        {
            FxDescriptor& d = add(EffectType::BeatFlash, "beat-flash",
                                  "Beat Flash", FxKind::Draw, true,
                                  IM_COL32(250, 224, 135, 255));
            unitAmount(d);
            d.colorLabel = "Flash color"; d.suggestBase = 0.08f;
            d.defaults.amount = 0.09f; d.defaults.beatSync = true;
            d.defaults.waveform = EffectWaveform::BeatKick;
            d.defaults.audioBand = EffectAudioBand::Full;
            d.defaults.audioThreshold = 0.10f; d.defaults.audioGain = 1.25f;
            d.defaults.color = {{1.0f, 0.94f, 0.84f, 1.0f}};
            d.suggestFullBand = true;
            d.category = "Light";
            d.detail = "Subtle full-frame beat flash.";
        }
        {
            FxDescriptor& d = add(EffectType::Ripple, "ripple", "Ripple Rings",
                                  FxKind::Draw, true,
                                  IM_COL32(75, 188, 242, 255));
            unitAmount(d);
            param(d, 0, EffectProperty::ParameterA, "Ring width",
                  0.1f, 1.0f, 30.0f, "%.1f px");
            // El radio por eje: 1/1 redondos, 1/0.5 elipses tumbadas.
            param(d, 1, EffectProperty::ParameterB, "Radius X",
                  0.01f, 0.05f, 2.0f, "%.2f");
            param(d, 2, paramProperty(2), "Radius Y",
                  0.01f, 0.05f, 2.0f, "%.2f");
            // De donde salen, en pixeles desde el centro del lienzo.
            param(d, 3, paramProperty(3), "Center X",
                  1.0f, -4000.0f, 4000.0f, "%+.0f px");
            param(d, 4, paramProperty(4), "Center Y",
                  1.0f, -4000.0f, 4000.0f, "%+.0f px");
            d.defaults.params[1] = 1.0f; d.defaults.params[2] = 1.0f;
            d.colorLabel = "Ring color"; d.suggestBase = 0.4f;
            d.defaults.amount = 0.42f; d.defaults.params[0] = 4.0f;
            d.defaults.beatSync = true;
            d.defaults.waveform = EffectWaveform::BeatKick;
            d.defaults.audioBand = EffectAudioBand::Bass;
            d.defaults.audioThreshold = 0.08f;
            d.defaults.color = {{0.32f, 0.80f, 1.0f, 1.0f}};
            d.category = "Generators";
            d.detail = "Concentric beat rings.";
        }
        {
            FxDescriptor& d = add(EffectType::BeatParticles, "beat-particles",
                                  "Beat Particles", FxKind::Draw, true,
                                  IM_COL32(242, 155, 73, 255));
            unitAmount(d);
            param(d, 0, EffectProperty::ParameterA, "Particle count",
                  1.0f, 4.0f, 128.0f, "%.0f");
            param(d, 1, EffectProperty::ParameterB, "Particle travel",
                  0.02f, 0.1f, 4.0f, "%.2fx");
            // Un efecto puede declarar SEIS parametros y este usaba dos, asi
            // que la unica forma de suavizarlo era bajarle la intensidad -que
            // tambien lo apaga-. Con estos cuatro se le puede quitar violencia
            // sin quitarle presencia, que no es lo mismo.
            param(d, 2, paramProperty(2), "Particle size",
                  0.05f, 0.2f, 6.0f, "%.2fx");
            // 360 = a todas partes, que es lo que parece una explosion. Un
            // cono estrecho hacia arriba parece chispas o polen.
            param(d, 3, paramProperty(3), "Spread",
                  2.0f, 10.0f, 360.0f, "%.0f deg");
            // Negativo = flotan hacia arriba; positivo = caen. Es lo que mas
            // cambia el caracter: algo que sube despacio no se lee como
            // violento aunque vaya igual de lejos.
            param(d, 4, paramProperty(4), "Drift",
                  0.01f, -1.5f, 1.5f, "%+.2f");
            // Cuanto tardan en apagarse. Bajo = se van enseguida.
            param(d, 5, paramProperty(5), "Fade",
                  0.02f, 0.2f, 3.0f, "%.2f");
            d.colorLabel = "Particle color"; d.suggestBase = 0.5f;
            d.defaults.particleEngine=true;
            d.defaults.particleDesign.enabled=true;
            // POR DEFECTO, SUAVES. Antes salian veintidos a toda velocidad en
            // todas las direcciones: eso es un estallido, no un adorno.
            d.defaults.amount = 0.45f; d.defaults.params[0] = 14.0f;
            d.defaults.params[1] = 0.55f;
            d.defaults.params[2] = 1.0f;   // tamaño normal
            d.defaults.params[3] = 150.0f; // cono ancho, no circulo entero
            d.defaults.params[4] = -0.35f; // suben, despacio
            d.defaults.params[5] = 1.4f;   // se apagan sin prisa
            d.defaults.beatSync = true;
            d.defaults.waveform = EffectWaveform::BeatKick;
            d.defaults.audioBand = EffectAudioBand::Bass;
            d.defaults.audioThreshold = 0.10f;
            d.defaults.color = {{1.0f, 0.72f, 0.28f, 1.0f}};
            d.category = "Generators";
            d.detail = "Deterministic particles on hits; a cone, not a burst.";
        }
        {
            FxDescriptor& d = add(EffectType::Grain, "grain", "Film Grain",
                                  FxKind::Post, true,
                                  IM_COL32(166, 166, 174, 255));
            unitAmount(d);
            param(d, 0, EffectProperty::ParameterA, "Grain size",
                  0.05f, 1.0f, 12.0f, "%.2f px");
            d.freeSpeed = true;
            d.defaults.amount = 0.075f; d.defaults.params[0] = 1.5f;
            d.defaults.speed = 1.0f;
            d.category = "Finish";
            d.detail = "Animated film grain shader.";
        }
        {
            FxDescriptor& d = add(EffectType::ColorFilter, "color-filter",
                                  "Color Filter", FxKind::Post, true,
                                  IM_COL32(226, 111, 100, 255));
            unitAmount(d);
            param(d, 0, EffectProperty::ParameterA, "Saturation",
                  0.01f, 0.0f, 2.5f, "%.2fx");
            param(d, 1, EffectProperty::ParameterB, "Contrast",
                  0.01f, 0.1f, 2.5f, "%.2fx");
            d.colorLabel = "Filter color";
            d.defaults.amount = 0.34f;
            d.defaults.params[0] = 0.92f;  // saturacion
            d.defaults.params[1] = 1.06f;  // contraste
            d.defaults.color = {{1.0f, 0.78f, 0.68f, 1.0f}};
            d.defaults.speed = 0.0f;
            d.suggestFullBand = true;
            d.category = "Finish";
            d.detail = "Tint, saturation and contrast grade.";
        }
        {
            FxDescriptor& d = add(EffectType::Vignette, "vignette", "Vignette",
                                  FxKind::Post, true,
                                  IM_COL32(105, 101, 132, 255));
            unitAmount(d);
            param(d, 0, EffectProperty::ParameterA, "Vignette softness",
                  0.005f, 0.05f, 0.95f, "%.2f");
            // Cuanto de la vineta va a cada eje: 1/1 redonda, 1/0 solo los
            // lados, 0/1 solo arriba y abajo.
            param(d, 1, EffectProperty::ParameterB, "Vignette X",
                  0.01f, 0.0f, 1.0f, "%.2f");
            param(d, 2, paramProperty(2), "Vignette Y",
                  0.01f, 0.0f, 1.0f, "%.2f");
            // El centro, en pixeles desde el del cuadro: una vineta que
            // rodea la cara y no el centro.
            param(d, 3, paramProperty(3), "Center X",
                  1.0f, -4000.0f, 4000.0f, "%+.0f px");
            param(d, 4, paramProperty(4), "Center Y",
                  1.0f, -4000.0f, 4000.0f, "%+.0f px");
            d.defaults.params[1] = 1.0f; d.defaults.params[2] = 1.0f;
            d.defaults.amount = 0.38f; d.defaults.params[0] = 0.48f;
            d.defaults.speed = 0.0f;
            d.category = "Finish";
            d.detail = "Soft edge darkening.";
        }
        {
            FxDescriptor& d = add(EffectType::ChromaticAberration,
                                  "chromatic-aberration",
                                  "Chromatic Aberration", FxKind::Post, true,
                                  IM_COL32(98, 224, 216, 255));
            d.amount.label = "RGB separation"; d.amount.max = 32.0f;
            d.amount.step = 0.05f; d.amount.format = "%.2f px";
            // Cuanto de la separacion va a cada eje. 1/0 es la horizontal de
            // siempre; 0.7/0.7 la diagonal.
            param(d, 0, EffectProperty::ParameterA, "Offset X",
                  0.01f, 0.0f, 1.0f, "%.2f");
            param(d, 1, EffectProperty::ParameterB, "Offset Y",
                  0.01f, 0.0f, 1.0f, "%.2f");
            d.defaults.params[0] = 1.0f; d.defaults.params[1] = 0.0f;
            d.suggestBase = 1.5f;
            d.defaults.amount = 2.0f; d.defaults.speed = 0.0f;
            d.category = "Finish";
            d.detail = "RGB split for selected impacts.";
        }
        {
            FxDescriptor& d = add(EffectType::CrtScanlines, "crt-scanlines",
                                  "CRT Scanlines", FxKind::Post, true,
                                  IM_COL32(91, 209, 117, 255));
            unitAmount(d);
            param(d, 0, EffectProperty::ParameterA, "Line spacing",
                  0.05f, 1.0f, 16.0f, "%.2f px");
            // Horizontales -las de un tubo- y verticales -la rejilla de
            // apertura-, cada una con su peso. Las dos a la vez hacen
            // cuadricula.
            param(d, 1, EffectProperty::ParameterB, "Lines H",
                  0.01f, 0.0f, 1.0f, "%.2f");
            param(d, 2, paramProperty(2), "Lines V",
                  0.01f, 0.0f, 1.0f, "%.2f");
            // Donde caen las lineas, para cuadrarlas con lo que cubren: se
            // corren en X y en Y, en pixeles.
            param(d, 3, paramProperty(3), "Offset X",
                  0.25f, -64.0f, 64.0f, "%+.2f px");
            param(d, 4, paramProperty(4), "Offset Y",
                  0.25f, -64.0f, 64.0f, "%+.2f px");
            d.defaults.params[1] = 1.0f; d.defaults.params[2] = 0.0f;
            d.defaults.amount = 0.22f; d.defaults.params[0] = 2.5f;
            d.defaults.speed = 0.0f;
            d.category = "Finish";
            d.detail = "Configurable scanline shader.";
        }
        {
            FxDescriptor& d = add(EffectType::Glitch, "glitch", "Glitch",
                                  FxKind::Post, true,
                                  IM_COL32(214, 92, 160, 255));
            unitAmount(d);
            param(d, 0, EffectProperty::ParameterA, "Glitch bands",
                  1.0f, 4.0f, 64.0f, "%.0f");
            // Cuanto desgarro va a cada eje: filas que se corren en X -lo de
            // siempre- y columnas que se corren en Y.
            param(d, 1, EffectProperty::ParameterB, "Tear X",
                  0.01f, 0.0f, 1.0f, "%.2f");
            param(d, 2, paramProperty(2), "Tear Y",
                  0.01f, 0.0f, 1.0f, "%.2f");
            d.defaults.params[1] = 1.0f; d.defaults.params[2] = 0.0f;
            d.category = "Finish";
            d.detail = "Row tearing with colour split, on the beat grid.";
            d.freeSpeed = true;
            d.suggestBase = 0.35f;
            d.defaults.amount = 0.45f;
            d.defaults.params[0] = 24.0f;
            // Ocho cambios por segundo: mas rapido no se lee como desgarro,
            // se lee como ruido.
            d.defaults.speed = 8.0f;
            d.defaults.beatSync = true;
            d.defaults.waveform = EffectWaveform::BeatKick;
            d.defaults.audioBand = EffectAudioBand::Full;
            d.defaults.audioThreshold = 0.12f;
        }
        {
            FxDescriptor& d = add(EffectType::Pixelate, "pixelate", "Pixelate",
                                  FxKind::Post, true,
                                  IM_COL32(128, 176, 220, 255));
            // Aqui la intensidad ES el tamano del bloque, en pixeles. Por eso
            // su minimo es 1 y no 0: un bloque de cero pixeles no existe.
            d.amount.label = "Pixel size";
            d.amount.min = 1.0f; d.amount.max = 64.0f;
            d.amount.step = 0.5f; d.amount.format = "%.1f px";
            // Cuanto del bloque va a cada eje: 1/1 cuadrados, 1/0 tiras a lo
            // ancho. Un eje a cero es un pixel, o sea sin cuantizar por ahi.
            param(d, 0, EffectProperty::ParameterA, "Block X",
                  0.01f, 0.0f, 1.0f, "%.2f");
            param(d, 1, EffectProperty::ParameterB, "Block Y",
                  0.01f, 0.0f, 1.0f, "%.2f");
            // Donde empieza la rejilla, para cuadrar los bloques con lo que
            // cubren.
            param(d, 2, paramProperty(2), "Offset X",
                  1.0f, -512.0f, 512.0f, "%+.0f px");
            param(d, 3, paramProperty(3), "Offset Y",
                  1.0f, -512.0f, 512.0f, "%+.0f px");
            d.defaults.params[0] = 1.0f; d.defaults.params[1] = 1.0f;
            d.category = "Finish";
            d.detail = "Quantises the frame into blocks, the display last.";
            d.defaults.amount = 6.0f;
            d.defaults.speed = 0.0f;
        }
        {
            FxDescriptor& d = add(EffectType::Mirror, "mirror", "Mirror",
                                  FxKind::Post, true,
                                  IM_COL32(196, 142, 232, 255));
            d.amount.label = "Mix"; d.amount.max = 1.0f; d.amount.step = 0.005f;
            // El eje no es una cantidad, es una eleccion entre tres. Va como
            // parametro porque `FxParamSpec` no tiene listas, y el rotulo del
            // formato dice cual es cual: se lee en el propio control.
            param(d, 0, EffectProperty::ParameterA, "Axis",
                  1.0f, 0.0f, 2.0f, "%.0f  (0 H / 1 V / 2 XY)");
            param(d, 1, EffectProperty::ParameterB, "Fold",
                  0.005f, 0.0f, 1.0f, "%.3f");
            param(d,2,paramProperty(2),"Full-frame flip",1,0,1,"%.0f");
            d.category = "Distort";
            d.detail = "Folds the frame on itself; Axis 2 gives the 4-way look.";
            d.defaults.amount = 1.0f;
            d.defaults.speed = 0.0f;
            d.defaults.params[0] = 0.0f;   // horizontal, el espejo clasico
            d.defaults.params[1] = 0.5f;   // por el centro
        }
        {
            FxDescriptor& d = add(EffectType::Feedback, "feedback", "Feedback Trail",
                                  FxKind::Post, true,
                                  IM_COL32(232, 108, 148, 255));
            d.amount.label = "Trail"; d.amount.max = 0.99f; d.amount.step = 0.005f;
            // El zoom es lo que hace el TUNEL: por debajo de 1 la estela se
            // encoge hacia el centro y por encima se abre hacia fuera. En 1
            // exacto no hay tunel, solo arrastre.
            param(d, 0, EffectProperty::ParameterA, "Zoom",
                  0.002f, 0.90f, 1.12f, "%.3fx");
            param(d, 1, EffectProperty::ParameterB, "Spin",
                  0.05f, -8.0f, 8.0f, "%.2f deg");
            // Cuanto del tunel va a cada eje: 1/1 el de siempre, 1/0 solo se
            // abre a lo ancho.
            param(d, 2, paramProperty(2), "Zoom X",
                  0.01f, 0.0f, 1.0f, "%.2f");
            param(d, 3, paramProperty(3), "Zoom Y",
                  0.01f, 0.0f, 1.0f, "%.2f");
            d.defaults.params[2] = 1.0f; d.defaults.params[3] = 1.0f;
            d.category = "Focus";
            d.detail = "Blends the previous frame, zoomed and turned.";
            d.defaults.amount = 0.82f;
            d.defaults.params[0] = 1.02f;
            d.defaults.params[1] = 0.6f;
            d.defaults.speed = 0.0f;
        }
        for(auto& d:out) {
            d.defaults.refined=true;
            param(d,6,paramProperty(6),"Effect mix",.01f,0,1,"%.2f");
            param(d,7,paramProperty(7),"Clip fade in",1,0,5000,"%.0f ms");
            param(d,8,paramProperty(8),"Clip fade out",1,0,5000,"%.0f ms");
            d.defaults.params[6]=1;d.defaults.params[7]=60;d.defaults.params[8]=120;
            const auto details=fx::classicDetails(static_cast<int>(d.type));
            for(int i=0;i<3;++i) if(details[i].name) {
                const auto& p=details[i];param(d,9+i,paramProperty(9+i),p.name,p.step,p.min,p.max,p.format);d.defaults.params[9+i]=p.initial;
            }
            if(d.type==EffectType::Vignette) d.colorLabel="Edge colour";
        }
        static_assert(static_cast<int>(EffectType::Bloom)==19,"Published effect IDs must not move");
        // Por POSICION en el catalogo creativo, no por el numero de su tipo:
        // el numero de CreativeType salta -hay tipos internos en medio- y el
        // de EffectType tiene que ser consecutivo para indexar el catalogo.
        int creativeIndex=0;
        for (const auto& spec : fx::creativeCatalog()) {
            const auto type=static_cast<EffectType>(static_cast<int>(EffectType::Bloom)+creativeIndex+(creativeIndex>=13 ? 1 : 0));
            ++creativeIndex;
            FxDescriptor& d=add(type,spec.id,spec.name,FxKind::Post,false,IM_COL32(119,172,235,255));
            d.category=spec.category; d.detail=spec.detail; d.colorLabel=spec.colorLabel;
            unitAmount(d); d.amount.label="Mix"; d.defaults.amount=1;
            d.freeSpeed=spec.animated; d.defaults.speed=spec.animated ? .7f : 0;
            const auto values=fx::creativeDefaults(spec);
            if(type==EffectType::BlackBars) {d.amount.label="Bar amount";d.defaults.amount=.22f;}
            for (int i=0;i<6;++i) {
                const auto& p=spec.params[i];
                if (p.name) param(d,i,paramProperty(i),p.name,p.step,p.min,p.max,p.format);
                d.defaults.params[i]=p.initial;
            }
            std::copy(values.color.begin(),values.color.end(),d.defaults.color.begin());
            if(type==EffectType::TubeTV) {
                const fx::CreativeParam details[]={
                    {"TV sync period",2.5f,.1f,10,.05f,"%.2f s"},
                    {"TV scanline spacing",3,1,12,.1f,"%.1f px"},
                    {"TV noise",.015f,0,.3f,.005f},
                    {"TV grille",.12f,0,1,.01f},
                    {"TV vertical roll",0,-1,1,.005f},
                    {"TV jitter",0,0,30,.1f,"%.1f px"}};
                for(int i=0;i<6;++i) {
                    const auto& p=details[i];param(d,6+i,paramProperty(6+i),p.name,p.step,p.min,p.max,p.format);
                    d.defaults.params[6+i]=p.initial;
                }
            }
            if(spec.colorLabel) {
                d.defaults.animateColor=true;
                const char* names[]={"Red","Green","Blue"};
                for(int c=0;c<3;++c) {param(d,9+c,paramProperty(9+c),names[c],.005f,0,1,"%.3f");d.defaults.params[9+c]=values.color[c];}
            }
        }
        {
            // LA CAMARA 3D. Va despues de los creativos porque el catalogo
            // se indexa por el numero del tipo. Es de MASTER y no es un filtro
            // de imagen: se evalua al componer y mueve las tarjetas.
            FxDescriptor& d = add(EffectType::Camera3D, "camera-3d", "3D Camera",
                                  FxKind::Transform, true, IM_COL32(255, 196, 74, 255));
            unitAmount(d); d.amount.label = "Strength"; d.defaults.amount = 1.0f;
            param(d, 0, paramProperty(0), "Orbit X", 0.5f, -80.0f, 80.0f, "%.1f deg");
            param(d, 1, paramProperty(1), "Orbit Y", 0.5f, -80.0f, 80.0f, "%.1f deg");
            param(d, 2, paramProperty(2), "Dolly", 1.0f, -4000.0f, 4000.0f, "%+.0f px");
            param(d, 3, paramProperty(3), "Pan X", 1.0f, -4000.0f, 4000.0f, "%+.0f px");
            param(d, 4, paramProperty(4), "Pan Y", 1.0f, -4000.0f, 4000.0f, "%+.0f px");
            // El balanceo: la camara gira sobre su eje de mirada y el montaje
            // entero gira en pantalla, sin perspectiva nueva.
            param(d, 5, paramProperty(5), "Roll", 0.5f, -180.0f, 180.0f, "%.1f deg");
            d.defaults.params[0] = 18.0f; d.defaults.params[1] = -8.0f;
            d.defaults.speed = 0.0f;
            d.category = "Motion";
            d.detail = "Orbits, dollies, pans and rolls a real camera over the layers. Give layers depth (Object tab, 3D) and they move at different speeds: parallax. Key its parameters or link them to a pattern.";
        }
        std::sort(out.begin(),out.end(),[](const auto& a,const auto& b){return a.type<b.type;});
        return out;
    }();
    return catalog;
}
} // namespace fml
