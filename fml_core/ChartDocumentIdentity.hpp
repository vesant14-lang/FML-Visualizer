// Identidad inmutable de un documento de chart abierto por FML.
//
// El editor de charts trabaja sobre un modelo vivo que App sustituye al cargar
// otra cancion. La ruta de escritura, en cambio, pertenece al documento que
// se abrio. Guardar solo es seguro cuando ambas identidades coinciden.
#pragma once

#include <cctype>
#include <string>

namespace fml {

struct ChartDocumentIdentity {
    std::string workspaceRoot;
    std::string songVirtualPath;
    std::string songId;
    std::string difficulty;
    std::string variant;

    bool empty() const {
        return workspaceRoot.empty() || songVirtualPath.empty() ||
               songId.empty() || difficulty.empty();
    }
};

inline std::string normalizeDocumentIdentityPart(std::string value) {
    // La VFS usa '/', pero aceptar '\\' evita que una ruta de Windows rompa la
    // comparacion. Codename/FML se ejecuta en Windows y sus ids son ASCII en
    // la practica; no se intenta hacer case-folding Unicode aqui.
    for (char& c : value) {
        if (c == '\\') c = '/';
        else c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    while (value.size() > 1 && value.back() == '/') value.pop_back();
    return value;
}

inline bool sameChartDocument(const ChartDocumentIdentity& a,
                              const ChartDocumentIdentity& b) {
    return !a.empty() && !b.empty() &&
           normalizeDocumentIdentityPart(a.workspaceRoot) ==
               normalizeDocumentIdentityPart(b.workspaceRoot) &&
           normalizeDocumentIdentityPart(a.songVirtualPath) ==
               normalizeDocumentIdentityPart(b.songVirtualPath) &&
           normalizeDocumentIdentityPart(a.songId) ==
               normalizeDocumentIdentityPart(b.songId) &&
           normalizeDocumentIdentityPart(a.difficulty) ==
               normalizeDocumentIdentityPart(b.difficulty) &&
           normalizeDocumentIdentityPart(a.variant) == normalizeDocumentIdentityPart(b.variant);
}

inline std::string chartDocumentLabel(const ChartDocumentIdentity& document) {
    if (document.empty()) return "<no chart document>";
    return document.songId + "/" + (document.variant.empty() ? "" : document.variant + "/") + document.difficulty;
}

}  // namespace fml
