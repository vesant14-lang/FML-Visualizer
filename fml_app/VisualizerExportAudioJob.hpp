#pragma once
#include "../fml_core/Pcm16WaveWriter.hpp"
namespace fml {
struct VisualizerEditor::ExportAudioJob {
    audio::Pcm16WaveWriter writer;
    int rate=48000,channels=2,fps=60;
    float fromMs=0,toMs=0;
    std::uint64_t documentRevision=0,audioRevision=0;
    std::vector<std::string> tracks;
    std::vector<float> gains,pans;
};
}
