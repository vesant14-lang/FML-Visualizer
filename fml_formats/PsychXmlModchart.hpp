#pragma once
#include "PsychSource.hpp"
#include "XmlModchartPort.hpp"

namespace fml { namespace psych {
inline std::map<std::string,std::string> xmlShaderDefaults(
        const std::vector<fs::path>& roots, const std::vector<std::string>& shaders) {
    std::map<std::string,std::string> result;
    for (const auto& shader : shaders) {
        if (!relativeKey(shader)) continue;
        const auto source = resolve(roots, "shaders/" + shader + ".txt");
        if (!source.empty()) {
            std::error_code ec; const auto size = fs::file_size(source,ec);
            // Oversized/unreadable sidecars become explicit parser errors.
            if (ec || size > 65536) result[shader] = std::string(65537,' ');
            else {
                auto bytes = read(source);
                result[shader] = bytes.size() == size ? std::move(bytes) : std::string(65537,' ');
            }
        }
    }
    return result;
}
inline XmlModchartPort portXml(const std::string& source, const TimeMap& timing,
        const std::vector<fs::path>& roots, XmlDurationUnit unit = XmlDurationUnit::Steps) {
    auto result = portXmlModchart(source,timing,unit);
    if (!result.recognized || result.shaders.empty()) return result;
    return portXmlModchart(source,timing,unit,xmlShaderDefaults(roots,result.shaders));
}
} }
