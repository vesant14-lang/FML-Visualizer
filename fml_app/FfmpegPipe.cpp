#include "FfmpegPipe.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <atomic>
#include <system_error>
#include "FfmpegQueuedInput.hpp"

namespace fml {
namespace {

// Comillas al estilo de CreateProcess. Una ruta con espacios -«C:\Program
// Files\ffmpeg\bin\ffmpeg.exe»- se parte en dos argumentos sin esto, y el
// mensaje de error que sale entonces no menciona las comillas por ninguna
// parte.
std::string quoteArgument(const std::string& value) {
    if (!value.empty() &&
        value.find_first_of(" \t\"") == std::string::npos)
        return value;
    std::string out = "\"";
    std::size_t backslashes = 0;
    for (char c : value) {
        if (c == '\\') { ++backslashes; continue; }
        if (c == '"') {
            out.append(backslashes * 2 + 1, '\\');
            out += '"';
        } else {
            out.append(backslashes, '\\');
            out += c;
        }
        backslashes = 0;
    }
    out.append(backslashes * 2, '\\');
    out += '"';
    return out;
}

std::string buildCommandLine(const std::string& executable,
                             const std::vector<std::string>& arguments) {
    std::string line = quoteArgument(executable);
    for (const std::string& argument : arguments)
        line += " " + quoteArgument(argument);
    return line;
}

std::wstring widen(const std::string& value) {
    if (value.empty()) return std::wstring();
    const int length = MultiByteToWideChar(CP_UTF8, 0, value.c_str(),
                                           static_cast<int>(value.size()),
                                           nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(std::max(0, length)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()),
                        wide.data(), length);
    return wide;
}

// Ejecuta y devuelve lo que escriba, juntando salida normal y de error: ffmpeg
// escribe casi todo en la de error, incluida la version.
bool runCapturing(const std::string& executable,
                  const std::vector<std::string>& arguments,
                  std::string& out, unsigned long* exitCode=nullptr,
                  ULONGLONG timeoutMs=15000, const std::atomic_bool* cancel=nullptr) {
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES),nullptr,TRUE};
    HANDLE readEnd=nullptr,writeEnd=nullptr;
    if(!CreatePipe(&readEnd,&writeEnd,&security,0))return false;
    SetHandleInformation(readEnd,HANDLE_FLAG_INHERIT,0);
    STARTUPINFOW startup{};startup.cb=sizeof startup;
    startup.dwFlags=STARTF_USESTDHANDLES|STARTF_USESHOWWINDOW;startup.wShowWindow=SW_HIDE;
    startup.hStdOutput=startup.hStdError=writeEnd;
    auto line=widen(buildCommandLine(executable,arguments));line.push_back(L'\0');
    PROCESS_INFORMATION process{};
    const bool started=CreateProcessW(nullptr,line.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,
                                      nullptr,nullptr,&startup,&process)!=FALSE;
    CloseHandle(writeEnd);
    if(!started){CloseHandle(readEnd);return false;}
    const auto begin=GetTickCount64();bool ok=true;
    char buffer[4096];
    for(;;) {
        if((cancel && cancel->load()) || GetTickCount64()-begin>=timeoutMs) {
            out+="\nProcess cancelled or time limit exceeded.";ok=false;break;
        }
        DWORD available=0;
        if(!PeekNamedPipe(readEnd,nullptr,0,nullptr,&available,nullptr)) {
            if(GetLastError()!=ERROR_BROKEN_PIPE){ok=false;break;}
            if(WaitForSingleObject(process.hProcess,0)==WAIT_OBJECT_0)break;
            Sleep(10);continue;
        }
        if(available) {
            DWORD read=0;
            if(!ReadFile(readEnd,buffer,(std::min)(DWORD(sizeof buffer),available),&read,nullptr)){ok=false;break;}
            if(out.size()+read>1024u*1024){out+="\nProcess output limit exceeded.";ok=false;break;}
            out.append(buffer,read);
        } else {
            if(WaitForSingleObject(process.hProcess,0)==WAIT_OBJECT_0)break;
            Sleep(10);
        }
    }
    if(!ok){TerminateProcess(process.hProcess,ERROR_CANCELLED);WaitForSingleObject(process.hProcess,2000);}
    DWORD code=1;if(ok)GetExitCodeProcess(process.hProcess,&code);
    if(exitCode)*exitCode=code;
    CloseHandle(readEnd);CloseHandle(process.hProcess);CloseHandle(process.hThread);
    return ok;
}

std::string firstLine(const std::string& text) {
    const std::size_t end = text.find_first_of("\r\n");
    return end == std::string::npos ? text : text.substr(0, end);
}

}  // namespace

