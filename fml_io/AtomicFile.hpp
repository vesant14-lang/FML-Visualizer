#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace fml {
enum class FileCommitStatus { Committed, Conflict, Busy, IoError };
struct FileCommitResult {
    FileCommitStatus status = FileCommitStatus::IoError;
    std::string detail;
    explicit operator bool() const { return status == FileCommitStatus::Committed; }
};

// Bounded single-file preferences, not a project transaction or backup policy.
// nullopt expects absence; an empty string expects an existing empty file.
// Serializes cooperating writers; external editors can still race the final
// compare/replace. Never removes the destination before replacement.
FileCommitResult commitSmallFile(const std::filesystem::path& target,
    const std::string& content, const std::optional<std::string>& expected,
    size_t maxBytes = 1024 * 1024);
}
