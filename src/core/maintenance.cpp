#include "ro/maintenance.hpp"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <filesystem>

#include "ro/fs.hpp"
#include "ro/log.hpp"
#include "ro/str.hpp"

namespace ro::maintenance {

namespace fs = std::filesystem;

namespace {

void add_bytes(CleanResult& r, std::uint64_t n) { r.bytes += n; }

bool older_than(const fs::path& p, std::chrono::hours age) {
    std::error_code ec;
    const auto stamp = fs::last_write_time(p, ec);
    if (ec) return false;
    return fs::file_time_type::clock::now() - stamp > age;
}

void remove_tree(const fs::path& p, CleanResult& r) {
    std::error_code ec;
    const auto size = fsx::is_directory(p) ? 0 : fsx::file_size(p);
    if (fs::is_directory(p, ec)) {
        int files = 0;
        std::uint64_t bytes = 0;
        for (auto it = fs::recursive_directory_iterator(p, fs::directory_options::skip_permission_denied, ec);
             !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (it->is_regular_file(ec)) {
                ++files;
                bytes += it->file_size(ec);
            }
        }
        if (fs::remove_all(p, ec) && !ec) {
            r.dirs += 1;
            r.files += files;
            add_bytes(r, bytes);
        }
        return;
    }
    if (fs::remove(p, ec) && !ec) {
        r.files += 1;
        add_bytes(r, size);
    }
}

}  // namespace

std::wstring CleanResult::summary() const {
    if (files == 0 && dirs == 0) return L"кэш уже чист";
    return L"очищено " + std::to_wstring(files) + L" файл(ов) и " + std::to_wstring(dirs) +
           L" папок, освобождено " + std::to_wstring(bytes / (1024 * 1024)) + L" МБ";
}

CleanResult clean_cache(int log_days, int keep_backups) {
    CleanResult r;

    // 1. Old logs.
    if (fsx::is_directory(fsx::log_dir())) {
        for (const auto& f : fsx::list_dir(fsx::log_dir())) {
            if (!fsx::is_regular_file(f)) continue;
            if (older_than(f, std::chrono::hours(24 * std::max(1, log_days)))) remove_tree(f, r);
        }
    }

    // 2. Old backup folders: keep the newest N, drop the rest.
    if (fsx::is_directory(fsx::backup_root())) {
        std::vector<fs::path> dirs;
        for (const auto& d : fsx::list_dir(fsx::backup_root())) {
            if (fsx::is_directory(d)) dirs.push_back(d);
        }
        std::sort(dirs.begin(), dirs.end(), [](const fs::path& a, const fs::path& b) {
            std::error_code ea, eb;
            return fs::last_write_time(a, ea) > fs::last_write_time(b, eb);
        });
        for (std::size_t i = static_cast<std::size_t>(std::max(1, keep_backups)); i < dirs.size(); ++i) {
            remove_tree(dirs[i], r);
        }
    }

    // 3. Temporary files created next to the system temp folder.
    wchar_t temp[MAX_PATH * 2]{};
    if (::GetTempPathW(static_cast<DWORD>(std::size(temp)), temp) > 0) {
        const fs::path dir(temp);
        for (const auto& f : fsx::list_dir(dir)) {
            const std::wstring name = f.filename().wstring();
            if (name.rfind(L"ro_", 0) == 0 || name.rfind(L"RustOptimizer", 0) == 0) {
                std::error_code ec;
                if (fs::is_directory(f, ec)) remove_tree(f, r);
                else remove_tree(f, r);
            }
        }
    }

    if (r.files > 0 || r.dirs > 0) {
        log::info(str::narrow(r.summary()));
    }
    return r;
}

int remove_empty_dirs() {
    int removed = 0;
    std::error_code ec;
    const auto root = fsx::data_dir();
    if (!fsx::is_directory(root)) return 0;
    // Two passes so an empty parent becomes removable after its child.
    for (int pass = 0; pass < 2; ++pass) {
        for (const auto& d : fsx::list_dir(root)) {
            if (!fsx::is_directory(d)) continue;
            if (d == fsx::staging_dir()) continue;
            std::error_code empty_ec;
            if (fs::is_empty(d, empty_ec) && !empty_ec) {
                if (fs::remove(d, ec) && !ec) ++removed;
            }
        }
    }
    return removed;
}

CleanResult clean_after_use() {
    CleanResult r = clean_cache();
    // Staging is a scratch folder: nothing there is needed after a run.
    const auto staging = fsx::staging_dir();
    if (fsx::is_directory(staging)) {
        for (const auto& f : fsx::list_dir(staging)) remove_tree(f, r);
    }
    r.dirs += remove_empty_dirs();
    return r;
}

}  // namespace ro::maintenance