FfmpegInfo probeFfmpeg(const std::string& configuredPath) {
    FfmpegInfo info;
    // Si el usuario dijo cual, se prueba ESE y no se busca otro: usar uno
    // distinto del que pidio seria desobedecerle sin decirlo.
    info.path = configuredPath.empty() ? std::string("ffmpeg") : configuredPath;

    std::string version;
    if (!runCapturing(info.path, {"-hide_banner", "-version"}, version) ||
        version.find("ffmpeg version") == std::string::npos) {
        info.problem = configuredPath.empty()
            ? "no se encontro ffmpeg en el PATH"
            : "no se pudo ejecutar " + configuredPath;
        return info;
    }
    info.present = true;
    info.version = firstLine(version);

    // Que ffmpeg exista no basta: las compilaciones minimas vienen sin VP9, y
    // VP9 es justo lo que se venia a buscar. Preguntarlo ahora evita ofrecer un
    // formato que va a fallar al pulsar exportar.
    std::string encoders;
    runCapturing(info.path, {"-hide_banner", "-encoders"}, encoders);
    info.vp9 = encoders.find("libvpx-vp9") != std::string::npos;
    info.opus = encoders.find("libopus") != std::string::npos;
    if (!info.vp9)
        info.problem = "este ffmpeg no trae libvpx-vp9, que es el codificador "
                       "que lleva canal alfa";
    return info;
}

