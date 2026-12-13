#include "Visualizer.hpp"
#include "UiText.hpp"
#include "../../third_party/json.hpp"
#include <algorithm>
#include <system_error>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
namespace fml {
std::string VisualizerEditor::serializeExportOptions() const {
    return nlohmann::json{{"fps",m_export.fps},{"bitrateMbps",m_export.bitrateMbps},
        {"width",m_export.width},{"height",m_export.height}}.dump();
}
void VisualizerEditor::restoreExportOptions(const std::string& text) {
    auto j=nlohmann::json::parse(text,nullptr,false);
    if(!j.is_object())return;
    auto bounded=[&](const char* key,int fallback,int lo,int hi) {
        if(!j.contains(key) || !j[key].is_number_integer())return fallback;
        return int(std::clamp(j[key].get<int64_t>(),int64_t(lo),int64_t(hi)));
    };
    m_export.fps=bounded("fps",m_export.fps,1,60);
    m_export.bitrateMbps=bounded("bitrateMbps",m_export.bitrateMbps,1,200);
    m_export.width=bounded("width",0,0,8192);m_export.height=bounded("height",0,0,8192);
    if((m_export.width>0 && m_export.width<64) || (m_export.height>0 && m_export.height<64))
        m_export.width=m_export.height=0;
}
std::vector<std::string> VisualizerEditor::relativeImportedAudioPaths() const {
    std::vector<std::string> result;
    for(const auto& p:m_audioImported)result.push_back(relativeToDocument(p));
    return result;
}
void VisualizerEditor::restoreDocumentAudio(const std::string& text) {
    auto root=nlohmann::json::parse(text,nullptr,false);
    m_audioImported.clear();
    if(!root.is_object() || !root.contains("audioImported") || !root["audioImported"].is_array())return;
    const auto rel=root.value("audioImportedRelative",nlohmann::json::array());
    size_t index=0;
    for(const auto& entry:root["audioImported"]) {
        const size_t i=index++;
        if(!entry.is_string())continue;
        auto source=entry.get<std::string>();
        if(rel.is_array() && i<rel.size() && rel[i].is_string() && !m_projectPath.empty()) {
            const auto relative=std::filesystem::u8path(rel[i].get<std::string>());
            std::error_code ec;
            if(!relative.empty() && relative.is_relative()) {
                auto candidate=(m_projectPath.parent_path()/relative).lexically_normal();
                if(std::filesystem::is_regular_file(candidate,ec))source=candidate.u8string();
            }
        }
        m_audioImported.push_back(source);
    }
}
bool VisualizerEditor::publishDocumentFile(const std::filesystem::path& temporary) {
#ifdef _WIN32
    if(MoveFileExW(temporary.c_str(),m_projectPath.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
        return true;
    const auto error=std::error_code(int(GetLastError()),std::system_category()).message();
#else
    std::error_code ec;std::filesystem::rename(temporary,m_projectPath,ec);
    if(!ec)return true;
    const auto error=ec.message();
#endif
    // Keep both the previous document and the complete temporary for recovery.
    m_status=std::string(uiText("Could not replace the visualizer project"))+": "+error;
    return false;
}
}

