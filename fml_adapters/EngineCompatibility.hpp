#pragma once

#include "../fml_core/Model.hpp"
#include "../fml_core/Diagnostics.hpp"
#include "../fml_io/Vfs.hpp"
#include <filesystem>
#include <vector>

namespace fml {

struct EngineRelease {
    std::string id, family, version, channel, commit;
    int runtimeApi = 1;
    bool variants = false, difficultyMetaBug = false, extendedAssets = false;
    bool legacyIconWidth = false, splitVocals = true;
    std::string validation = "source-audited; gameplay not certified";
};

struct EngineVersionDetection {
    std::string family, releaseId, version, channel, commit, binaryVersion, sha256;
    std::string executable, modVersion;
    std::vector<std::string> evidence, conflicts;
    float confidence = 0;
    int declaredModApi = 0;
    bool exactReference = false;
};

const std::vector<EngineRelease>& engineReleases();
const EngineRelease* findEngineRelease(const std::string& id);
// Bounded, read-only inspection. Does not execute an EXE or change a destination.
std::vector<EngineVersionDetection> detectEngineVersions(
    const std::filesystem::path& input, const std::string& family, DiagnosticSink& sink);
EngineVersionDetection inspectEngineVersion(const std::filesystem::path& executable);
EngineProfile codenameReleaseProfile(const std::string& releaseId, int modApi = 0);
void applyCodenameModFlags(EngineProfile& profile, const Vfs& vfs);
int declaredCodenameModApi(const std::filesystem::path& root);

} // namespace fml
