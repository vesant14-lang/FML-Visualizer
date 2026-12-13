// Declarative shader sidecars: "uniform value [value ...]". Never execute text.
#pragma once
#include "../../third_party/json.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <locale>
#include <sstream>
#include <string>
#include <vector>

namespace fml {
struct ShaderDefaults {
    nlohmann::ordered_json values = nlohmann::ordered_json::object();
    std::vector<std::string> issues;
};
inline ShaderDefaults parseShaderDefaults(std::string text) {
    ShaderDefaults out;
    if (text.size() > 65536) {
        out.issues.push_back("El archivo de valores iniciales supera 64 KiB.");
        return out;
    }
    if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);
    std::istringstream lines(text);
    std::string line;
    int number = 0;
    while (std::getline(lines, line)) {
        ++number;
        const auto comment = std::min(line.find('#'), line.find("//"));
        if (comment != std::string::npos) line.resize(comment);
        std::istringstream parts(line);
        std::string name, token;
        if (!(parts >> name)) continue;
        bool valid = (std::isalpha(static_cast<unsigned char>(name[0])) || name[0] == '_');
        for (const unsigned char c : name) valid &= std::isalnum(c) || c == '_';
        auto values = nlohmann::ordered_json::array();
        while (parts >> token) {
            if (values.size() >= 64) { valid = false; break; }
            if (token == "true" || token == "false") values.push_back(token == "true");
            else {
                std::istringstream value(token); value.imbue(std::locale::classic());
                double parsed = 0;
                if (!(value >> parsed) || value.peek() != std::char_traits<char>::eof() || !std::isfinite(parsed)) valid = false;
                else values.push_back(parsed);
            }
        }
        if (!valid || values.empty()) {
            out.issues.push_back("Linea " + std::to_string(number) + ": se esperaba un uniform y valores literales finitos.");
            continue;
        }
        out.values[name] = values.size() == 1 ? values[0] : values;
    }
    return out;
}
} // namespace fml
