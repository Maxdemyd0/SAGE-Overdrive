#pragma once

#include <windows.h>
#include <filesystem>
#include <fstream>
#include <array>
#include <algorithm>
#include <stdexcept>
#include <string>

namespace stable_ra3 {
namespace fs = std::filesystem;

inline void failWin32(const char* operation) {
    throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), operation);
}

inline bool sameContents(const fs::path& a, const fs::path& b) {
    if (fs::file_size(a) != fs::file_size(b)) return false;
    std::ifstream left(a, std::ios::binary), right(b, std::ios::binary);
    left.exceptions(std::ios::badbit);
    right.exceptions(std::ios::badbit);
    if (!left || !right) throw std::runtime_error("Cannot read files for comparison");
    std::array<char, 8192> x, y;
    do {
        left.read(x.data(), x.size());
        right.read(y.data(), y.size());
        if (left.gcount() != right.gcount() || !std::equal(x.begin(), x.begin()+left.gcount(), y.begin())) return false;
    } while (left);
    return true;
}

// Stage on the destination volume. Each replaced version has its own recovery copy.
struct Replacement {
    fs::path target, temp, backup;
    bool installed = false;
    explicit Replacement(fs::path destination) : target(std::move(destination)) {
        wchar_t path[MAX_PATH]{};
        if (!GetTempFileNameW(target.parent_path().c_str(), L"sgo", 0, path)) failWin32("Create staging file");
        temp = path;
    }
    Replacement(const Replacement&) = delete;
    ~Replacement() { if (!temp.empty()) DeleteFileW(temp.c_str()); }

    void apply() {
        if (fs::exists(target)) {
            if (sameContents(temp, target)) return;
            auto base = target.wstring() + L".sage_overdrive_backup";
            backup = base;
            for (unsigned n=1; fs::exists(backup); ++n) backup = base + L"." + std::to_wstring(n);
            fs::copy_file(target, backup);
        }
        // If this was a fresh install, never overwrite a file that appeared in the meantime.
        DWORD flags = MOVEFILE_WRITE_THROUGH | (backup.empty() ? 0 : MOVEFILE_REPLACE_EXISTING);
        if (!MoveFileExW(temp.c_str(), target.c_str(), flags)) failWin32("Activate staged file");
        temp.clear();
        installed = true;
    }

    void undo() {
        if (!installed) return;
        if (backup.empty()) fs::remove(target);
        else if (!MoveFileExW(backup.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            failWin32("Restore prior DLL from its adjacent backup");
    }
};

inline fs::path applyProfile(const fs::path& desktop) {
    HMODULE module = GetModuleHandleW(nullptr);
    HRSRC resource = FindResourceW(module, MAKEINTRESOURCEW(101), MAKEINTRESOURCEW(10)); // RCDATA
    if (!resource) failWin32("Find embedded RA3 profile");
    HGLOBAL data = LoadResource(module, resource);
    const auto* bytes = static_cast<const char*>(LockResource(data));
    DWORD size = SizeofResource(module, resource);
    if (!bytes || !size) throw std::runtime_error("Embedded RA3 profile unavailable");
    fs::create_directories(desktop);
    Replacement ini(desktop / L"overdrive.ini");
    std::ofstream out;
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.open(ini.temp, std::ios::binary | std::ios::trunc);
    out.write(bytes, size);
    out.close();
    ini.apply();
    return ini.backup;
}

template<class ApplyPlayerProfile>
fs::path install(const fs::path& bundle, const fs::path& gameData, ApplyPlayerProfile applyPlayerProfile) {
    Replacement d3d(gameData / L"d3d9.dll"), d3dx(gameData / L"d3dx9_29.dll");
    fs::copy_file(bundle / L"d3d9.dll", d3d.temp, fs::copy_options::overwrite_existing);
    fs::copy_file(bundle / L"d3dx9_29.dll", d3dx.temp, fs::copy_options::overwrite_existing);
    try {
        d3d.apply();
        d3dx.apply();
        return applyPlayerProfile();
    } catch (...) {
        // Try both restores even if another process has locked one of the files.
        std::exception_ptr restoreError;
        try { d3dx.undo(); } catch (...) { restoreError = std::current_exception(); }
        try { d3d.undo(); } catch (...) { restoreError = std::current_exception(); }
        if (restoreError) std::rethrow_exception(restoreError);
        throw;
    }
}
} // namespace stable_ra3
