// Encoder startup is separate from audio preparation and the editor UI.
bool VisualizerEditor::startFfmpegExport() {
    const bool prores=m_export.format==ExportFormat::ProRes;
    std::vector<std::string> arguments = {
        "-hide_banner", "-loglevel", "error", "-y",
        "-f", "rawvideo", "-pix_fmt", "rgba",
        "-s", std::to_string(m_export.width) + "x" +
              std::to_string(m_export.height),
        "-r", std::to_string(std::max(1, m_export.fps)),
        "-i", "-",
    };
    if(m_export.wantsAudio && !m_exportAudioTemp.empty()) {
        arguments.push_back("-i");arguments.push_back(m_exportAudioTemp.u8string());
    }
    arguments.push_back("-c:v");
    if (prores) {
        // ProRes 4444 es el que conserva la alfa de verdad. Se paga en
        // tamano -no comprime como VP9- y a cambio es lo que entiende
        // cualquier editor de video.
        arguments.push_back("prores_ks");
        arguments.push_back("-profile:v");
        arguments.push_back("4444");
        arguments.push_back("-pix_fmt");
        arguments.push_back("yuva444p10le");
    } else {
        arguments.push_back("libvpx-vp9");
        // `yuv420p` y no `yuva420p`: en ffmpeg 9.0.1 el encoder acepta
        // la alfa pero no llega al fichero -medido: el pixel vuelve
        // opaco-, asi que pedirla solo serviria para prometer algo que
        // no se cumple.
        arguments.push_back("-pix_fmt");
        arguments.push_back("yuv420p");
        arguments.push_back("-b:v");
        arguments.push_back(std::to_string(
            std::max(1, m_export.bitrateMbps)) + "M");
    }
    if (!m_exportAudioTemp.empty()) {
        arguments.push_back("-c:a");
        // El MOV no lleva Opus; PCM es lo que siempre entra.
        arguments.push_back(prores ? "pcm_s16le"
            : (m_ffmpegInfo.opus ? "libopus" : "libvorbis"));
        arguments.push_back("-shortest");
    }
    arguments.push_back(m_export.tempPath.u8string());


    m_ffmpeg=std::make_unique<FfmpegPipe>();
    if(!m_ffmpeg->open(m_ffmpegInfo.path,arguments,m_export.error)) {
        m_ffmpeg.reset();return false;
    }
    m_status=uiText("Exporting...");return true;
}
