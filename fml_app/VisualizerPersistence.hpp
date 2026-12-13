#pragma once
#include "../fml_core/Hash.hpp"
#include <filesystem>
#include <fstream>
#include <string>
#include <functional>
#include <atomic>
#include <algorithm>
#include <system_error>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace fml::viz::persist {
namespace fs = std::filesystem;
struct Revision {
    bool exists = false;
    std::string hash;
    bool operator==(const Revision& other) const { return exists == other.exists && hash == other.hash; }
    bool operator!=(const Revision& other) const { return !(*this == other); }
};
inline fs::path suffix(fs::path path, const std::string& ascii) {
    path += fs::path(ascii);
    return path;
}
inline std::string windowsError() {
    return std::error_code(int(GetLastError()), std::system_category()).message();
}
inline bool readRevision(const fs::path& path, Revision& out, std::string& error) {
    std::error_code ec;
    const bool present = fs::exists(path, ec);
    if (ec) { error = ec.message(); return false; }
    if (!present) { out = {}; return true; }
    if (!fs::is_regular_file(path, ec) || ec) { error = "The destination is not a readable file."; return false; }
    if (fs::file_size(path, ec) > 64ull*1024*1024 || ec) { error = "Project exceeds 64 MiB or is unreadable."; return false; }
    const auto hash = sha256File(path);
    if (!hash) { error = "Could not read the current file revision."; return false; }
    out = {true, *hash}; return true;
}
inline Revision revisionOf(const std::string& bytes) { return {true, sha256Hex(bytes)}; }

class WriteLease {
    HANDLE handle = INVALID_HANDLE_VALUE;
public:
    explicit WriteLease(const fs::path& target) {
        const auto lock = suffix(target, ".fml-save-lock");
        // CREATE_NEW never deletes or adopts a pre-existing file. Windows
        // removes only this newly created lease when its handle/process closes.
        handle = CreateFileW(lock.c_str(), GENERIC_WRITE | DELETE, 0, nullptr,
                            CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    }
    ~WriteLease() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    WriteLease(const WriteLease&) = delete;
    WriteLease& operator=(const WriteLease&) = delete;
    bool valid() const { return handle != INVALID_HANDLE_VALUE; }
};

class Temporary {
    HANDLE handle = INVALID_HANDLE_VALUE;
public:
    fs::path path;
    explicit Temporary(const fs::path& target) {
        static std::atomic<unsigned long long> serial{0};
        for (int n = 0; n < 32; ++n) {
            path = suffix(target, "." + std::to_string(GetCurrentProcessId()) + "-" +
                std::to_string(GetTickCount64()) + "-" + std::to_string(++serial) + ".tmp");
            handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                 FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_WRITE_THROUGH, nullptr);
            if (handle != INVALID_HANDLE_VALUE || GetLastError() != ERROR_FILE_EXISTS) break;
        }
        if (handle == INVALID_HANDLE_VALUE) path.clear();
    }
    ~Temporary() {
        if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
        if (!path.empty()) { std::error_code ignored; fs::remove(path, ignored); }
    }
    Temporary(const Temporary&) = delete;
    bool write(const std::string& bytes, std::string& error) {
        if (handle == INVALID_HANDLE_VALUE) { error = windowsError(); return false; }
        for (size_t offset = 0; offset < bytes.size();) {
            const DWORD count = DWORD((std::min)(size_t(1024*1024), bytes.size()-offset));
            DWORD written = 0;
            if (!WriteFile(handle, bytes.data()+offset, count, &written, nullptr) || written != count) {
                error = windowsError(); return false;
            }
            offset += written;
        }
        if (!FlushFileBuffers(handle)) { error = windowsError(); return false; }
        const HANDLE closing = handle; handle = INVALID_HANDLE_VALUE;
        if (!CloseHandle(closing)) { error = windowsError(); return false; }
        return true;
    }
};

inline bool atomicWrite(const fs::path& target, const std::string& bytes,
                        const Revision* expected, std::string& error,
                        const std::function<bool(std::string&)>& beforeCommit = {}) {
    try {
        if (target.empty()) { error = "Choose a project file first."; return false; }
        std::error_code ec;
        if (!target.parent_path().empty()) fs::create_directories(target.parent_path(), ec);
        if (ec) { error = ec.message(); return false; }
        WriteLease lease(target);
        if (!lease.valid()) { error = "Another writer owns the destination, or the folder is not writable."; return false; }
        const auto unchanged = [&]() {
            if (!expected) return true;
            Revision current;
            if (!readRevision(target, current, error)) return false;
            if (current != *expected) {
                error = "The file changed outside this window. Use Save as to keep your work in a separate file.";
                return false;
            }
            return true;
        };
        if (!unchanged()) return false;
        Temporary temporary(target);
        if (!temporary.write(bytes, error)) return false;
        if (beforeCommit && !beforeCommit(error)) return false;
        if (!unchanged()) return false;
        if (!MoveFileExW(temporary.path.c_str(), target.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            error = windowsError(); return false;
        }
        temporary.path.clear();
        return true;
    } catch (const std::exception& e) {
        error = e.what(); return false;
    }
}
} // namespace fml::viz::persist
