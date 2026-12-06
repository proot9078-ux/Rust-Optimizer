#pragma once
// Housekeeping for the optimizer's own footprint. The program creates logs,
// backups and staging files while it works; without cleanup they grow forever.
// `clean_after_use()` runs after every one-click action so the tool never
// leaves junk behind.
#include <cstdint>
#include <string>
#include <vector>

namespace ro::maintenance {

struct CleanResult {
    std::uint64_t bytes = 0;
    int files = 0;
    int dirs = 0;
    std::vector<std::string> notes;

    std::wstring summary() const;
};

// Removes log files older than `log_days`, keeps the newest `keep_backups`
// backup folders, and deletes temporary files the optimizer created in %TEMP%.
CleanResult clean_cache(int log_days = 7, int keep_backups = 8);

// Full cleanup used after an optimization run: cache cleanup plus staging and
// empty data folders. Cheap enough to call on every apply.
CleanResult clean_after_use();

// Deletes empty leftover folders in the app data directory (but never the
// folder that is still in use).
int remove_empty_dirs();

}  // namespace ro::maintenance
