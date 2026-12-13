#pragma once
#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

namespace fml::viz {
struct MediaEntry { std::string source; bool video=false; };
inline std::string mediaPathKey(const std::string& source) {
    if(source.empty() || source.size()>32768 || source.find('\0')!=std::string::npos || source.find("://")!=std::string::npos) return {};
    auto key=std::filesystem::u8path(source).lexically_normal().generic_u8string();
#ifdef _WIN32
    for(char& c:key) if(c>='A' && c<='Z') c+=('a'-'A');
#endif
    return key;
}
struct MediaLibrary {
    static constexpr size_t maxEntries=8192;
    std::vector<MediaEntry> entries;
    bool remember(const std::string& source,bool video) {
        const auto key=mediaPathKey(source); if(key.empty()) return false;
        if(std::any_of(entries.begin(),entries.end(),[&](const auto& e){return e.video==video && mediaPathKey(e.source)==key;})) return true;
        if(entries.size()>=maxEntries) return false;
        entries.push_back({source,video}); return true;
    }
    void forget(const std::string& source,bool video) {
        const auto key=mediaPathKey(source);
        entries.erase(std::remove_if(entries.begin(),entries.end(),[&](const auto& e){return e.video==video && mediaPathKey(e.source)==key;}),entries.end());
    }
};
} // namespace fml::viz
