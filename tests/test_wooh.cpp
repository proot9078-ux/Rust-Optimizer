#include "catch_amalgamated.hpp"

#include <windows.h>

#include <filesystem>
#include <string>

#include "ro/backup.hpp"
#include "ro/fs.hpp"
#include "ro/ini.hpp"
#include "ro/str.hpp"
#include "ro/wooh_tweaks.hpp"

namespace fs = std::filesystem;
using namespace ro;

namespace {

struct TempDir {
    fs::path path;
    TempDir() {
        path = fs::temp_directory_path() /
               ("ro-wooh-tests-" + std::to_string(::GetCurrentProcessId()) + "-" + fsx::time_stamp());
        std::error_code ec;
        fs::create_directories(path, ec);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

const char* kBooster =
    "[Audio]\r\n"
    "Gain = 0\r\n"
    "\r\n"
    "[Optimization]\r\n"
    "DisableWeather = false\r\n"
    "DisableShadows = false\r\n"
    "LightPlayers = false\r\n"
    "\r\n"
    "[Crosshair]\r\n"
    "Enabled = true\r\n";

bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}

fs::path write_install(const TempDir& tmp) {
    fsx::write_text(tmp.path / "RustClient.exe", "stub");
    fsx::write_text(tmp.path / "booster_config.cfg", kBooster);
    return tmp.path / "RustClient.exe";
}

}  // namespace

TEST_CASE("WoohProject install is detected by booster config", "[wooh]") {
    TempDir tmp;
    REQUIRE(fsx::write_text(tmp.path / "RustClient.exe", "stub"));
    // A plain RUST client without the booster config must not match.
    REQUIRE_FALSE(wooh::looks_like_install(tmp.path));
    REQUIRE(fsx::write_text(tmp.path / "booster_config.cfg", kBooster));
    REQUIRE(wooh::looks_like_install(tmp.path));

    const auto paths = wooh::resolve_paths(tmp.path / "RustClient.exe");
    REQUIRE(paths.install_dir == tmp.path);
    REQUIRE(paths.booster_cfg == tmp.path / "booster_config.cfg");
    REQUIRE(paths.client_cfg == tmp.path / "cfg" / "client.cfg");
}

TEST_CASE("wooh apply updates only [Optimization] and reverts cleanly", "[wooh]") {
    TempDir tmp;
    const auto exe = write_install(tmp);
    const auto paths = wooh::resolve_paths(exe);

    wooh::Options opt;  // defaults: maximum performance, visibility preserved
    const auto report = wooh::apply(paths, opt);
    REQUIRE(report.ok);
    REQUIRE_FALSE(report.backup_dir.empty());

    const auto after = fsx::read_text(paths.booster_cfg);
    REQUIRE(after.has_value());
    const auto parsed = IniFile::parse(*after);
    REQUIRE(parsed.get("Optimization", "DisableWeather") == "true");
    REQUIRE(parsed.get("Optimization", "DisableShadows") == "true");
    REQUIRE(parsed.get("Optimization", "RenderScale") == "0.85");
    // LightPlayers must stay off by default so players remain visible.
    REQUIRE(parsed.get("Optimization", "LightPlayers") == "false");
    // Untouched sections keep their original lines (spacing included).
    REQUIRE(contains(*after, "Gain = 0"));
    REQUIRE(contains(*after, "[Crosshair]"));
    REQUIRE(contains(*after, "Enabled = true"));
    // The [Optimization] section must not be duplicated.
    const auto first_header = after->find("[Optimization]");
    REQUIRE(first_header != std::string::npos);
    REQUIRE(after->find("[Optimization]", first_header + 1) == std::string::npos);

    // A second apply is a no-op (no rewrite churn, no duplicate keys) and must
    // not stack a second, already-modified copy into the backup manifest.
    const auto again = wooh::apply(paths, opt);
    REQUIRE(again.ok);
    REQUIRE(again.applied == 0);
    const auto manifest = backup::load(fs::path(str::widen(report.backup_dir)));
    REQUIRE(manifest.has_value());
    REQUIRE(manifest->entries.size() == 1);

    // The explicit backup restores the exact original bytes.
    const auto restored = wooh::revert(paths, fs::path(str::widen(report.backup_dir)));
    REQUIRE(restored.ok);
    REQUIRE(fsx::read_text(paths.booster_cfg).value() == std::string(kBooster));
}

TEST_CASE("wooh options round trip through JSON", "[wooh]") {
    wooh::Options opt;
    opt.sun_off = true;
    opt.light_players = true;
    opt.render_scale_085 = false;
    opt.terrain_low = false;

    const auto back = wooh::from_json(wooh::to_json(opt));
    REQUIRE(back.sun_off);
    REQUIRE(back.light_players);
    REQUIRE_FALSE(back.render_scale_085);
    REQUIRE_FALSE(back.terrain_low);
}
