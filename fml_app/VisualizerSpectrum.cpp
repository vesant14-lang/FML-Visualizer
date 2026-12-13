#include "Visualizer.hpp"
#include "../fml_core/VisualSpectrumResponse.hpp"
#include <algorithm>
#include <cmath>
namespace fml {
namespace {float clamp01(float x){return std::clamp(x,0.f,1.f);}}
void VisualizerEditor::measureSpectrum(VisualizerHost& host,Layer& layer,float atMs) {
            const auto source=[&](double time,size_t count){return spectrumSourceBands(host,layer,time,count);};
            std::vector<float> measured;
            if(layer.spectrumTimelineResponse) measured=viz::spectrumResponse(atMs,layer.spectrumBandCount,
                layer.spectrumSmoothing,layer.spectrumNoiseFloor,layer.spectrumLowBand,layer.spectrumHighBand,source);
            else measured=source(atMs,std::clamp(layer.spectrumBandCount,8,128));
            // Inclinacion. El analisis ya devuelve el valor comprimido en
            // logaritmo, asi que para inclinar hay que DESHACER la compresion,
            // aplicar la ganancia por octava y volver a comprimir: multiplicar
            // el valor ya comprimido daria otra curva y una inclinacion que no
            // es la que pides.
            if (std::abs(layer.spectrumTilt) > 0.01f && measured.size() > 1) {
                const float k = std::log(41.0f);
                const double top = std::log2(16000.0 / 45.0);
                for (std::size_t band = 0; band < measured.size(); ++band) {
                    const double octaves = top * static_cast<double>(band) /
                        static_cast<double>(measured.size() - 1);
                    const float gain = static_cast<float>(
                        std::pow(10.0, layer.spectrumTilt * octaves / 20.0));
                    const float magnitude =
                        (std::exp(measured[band] * k) - 1.0f) / 40.0f;
                    measured[band] =
                        clamp01(std::log1p(magnitude * gain * 40.0f) / k);
                }
            }
            // El suavizado y las crestas viven en la CAPA. Antes habia un solo
            // buffer compartido y dos capas de espectro se pisaban la una a la
            // otra, asi que no se podian tener dos formas a la vez.
            const double delta=atMs-layer.spectrumLastMs;
            const bool reset=layer.spectrumLastMs<0 || delta<0 || delta>250;
            if (layer.spectrumTimelineResponse || reset || layer.spectrumSmoothed.size() != measured.size())
                layer.spectrumSmoothed = measured;
            else for (std::size_t band = 0; band < measured.size(); ++band)
                layer.spectrumSmoothed[band] = std::max(measured[band],
                    layer.spectrumSmoothed[band] * std::pow(clamp01(layer.spectrumSmoothing),float(delta*.06)));
            if (layer.spectrumTimelineResponse || reset || layer.spectrumPeakLevel.size() != measured.size())
                layer.spectrumPeakLevel = layer.spectrumSmoothed;
            else {
                // La cresta cae por TIEMPO, no por cuadro: a 30 fps y a 144
                // tiene que caer igual de rapido o el efecto depende del
                // ordenador que lo mire.
                const double elapsed = layer.spectrumLastMs < 0.0 ? 0.0
                    : std::max(0.0, static_cast<double>(atMs) - layer.spectrumLastMs);
                const float drop = static_cast<float>(
                    elapsed * 0.001 * std::max(0.0f, layer.spectrumPeakFall));
                for (std::size_t band = 0; band < measured.size(); ++band)
                    layer.spectrumPeakLevel[band] =
                        std::max(layer.spectrumSmoothed[band],
                                 layer.spectrumPeakLevel[band] - drop);
            }
            layer.spectrumLastMs = atMs;
            m_spectrum = layer.spectrumSmoothed;
}
}