bool extractAudioWav(const std::string& ffmpeg, const std::filesystem::path& video,
                     const std::filesystem::path& wav, bool& hasAudio,
                     std::string& error, const std::atomic_bool* cancel) {
    hasAudio = false;
    error.clear();
    std::error_code ec;
    std::filesystem::create_directories(wav.parent_path(), ec);
    // Se escribe a un temporal y se renombra al final: un WAV a medias con
    // el nombre bueno se cargaria como si estuviera entero.
    const std::filesystem::path partial = [&]{auto p=wav;p+=L".parcial";return p;}();
    std::filesystem::remove(partial, ec);
    std::string output;
    unsigned long code = 1;
    const bool ran = runCapturing(ffmpeg.empty() ? std::string("ffmpeg") : ffmpeg, {
        "-hide_banner", "-loglevel", "error", "-y", "-i", video.u8string(),
        "-vn", "-map", "0:a:0", "-ac", "2", "-ar", "48000", "-acodec", "pcm_s16le",
        "-f", "wav", partial.u8string()}, output, &code, 30ull*60*1000, cancel);
    if (!ran) {
        std::filesystem::remove(partial,ec);
        error = firstLine(output.empty()?"Could not run FFmpeg.":output);
        return false;
    }
    if (code != 0) {
        std::filesystem::remove(partial, ec);
        // Sin pista de audio no es un fallo: es un video mudo, y se dice.
        if (output.find("Stream map '0:a:0' matches no streams") != std::string::npos ||
            output.find("does not contain any stream") != std::string::npos ||
            output.find("matches no streams") != std::string::npos)
            return true;
        error = firstLine(output.empty() ? "ffmpeg devolvio " + std::to_string(code)
                                         : output);
        return false;
    }
    const bool published=MoveFileExW(partial.c_str(),wav.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=FALSE;
    if (!published) {
        error = "Could not publish the WAV: " + std::error_code(int(GetLastError()),std::system_category()).message();
        return false;
    }
    hasAudio = true;
    return true;
}

// -----------------------------------------------------------------------------
struct FfmpegPipe::Impl {
    HANDLE errorRead = nullptr;
    PROCESS_INFORMATION process{};
    bool open = false;
    FfmpegQueuedInput input;
    bool blocked=false,finalizing=false,encoderWait=false,messageWait=false,finished=false,finishOk=false;
    std::chrono::steady_clock::time_point blockedAt,finishAt,messageAt;
    std::string finishError;
    void closeHandles() {
        if(process.hProcess)CloseHandle(process.hProcess);
        if(process.hThread)CloseHandle(process.hThread);
        if(errorRead)CloseHandle(errorRead);
        process={};errorRead=nullptr;open=false;
    }
};

FfmpegPipe::FfmpegPipe() : m_impl(std::make_unique<Impl>()) {}
FfmpegPipe::~FfmpegPipe() { abort(); }
bool FfmpegPipe::isOpen() const { return m_impl && m_impl->open; }
std::string FfmpegPipe::log() const { return m_impl ? m_impl->input.log() : std::string(); }
FfmpegQueueStats FfmpegPipe::queueStats() const {return m_impl?m_impl->input.snapshot():FfmpegQueueStats{};}

bool FfmpegPipe::open(const std::string& executable,
                      const std::vector<std::string>& arguments,
                      std::string& error) {
    abort();
    Impl& impl = *m_impl;
    impl.blocked=impl.finalizing=impl.encoderWait=impl.messageWait=impl.finished=impl.finishOk=false;
    impl.finishError.clear();
    SECURITY_ATTRIBUTES security{};
    security.nLength = sizeof security;
    security.bInheritHandle = TRUE;

    HANDLE inputRead = nullptr, inputWrite = nullptr;
    if (!CreatePipe(&inputRead, &inputWrite, &security, 1 << 20)) {
        error = "no se pudo crear la tuberia hacia ffmpeg";
        return false;
    }
    SetHandleInformation(inputWrite, HANDLE_FLAG_INHERIT, 0);
    HANDLE errorRead = nullptr, errorWrite = nullptr;
    if (!CreatePipe(&errorRead, &errorWrite, &security, 0)) {
        CloseHandle(inputRead);
        CloseHandle(inputWrite);
        error = "no se pudo crear la tuberia de mensajes de ffmpeg";
        return false;
    }
    SetHandleInformation(errorRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    startup.hStdInput = inputRead;
    startup.hStdOutput = errorWrite;
    startup.hStdError = errorWrite;

    std::wstring line = widen(buildCommandLine(executable, arguments));
    line.push_back(L'\0');
    const BOOL started = CreateProcessW(nullptr, line.data(), nullptr, nullptr,
                                        TRUE, CREATE_NO_WINDOW, nullptr, nullptr,
                                        &startup, &impl.process);
    CloseHandle(inputRead);
    CloseHandle(errorWrite);
    if (!started) {
        CloseHandle(inputWrite);
        CloseHandle(errorRead);
        error = "no se pudo ejecutar " + executable;
        return false;
    }
    impl.errorRead = errorRead;
    impl.open = true;
    try {impl.input.start(inputWrite,errorRead);}
    catch(...){abort();error="no se pudieron iniciar los hilos de ffmpeg";return false;}
    return true;
}

bool FfmpegPipe::write(const void* data, std::size_t bytes, std::string& error) {
    Impl& impl = *m_impl;
    if (!impl.open) { error = "ffmpeg no esta abierto"; return false; }
    return impl.input.submit(data,bytes,error);
}

bool FfmpegPipe::finish(std::string& error) {
    Impl& impl = *m_impl;
    if(impl.finished){error=impl.finishError;return impl.finishOk;}
    if (!impl.open) { error = "ffmpeg no esta abierto"; return false; }
    if(!impl.input.drain(error)){if(error.empty())error="cola de ffmpeg cancelada";abort();return false;}
    // Esperar de verdad: sin esto el fichero puede estar a medias cuando el
    // llamante vaya a comprobarlo, y el codigo de salida es lo unico que
    // distingue «termino» de «se murio a mitad».
    DWORD code = 1;
    if (WaitForSingleObject(impl.process.hProcess, 120000) != WAIT_OBJECT_0) {
        error="tiempo agotado al finalizar ffmpeg";abort();return false;
    }
    GetExitCodeProcess(impl.process.hProcess, &code);
    impl.input.finishMessages();
    impl.input.halt();impl.closeHandles();
    if (code != 0) {
        error = "ffmpeg termino con error";
        return false;
    }
    return true;
}

#include "FfmpegFinishPoll.inl"

void FfmpegPipe::abort() {
    if (!m_impl) return;
    Impl& impl = *m_impl;
    if (!impl.open) return;
    if (impl.process.hProcess) {
        TerminateProcess(impl.process.hProcess, 1);
        WaitForSingleObject(impl.process.hProcess, 5000);
    }
    impl.input.halt();impl.closeHandles();
}

// -----------------------------------------------------------------------------
bool writeWavPcm16(const std::string& path, const std::vector<short>& interleaved,
                   int sampleRate, int channels, std::string& error) {
    if (sampleRate <= 0 || channels <= 0) {
        error = "el WAV necesita frecuencia y canales validos";
        return false;
    }
    std::ofstream out(path, std::ios::binary);
    if (!out) { error = "no se pudo crear " + path; return false; }
    const std::uint32_t dataBytes =
        static_cast<std::uint32_t>(interleaved.size() * sizeof(short));
    const std::uint32_t byteRate =
        static_cast<std::uint32_t>(sampleRate * channels * 2);
    const auto put32 = [&](std::uint32_t value) {
        char bytes[4] = {static_cast<char>(value & 0xFF),
                         static_cast<char>((value >> 8) & 0xFF),
                         static_cast<char>((value >> 16) & 0xFF),
                         static_cast<char>((value >> 24) & 0xFF)};
        out.write(bytes, 4);
    };
    const auto put16 = [&](std::uint16_t value) {
        char bytes[2] = {static_cast<char>(value & 0xFF),
                         static_cast<char>((value >> 8) & 0xFF)};
        out.write(bytes, 2);
    };
    out.write("RIFF", 4);
    put32(36 + dataBytes);
    out.write("WAVE", 4);
    out.write("fmt ", 4);
    put32(16);
    put16(1);                                          // PCM sin comprimir
    put16(static_cast<std::uint16_t>(channels));
    put32(static_cast<std::uint32_t>(sampleRate));
    put32(byteRate);
    put16(static_cast<std::uint16_t>(channels * 2));   // alineacion de bloque
    put16(16);
    out.write("data", 4);
    put32(dataBytes);
    if (!interleaved.empty())
        out.write(reinterpret_cast<const char*>(interleaved.data()), dataBytes);
    if (!out) { error = "escritura incompleta en " + path; return false; }
    return true;
}

}  // namespace fml
