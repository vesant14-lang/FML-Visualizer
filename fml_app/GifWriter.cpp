#include "GifWriter.hpp"

// Solo las declaraciones: la implementacion de stb_image_write ya vive en
// GlRenderer.cpp para la app y en el arnes para las pruebas.
#include "../../third_party/stb_image_write.h"

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <limits>

namespace fml {
namespace {

constexpr std::size_t kMaximumGifBytes = 384u * 1024u * 1024u;

void byte(std::vector<std::uint8_t>& out, std::uint8_t value) {
    out.push_back(value);
}

void little16(std::vector<std::uint8_t>& out, int value) {
    byte(out, static_cast<std::uint8_t>(value & 0xff));
    byte(out, static_cast<std::uint8_t>((value >> 8) & 0xff));
}

void text(std::vector<std::uint8_t>& out, const char* value, std::size_t count) {
    out.insert(out.end(), value, value + count);
}

std::array<std::uint8_t, 256 * 3> makePalette() {
    std::array<std::uint8_t, 256 * 3> palette{};
    // 0 queda reservado a transparencia. 1..216 forman un cubo RGB 6x6x6.
    int index = 1;
    for (int r = 0; r < 6; ++r)
        for (int g = 0; g < 6; ++g)
            for (int b = 0; b < 6; ++b) {
                palette[static_cast<std::size_t>(index) * 3 + 0] =
                    static_cast<std::uint8_t>(r * 51);
                palette[static_cast<std::size_t>(index) * 3 + 1] =
                    static_cast<std::uint8_t>(g * 51);
                palette[static_cast<std::size_t>(index) * 3 + 2] =
                    static_cast<std::uint8_t>(b * 51);
                ++index;
            }
    // Una rampa de grises conserva mejor contornos y sprites monocromos.
    for (int gray = 0; gray < 32; ++gray, ++index) {
        const std::uint8_t value = static_cast<std::uint8_t>(
            std::lround(gray * 255.0 / 31.0));
        palette[static_cast<std::size_t>(index) * 3 + 0] = value;
        palette[static_cast<std::size_t>(index) * 3 + 1] = value;
        palette[static_cast<std::size_t>(index) * 3 + 2] = value;
    }
    return palette;
}

int squaredDistance(int r, int g, int b, int pr, int pg, int pb) {
    const int dr = r - pr, dg = g - pg, db = b - pb;
    return dr * dr + dg * dg + db * db;
}

std::uint8_t paletteIndex(const std::uint8_t* rgba) {
    if (rgba[3] < 128) return 0;
    const int r = rgba[0], g = rgba[1], b = rgba[2];
    const int qr = std::clamp(static_cast<int>(std::lround(r / 51.0)), 0, 5);
    const int qg = std::clamp(static_cast<int>(std::lround(g / 51.0)), 0, 5);
    const int qb = std::clamp(static_cast<int>(std::lround(b / 51.0)), 0, 5);
    const int cubeIndex = 1 + qr * 36 + qg * 6 + qb;
    const int luminance = (r * 54 + g * 183 + b * 19) >> 8;
    const int grayStep = std::clamp(
        static_cast<int>(std::lround(luminance * 31.0 / 255.0)), 0, 31);
    const int grayValue = static_cast<int>(std::lround(grayStep * 255.0 / 31.0));
    return static_cast<std::uint8_t>(
        squaredDistance(r, g, b, grayValue, grayValue, grayValue) <
                squaredDistance(r, g, b, qr * 51, qg * 51, qb * 51)
            ? 217 + grayStep : cubeIndex);
}

class BitWriter {
public:
    void code(int value, int width) {
        m_bits |= static_cast<std::uint32_t>(value) << m_count;
        m_count += width;
        while (m_count >= 8) {
            m_bytes.push_back(static_cast<std::uint8_t>(m_bits & 0xff));
            m_bits >>= 8;
            m_count -= 8;
        }
    }

