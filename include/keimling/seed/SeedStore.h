// Saves seeds as <uuid>.json and loads them again by UUID.
// Header-only, C++17 (<filesystem>), Windows and macOS (Linux as fallback).
//
// Default folder:
//   Windows: %APPDATA%\Keimling\Seeds
//   macOS:   ~/Library/Application Support/Keimling/Seeds
//   Linux:   $XDG_DATA_HOME/Keimling/Seeds or ~/.local/share/Keimling/Seeds
// [ANNAHME] Folder names. A DAW preset/state save is separate (see SeedBank).
#pragma once

#include "Seed.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

namespace keimling {

// UTF-8 text of a path in C++17 and C++20 (where u8string() returns std::u8string).
inline std::string pathToUtf8(const std::filesystem::path& p) {
    const auto u = p.u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}

struct SeedInfo {
    std::string uuid;
    std::string name;
    std::string strain;
    int64_t modifiedAt = 0;
};

class SeedStore {
public:
    using path = std::filesystem::path;

    explicit SeedStore(path directory = defaultDirectory()) : dir_(std::move(directory)) {}

    const path& directory() const { return dir_; }

    static path defaultDirectory() {
#if defined(_WIN32)
        if (auto appData = winEnv(L"APPDATA"); !appData.empty())
            return path(appData) / L"Keimling" / L"Seeds";
        if (auto home = winEnv(L"USERPROFILE"); !home.empty())
            return path(home) / L"AppData" / L"Roaming" / L"Keimling" / L"Seeds";
        return std::filesystem::temp_directory_path() / "Keimling" / "Seeds";
#elif defined(__APPLE__)
        const char* home = std::getenv("HOME");
        return path(home && *home ? home : "/tmp") / "Library" / "Application Support" / "Keimling" / "Seeds";
#else
        if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) return path(xdg) / "Keimling" / "Seeds";
        const char* home = std::getenv("HOME");
        return path(home && *home ? home : "/tmp") / ".local" / "share" / "Keimling" / "Seeds";
#endif
    }

    path fileFor(const std::string& uuid) const { return dir_ / (uuid + ".json"); }

    bool exists(const std::string& uuid) const {
        std::error_code ec;
        return isValidUuid(uuid) && std::filesystem::exists(fileFor(uuid), ec);
    }

    // Writes atomically (temp file + rename) so a crash never leaves half a seed.
    // Updates modifiedAt. Returns false and sets error on failure.
    bool save(Seed& seed, std::string* error = nullptr) {
        sanitise(seed);
        seed.modifiedAt = seed_detail::nowSeconds();
        if (seed.createdAt == 0) seed.createdAt = seed.modifiedAt;
        std::error_code ec;
        std::filesystem::create_directories(dir_, ec);
        if (ec) return fail(error, "cannot create folder: " + ec.message());
        const path target = fileFor(seed.uuid);
        path tmp = target;
        tmp += ".tmp";
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            if (!out) return fail(error, "cannot write " + pathToUtf8(tmp));
            out << toJson(seed).dump(2) << '\n';
            out.flush();
            if (!out) return fail(error, "write failed");
        }
        std::filesystem::rename(tmp, target, ec);  // replaces existing on Windows and macOS
        if (ec) {
            std::filesystem::remove(tmp, ec);
            return fail(error, "cannot replace seed file");
        }
        return true;
    }

    std::optional<Seed> load(const std::string& uuid, std::string* error = nullptr) const {
        if (!isValidUuid(uuid)) { fail(error, "invalid uuid"); return std::nullopt; }
        std::ifstream in(fileFor(uuid), std::ios::binary);
        if (!in) { fail(error, "seed not found: " + uuid); return std::nullopt; }
        std::stringstream ss;
        ss << in.rdbuf();
        auto seed = seedFromJsonText(ss.str(), error);
        if (seed && seed->uuid != toLower(uuid)) seed->uuid = toLower(uuid);  // file name wins
        return seed;
    }

    bool remove(const std::string& uuid) {
        std::error_code ec;
        return isValidUuid(uuid) && std::filesystem::remove(fileFor(uuid), ec);
    }

    // All readable seeds in the folder, newest first. Broken files are skipped.
    std::vector<SeedInfo> list() const {
        std::vector<SeedInfo> result;
        std::error_code ec;
        for (auto it = std::filesystem::directory_iterator(dir_, ec);
             !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
            const path& p = it->path();
            if (p.extension() != ".json") continue;
            std::string id = pathToUtf8(p.stem());
            if (!isValidUuid(id)) continue;
            if (auto s = load(id)) result.push_back({s->uuid, s->name, s->strain, s->modifiedAt});
        }
        std::sort(result.begin(), result.end(),
                  [](const SeedInfo& a, const SeedInfo& b) { return a.modifiedAt > b.modifiedAt; });
        return result;
    }

private:
#if defined(_WIN32)
    // _wdupenv_s instead of _wgetenv (MSVC C4996 with /WX).
    static std::wstring winEnv(const wchar_t* name) {
        wchar_t* buf = nullptr;
        size_t len = 0;
        std::wstring result;
        if (_wdupenv_s(&buf, &len, name) == 0 && buf) result = buf;
        std::free(buf);
        return result;
    }
#endif
    static bool fail(std::string* error, const std::string& m) { if (error) *error = m; return false; }
    static std::string toLower(std::string s) {
        for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }
    path dir_;
};

}  // namespace keimling
