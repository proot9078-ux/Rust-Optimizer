#include "ro/game_finder.hpp"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cwchar>
#include <iterator>

#include "ro/epic.hpp"
#include "ro/fs.hpp"
#include "ro/log.hpp"
#include "ro/process.hpp"
#include "ro/str.hpp"
#include "ro/win32.hpp"
#include "ro/wooh_tweaks.hpp"

namespace ro {

namespace {

bool install_alive(const GameInstall& g) {
    return g.valid && fsx::is_regular_file(std::filesystem::path(g.exe_path));
}

GameInstall from_cache(const GameCacheEntry& e) {
    GameInstall g;
    g.kind = e.kind;
    g.exe_path = e.exe_path;
    g.install_dir = e.install_dir;
    g.launcher = e.launcher;
    g.source = L"cache";
    g.valid = fsx::is_regular_file(std::filesystem::path(e.exe_path));
    if (g.valid) g.size_bytes = fsx::file_size(std::filesystem::path(e.exe_path));
    return g;
}

// Candidate folders for the WoohProject client. Only a handful of paths are
// probed - never a recursive disk scan - so detection stays fast.
std::vector<std::filesystem::path> wooh_candidates() {
    namespace fs = std::filesystem;
    std::vector<fs::path> out;
    const auto add = [&out](fs::path p) {
        if (p.empty()) return;
        if (std::find(out.begin(), out.end(), p) == out.end()) out.push_back(std::move(p));
    };

    // The client that is currently running is the strongest hint.
    for (const auto& e : proc::find(L"RustClient.exe")) {
        if (const auto img = proc::image_path(e.pid)) add(fs::path(*img).parent_path());
    }

    // Well-known folder names on every fixed/removable drive.
    wchar_t drives[512]{};
    const DWORD len = ::GetLogicalDriveStringsW(static_cast<DWORD>(std::size(drives)), drives);
    if (len > 0) {
        for (const wchar_t* d = drives; *d; d += std::wcslen(d) + 1) {
            // Probing a disconnected network drive can block for seconds, which
            // would make game detection feel frozen. Local fixed/removable
            // drives are enough for a game client.
            const UINT type = ::GetDriveTypeW(d);
            if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE) continue;
            const fs::path root(d);
            add(root / L"WoohRustClient");
            add(root / L"Games" / L"WoohRustClient");
            add(root / L"Rust" / L"WoohRustClient");
            add(root / L"WoohProject");
            add(root / L"Games" / L"WoohProject");
            add(root / L"Wooh");
            add(root / L"Games" / L"Wooh");
            add(root / L"RustClient");
            add(root / L"Games" / L"RustClient");
            add(root / L"Program Files" / L"WoohRustClient");
            add(root / L"Program Files (x86)" / L"WoohRustClient");
        }
    }
    add(fs::path(L"C:\\WoohRustClient"));
    add(fs::path(L"C:\\WoohProject"));
    add(fs::path(L"C:\\Games\\WoohRustClient"));
    return out;
}

GameInstall find_wooh(std::vector<std::string>* trace) {
    GameInstall g;
    for (const auto& dir : wooh_candidates()) {
        if (!wooh::looks_like_install(dir)) continue;
        g.kind = L"wooh";
        g.install_dir = dir.wstring();
        g.exe_path = (dir / L"RustClient.exe").wstring();
        g.launcher = L"wooh";
        g.source = L"wooh";
        g.valid = true;
        g.size_bytes = fsx::file_size(dir / L"RustClient.exe");
        if (trace) trace->push_back("WOOH: найден клиент " + str::narrow(g.install_dir));
        return g;
    }
    if (trace) trace->push_back("WOOH: клиент не найден (booster_config.cfg не обнаружен)");
    return g;
}

}  // namespace

FindResult find_games(const GameCache* cache, bool use_cache) {
    const auto started = std::chrono::steady_clock::now();
    FindResult result;

    if (use_cache && cache) {
        for (const auto& e : cache->load()) {
            if (str::iequals(e.kind, L"rust") && !result.rust.valid) result.rust = from_cache(e);
            if (str::iequals(e.kind, L"wooh") && !result.wooh.valid) result.wooh = from_cache(e);
            if (str::iequals(e.kind, L"fortnite") && !result.fortnite.valid) result.fortnite = from_cache(e);
        }
        if (result.rust.valid) {
            result.trace.push_back("RUST: подтверждён кэш " + str::narrow(result.rust.exe_path));
            log::info("games: RUST from cache");
        }
        if (result.wooh.valid) {
            result.trace.push_back("WOOH: подтверждён кэш " + str::narrow(result.wooh.exe_path));
            log::info("games: WOOH from cache");
        }
        if (result.fortnite.valid) {
            result.trace.push_back("FORTNITE: подтверждён кэш " + str::narrow(result.fortnite.exe_path));
            log::info("games: Fortnite from cache");
        }
    }

    if (!result.rust.valid) {
        result.steam = steam::locate();
        result.rust = steam::find_rust(result.steam, &result.trace);
        if (result.rust.valid) {
            log::success("games: RUST located at " + str::narrow(result.rust.exe_path));
        } else {
            log::warn("games: RUST not found");
            result.trace.push_back("RUST: не найден (Steam/библиотеки проверены)");
        }
    } else if (result.steam.steam_dir.empty()) {
        result.steam = steam::locate();
    }

    if (!result.wooh.valid) {
        result.wooh = find_wooh(&result.trace);
        if (result.wooh.valid) {
            log::success("games: WOOH located at " + str::narrow(result.wooh.exe_path));
        } else {
            log::warn("games: WOOH not found");
        }
    }

    if (!result.fortnite.valid) {
        result.fortnite = epic::find_fortnite(&result.trace);
        if (result.fortnite.valid) {
            log::success("games: Fortnite located at " + str::narrow(result.fortnite.exe_path));
        } else {
            log::warn("games: Fortnite not found");
            result.trace.push_back("FORTNITE: не найден (Epic-манифесты и диски проверены)");
        }
    }

    if (cache) {
        std::vector<GameCacheEntry> entries;
        const auto stamp = fsx::time_stamp();
        if (install_alive(result.rust)) {
            entries.push_back(GameCacheEntry{result.rust.kind, result.rust.exe_path, result.rust.install_dir,
                                             result.rust.launcher, result.rust.version, stamp});
        }
        if (install_alive(result.wooh)) {
            entries.push_back(GameCacheEntry{result.wooh.kind, result.wooh.exe_path, result.wooh.install_dir,
                                             result.wooh.launcher, result.wooh.version, stamp});
        }
        if (install_alive(result.fortnite)) {
            entries.push_back(GameCacheEntry{result.fortnite.kind, result.fortnite.exe_path,
                                             result.fortnite.install_dir, result.fortnite.launcher,
                                             result.fortnite.version, stamp});
        }
        if (!entries.empty() && !cache->save(entries)) {
            log::warn("games: cache write failed");
        }
    }

    const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    result.elapsed = str::fmt("%.2f s", elapsed);
    log::info("games: detection finished in " + result.elapsed);
    return result;
}

}  // namespace ro