    std::vector<std::uint8_t> finish() {
        if (m_count > 0) m_bytes.push_back(static_cast<std::uint8_t>(m_bits & 0xff));
        return std::move(m_bytes);
    }

private:
    std::vector<std::uint8_t> m_bytes;
    std::uint32_t m_bits = 0;
    int m_count = 0;
};

std::vector<std::uint8_t> encodeLzwLiterals(const std::vector<std::uint8_t>& pixels) {
    // El codigo minimo es 8: clear=256, end=257 y los literales son 0..255.
    // Reiniciar cada 240 literales mantiene siempre 9 bits. No intenta una
    // compresion agresiva, pero evita una tabla LZW grande y es determinista.
    constexpr int clearCode = 256;
    constexpr int endCode = 257;
    constexpr int resetEvery = 240;
    BitWriter bits;
    bits.code(clearCode, 9);
    int sinceReset = 0;
    for (std::uint8_t pixel : pixels) {
        bits.code(pixel, 9);
        if (++sinceReset == resetEvery) {
            bits.code(clearCode, 9);
            sinceReset = 0;
        }
    }
    bits.code(endCode, 9);
    return bits.finish();
}

void dataBlocks(std::vector<std::uint8_t>& out,
                const std::vector<std::uint8_t>& data) {
    std::size_t offset = 0;
    while (offset < data.size()) {
        const std::size_t count = std::min<std::size_t>(255, data.size() - offset);
        byte(out, static_cast<std::uint8_t>(count));
        out.insert(out.end(), data.begin() + static_cast<std::ptrdiff_t>(offset),
                   data.begin() + static_cast<std::ptrdiff_t>(offset + count));
        offset += count;
    }
    byte(out, 0);
}

bool replaceAtomically(const std::filesystem::path& temporary,
                       const std::filesystem::path& destination,
                       std::string& error) {
#ifdef _WIN32
    if (MoveFileExW(temporary.c_str(), destination.c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    error = "Windows could not replace the destination (error " +
            std::to_string(GetLastError()) + ")";
    DeleteFileW(temporary.c_str());
    return false;
#else
    std::error_code moveError;
    std::filesystem::rename(temporary, destination, moveError);
    if (!moveError) return true;
    std::error_code cleanupError;
    std::filesystem::remove(temporary, cleanupError);
    error = moveError.message();
    return false;
#endif
}

}  // namespace

GifWriteResult writeAnimatedGif(const std::filesystem::path& destination,
                                const PreparedGifAnimation& animation) {
    GifWriteResult result;
    if (destination.empty()) {
        result.error = "empty GIF destination";
        return result;
    }
    if (animation.width <= 0 || animation.height <= 0 ||
        animation.width > 4096 || animation.height > 4096) {
        result.error = "GIF dimensions must be between 1 and 4096 pixels";
        return result;
    }
    if (animation.frames.empty() || animation.frames.size() > 512) {
        result.error = "GIF must contain between 1 and 512 frames";
        return result;
    }
    const std::size_t pixelCount = static_cast<std::size_t>(animation.width) *
                                   static_cast<std::size_t>(animation.height);
    if (pixelCount > std::numeric_limits<std::size_t>::max() / 4) {
        result.error = "GIF frame is too large";
        return result;
    }
    for (const GifRgbaFrame& frame : animation.frames) {
        if (frame.rgba.size() != pixelCount * 4) {
            result.error = "a GIF frame has an invalid RGBA size";
            return result;
        }
    }

    const auto palette = makePalette();
    std::vector<std::uint8_t> output;
    const std::size_t estimated = 13u + palette.size() +
        animation.frames.size() * (32u + pixelCount * 10u / 8u);
    if (estimated > kMaximumGifBytes) {
        result.error = "the encoded GIF would exceed the 384 MB safety limit";
        return result;
    }
    output.reserve(estimated);
    text(output, "GIF89a", 6);
    little16(output, animation.width);
    little16(output, animation.height);
    byte(output, 0xf7);  // global palette, 8-bit color resolution, 256 entries
    byte(output, 0);     // transparent/background palette index
    byte(output, 0);     // square pixels
    output.insert(output.end(), palette.begin(), palette.end());

    if (animation.loop) {
        const std::uint8_t loopExtension[] = {
            0x21, 0xff, 0x0b, 'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0',
            0x03, 0x01, 0x00, 0x00, 0x00
        };
        output.insert(output.end(), std::begin(loopExtension), std::end(loopExtension));
    }

    const int fps = std::clamp(animation.fps, 1, 100);
    // Solo se aceptan retardos explicitos si cubren todos los frames; medio
    // vector seria peor que ninguno, porque el resto quedaria mudo.
    const bool perFrameDelays =
        animation.frameDelaysCs.size() == animation.frames.size();
    std::vector<std::uint8_t> indexed(pixelCount);
    for (std::size_t frameIndex = 0; frameIndex < animation.frames.size(); ++frameIndex) {
        const GifRgbaFrame& source = animation.frames[frameIndex];
        for (std::size_t pixel = 0; pixel < pixelCount; ++pixel)
            indexed[pixel] = paletteIndex(source.rgba.data() + pixel * 4);

        // El ritmo uniforme se acumula sobre el indice en vez de repartir un
        // retardo fijo: con 24 fps eso son 4 cs de media sin ir perdiendo el
        // resto frame a frame.
        const int startCs = static_cast<int>(std::lround(
            frameIndex * 100.0 / fps));
        const int endCs = static_cast<int>(std::lround(
            (frameIndex + 1) * 100.0 / fps));
        const int delay = perFrameDelays
            ? std::clamp(animation.frameDelaysCs[frameIndex], 1, 65535)
            : std::max(1, endCs - startCs);
        byte(output, 0x21); byte(output, 0xf9); byte(output, 0x04);
        byte(output, 0x09);  // restore background + transparent color flag
        little16(output, delay);
        byte(output, 0); byte(output, 0);

        byte(output, 0x2c);
        little16(output, 0); little16(output, 0);
        little16(output, animation.width); little16(output, animation.height);
        byte(output, 0);  // usa la paleta global, sin interlace
        byte(output, 8);  // LZW minimum code size
        dataBlocks(output, encodeLzwLiterals(indexed));
        if (output.size() > kMaximumGifBytes) {
            result.error = "the encoded GIF exceeded the 384 MB safety limit";
            return result;
        }
    }
    byte(output, 0x3b);

    std::error_code directoryError;
    const std::filesystem::path parent = destination.parent_path();
    if (!parent.empty() && !std::filesystem::is_directory(parent, directoryError)) {
        result.error = "GIF destination folder does not exist";
        return result;
    }
    std::filesystem::path temporary = destination;
    temporary += ".fml-gif-tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file) {
            result.error = "could not open the temporary GIF file";
            return result;
        }
        file.write(reinterpret_cast<const char*>(output.data()),
                   static_cast<std::streamsize>(output.size()));
        file.flush();
        if (!file) {
            result.error = "could not finish writing the temporary GIF file";
            file.close();
            std::error_code cleanupError;
            std::filesystem::remove(temporary, cleanupError);
            return result;
        }
    }
    if (!replaceAtomically(temporary, destination, result.error)) return result;
    result.ok = true;
    result.bytes = output.size();
    return result;
}

GifWriteResult writeMountedPng(const std::filesystem::path& destination,
                               const PreparedGifAnimation& animation,
                               std::size_t frameIndex) {
    GifWriteResult result;
    if (animation.width <= 0 || animation.height <= 0) {
        result.error = "the mounted frame has no canvas";
        return result;
    }
    if (frameIndex >= animation.frames.size()) {
        result.error = "the frame to export no longer exists";
        return result;
    }
    const std::vector<std::uint8_t>& rgba = animation.frames[frameIndex].rgba;
    const std::size_t expected = static_cast<std::size_t>(animation.width) *
                                 static_cast<std::size_t>(animation.height) * 4;
    if (rgba.size() != expected) {
        result.error = "the mounted frame does not match its canvas";
        return result;
    }
    std::vector<std::uint8_t> encoded;
    stbi_write_png_to_func(
        [](void* context, void* data, int size) {
            auto* sink = static_cast<std::vector<std::uint8_t>*>(context);
            const auto* bytes = static_cast<const std::uint8_t*>(data);
            sink->insert(sink->end(), bytes, bytes + size);
        },
        &encoded, animation.width, animation.height, 4, rgba.data(),
        animation.width * 4);
    if (encoded.empty()) {
        result.error = "the PNG encoder produced no data";
        return result;
    }

    std::error_code directoryError;
    const std::filesystem::path parent = destination.parent_path();
    if (!parent.empty() && !std::filesystem::is_directory(parent, directoryError)) {
        result.error = "PNG destination folder does not exist";
        return result;
    }
    std::filesystem::path temporary = destination;
    temporary += ".fml-png-tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file) {
            result.error = "could not open the temporary PNG file";
            return result;
        }
        file.write(reinterpret_cast<const char*>(encoded.data()),
                   static_cast<std::streamsize>(encoded.size()));
        file.flush();
        if (!file) {
            result.error = "could not finish writing the temporary PNG file";
            file.close();
            std::error_code cleanupError;
            std::filesystem::remove(temporary, cleanupError);
            return result;
        }
    }
    if (!replaceAtomically(temporary, destination, result.error)) return result;
    result.ok = true;
    result.bytes = encoded.size();
    return result;
}

}  // namespace fml
