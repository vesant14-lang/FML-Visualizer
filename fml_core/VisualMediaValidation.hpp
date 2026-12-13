#pragma once
#include "VisualMediaLibrary.hpp"
#include <fstream>
#include <system_error>
namespace fml::viz {
enum class MediaFileProblem { None, InvalidPath, Missing, Empty, Unreadable };
// Read-only preflight; container decoding still belongs to the media backend.
// Never creates or rewrites a source, and never claims a codec is supported.
inline MediaFileProblem inspectMediaFile(const std::string& source) {
    try {
        if(mediaPathKey(source).empty()) return MediaFileProblem::InvalidPath;
        const auto path=std::filesystem::u8path(source);
        std::error_code ec;
        if(!std::filesystem::is_regular_file(path,ec)) return MediaFileProblem::Missing;
        const auto size=std::filesystem::file_size(path,ec);
        if(ec) return MediaFileProblem::Unreadable;
        if(!size) return MediaFileProblem::Empty;
        std::ifstream stream(path,std::ios::binary);
        char first=0;
        if(!stream.get(first)) return MediaFileProblem::Unreadable;
        return MediaFileProblem::None;
    } catch(const std::exception&) { return MediaFileProblem::InvalidPath; }
}
} // namespace fml::viz
