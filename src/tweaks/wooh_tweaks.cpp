#include "ro/wooh_tweaks.hpp"

#include <string_view>
#include <utility>
#include <vector>

#include "ro/backup.hpp"
#include "ro/fs.hpp"
#include "ro/ini.hpp"
#include "ro/log.hpp"
#include "ro/str.hpp"

namespace ro::wooh {

namespace {

constexpr const char* kCfgName = "booster_config.cfg";

struct Desired {
    std::string key;
    std::string value;
    bool enabled;
};

std::vector<Desired> desired_values(const Options& o) {
    return {
        {"DisableWeather", o.weather_off ? "true" : "false", true},
        {"DisableShadows", o.shadows_off ? "true" : "false", true},
        {"DisableGrass", o.grass_off ? "true" : "false", true},
        {"DisableSky", o.sky_off ? "true" : "false", true},
        {"DisableSun", o.sun_off ? "true" : "false", true},
        {"NoWaterReflections", o.no_water_reflections ? "true" : "false", true},
        {"ShadowsNear", o.shadows_near ? "true" : "false", true},
        {"NoSss", o.no_sss ? "true" : "false", true},
        {"NoGibs", o.no_gibs ? "true" : "false", true},
        {"FewDecals", o.few_decals ? "true" : "false", true},
        {"LightParticles", o.light_particles ? "true" : "false", true},
        {"CheapPhysics", o.cheap_physics ? "true" : "false", true},
        {"TextureBudget", o.texture_budget ? "true" : "false", true},
        {"SkinUnload", o.skin_unload ? "true" : "false", true},
        {"MemoryCleanup", o.memory_cleanup ? "true" : "false", true},
        {"PotatoMode", o.potato_mode ? "true" : "false", true},
        {"HighProcessPriority", o.high_priority ? "true" : "false", true},
        {"ForceVSyncOff", o.vsync_off ? "true" : "false", true},
        {"TimerResolution", o.timer_resolution ? "true" : "false", true},
        {"GameThreads", o.game_threads ? "true" : "false", true},
        {"LightPlayers", o.light_players ? "true" : "false", true},
        {"TerrainQuality", o.terrain_low ? "0" : "3", true},
        {"GrassDistance", "0", o.grass_distance_zero},
        {"TextureMode", "2", o.texture_mode_low},
        {"AggressiveLod", "2", o.aggressive_lod},
        {"RenderScale", "0.85", o.render_scale_085},
    };
}

}  // namespace

Paths resolve_paths(const std::filesystem::path& wooh_exe) {
    Paths p;
    if (wooh_exe.empty()) return p;
    p.install_dir = wooh_exe.parent_path();
    p.cfg_dir = p.install_dir / L"cfg";
    p.client_cfg = p.cfg_dir / L"client.cfg";
    p.booster_cfg = p.install_dir / L"booster_config.cfg";
    p.doorstop_cfg = p.install_dir / L"doorstop_config.ini";
    return p;
}

bool looks_like_install(const std::filesystem::path& install_dir) {
    if (install_dir.empty()) return false;
    if (!fsx::is_regular_file(install_dir / L"RustClient.exe")) return false;
    // booster_config.cfg is specific to the WoohProject booster mod; a plain
    // Steam RUST installation does not have it.
    return fsx::is_regular_file(install_dir / kCfgName);
}

json::Value to_json(const Options& o) {
    json::Value j = json::Value::object();
    j["weather_off"] = o.weather_off;
    j["shadows_off"] = o.shadows_off;
    j["grass_off"] = o.grass_off;
    j["sky_off"] = o.sky_off;
    j["sun_off"] = o.sun_off;
    j["no_water_reflections"] = o.no_water_reflections;
    j["shadows_near"] = o.shadows_near;
    j["no_sss"] = o.no_sss;
    j["no_gibs"] = o.no_gibs;
    j["few_decals"] = o.few_decals;
    j["light_particles"] = o.light_particles;
    j["cheap_physics"] = o.cheap_physics;
    j["terrain_low"] = o.terrain_low;
    j["grass_distance_zero"] = o.grass_distance_zero;
    j["texture_budget"] = o.texture_budget;
    j["skin_unload"] = o.skin_unload;
    j["memory_cleanup"] = o.memory_cleanup;
    j["texture_mode_low"] = o.texture_mode_low;
    j["aggressive_lod"] = o.aggressive_lod;
    j["potato_mode"] = o.potato_mode;
    j["high_priority"] = o.high_priority;
    j["vsync_off"] = o.vsync_off;
    j["timer_resolution"] = o.timer_resolution;
    j["game_threads"] = o.game_threads;
    j["light_players"] = o.light_players;
    j["render_scale_085"] = o.render_scale_085;
    return j;
}

Options from_json(const json::Value& v) {
    Options o;
    if (!v.is_object()) return o;
    o.weather_off = json::get_bool(v, "weather_off", o.weather_off);
    o.shadows_off = json::get_bool(v, "shadows_off", o.shadows_off);
    o.grass_off = json::get_bool(v, "grass_off", o.grass_off);
    o.sky_off = json::get_bool(v, "sky_off", o.sky_off);
    o.sun_off = json::get_bool(v, "sun_off", o.sun_off);
    o.no_water_reflections = json::get_bool(v, "no_water_reflections", o.no_water_reflections);
    o.shadows_near = json::get_bool(v, "shadows_near", o.shadows_near);
    o.no_sss = json::get_bool(v, "no_sss", o.no_sss);
    o.no_gibs = json::get_bool(v, "no_gibs", o.no_gibs);
    o.few_decals = json::get_bool(v, "few_decals", o.few_decals);
    o.light_particles = json::get_bool(v, "light_particles", o.light_particles);
    o.cheap_physics = json::get_bool(v, "cheap_physics", o.cheap_physics);
    o.terrain_low = json::get_bool(v, "terrain_low", o.terrain_low);
    o.grass_distance_zero = json::get_bool(v, "grass_distance_zero", o.grass_distance_zero);
    o.texture_budget = json::get_bool(v, "texture_budget", o.texture_budget);
    o.skin_unload = json::get_bool(v, "skin_unload", o.skin_unload);
    o.memory_cleanup = json::get_bool(v, "memory_cleanup", o.memory_cleanup);
    o.texture_mode_low = json::get_bool(v, "texture_mode_low", o.texture_mode_low);
    o.aggressive_lod = json::get_bool(v, "aggressive_lod", o.aggressive_lod);
    o.potato_mode = json::get_bool(v, "potato_mode", o.potato_mode);
    o.high_priority = json::get_bool(v, "high_priority", o.high_priority);
    o.vsync_off = json::get_bool(v, "vsync_off", o.vsync_off);
    o.timer_resolution = json::get_bool(v, "timer_resolution", o.timer_resolution);
    o.game_threads = json::get_bool(v, "game_threads", o.game_threads);
    o.light_players = json::get_bool(v, "light_players", o.light_players);
    o.render_scale_085 = json::get_bool(v, "render_scale_085", o.render_scale_085);
    return o;
}

ApplyReport apply(const Paths& p, const Options& opt) {
    ApplyReport report;
    if (p.booster_cfg.empty()) {
        report.notes.push_back("WOOH: booster_config.cfg недоступен");
        return report;
    }
    if (!fsx::is_regular_file(p.booster_cfg)) {
        report.notes.push_back("booster_config.cfg не найден: " + str::narrow(p.booster_cfg.wstring()));
        return report;
    }
    const auto existing = fsx::read_text(p.booster_cfg);
    if (!existing) {
        report.notes.push_back("booster_config.cfg не читается (нет прав?)");
        return report;
    }

    // 1. Backup first, always.
    std::string backup_error;
    const auto backup_dir = backup::create("wooh-booster");
    if (!backup::add_file(backup_dir, p.booster_cfg, "wooh booster_config.cfg", backup_error)) {
        report.notes.push_back("Бэкап не создан: " + backup_error);
        return report;
    }
    report.backup_dir = str::narrow(backup_dir.wstring());

    IniFile ini = IniFile::parse(*existing);
    constexpr std::string_view kSection = "Optimization";
    int changed = 0;
    for (const auto& d : desired_values(opt)) {
        if (!d.enabled) continue;
        ++report.total;
        if (ini.set(kSection, d.key, d.value)) {
            ++changed;
            ++report.applied;
        }
    }

    if (changed == 0) {
        report.ok = true;
        report.notes.push_back("booster_config.cfg уже содержит все выбранные параметры");
        return report;
    }

    const std::string text = ini.serialize();
    if (!fsx::write_text_atomic(p.booster_cfg, text)) {
        report.notes.push_back("Не удалось записать booster_config.cfg");
        return report;
    }

    // 2. Verify by re-reading: a truncated or otherwise corrupted write would
    //    silently break the mod, so compare the full contents, not just size.
    const auto verify = fsx::read_text(p.booster_cfg);
    if (!verify || *verify != text) {
        report.notes.push_back("Проверка записи не удалась, восстанавливаю из бэкапа");
        const auto backup_file = backup_dir / p.booster_cfg.filename();
        if (fsx::copy_file(backup_file, p.booster_cfg, true)) {
            report.notes.push_back("Исходный файл восстановлен");
        }
        return report;
    }

    report.ok = true;
    report.notes.push_back(
        str::fmt("booster_config.cfg обновлён: %d параметров (изменено %d)", report.total, changed));
    log::success("wooh: booster_config.cfg updated");
    return report;
}

ApplyReport revert(const Paths& p, const std::filesystem::path& backup_dir) {
    ApplyReport report;
    if (p.booster_cfg.empty()) {
        report.notes.push_back("WOOH не найден");
        return report;
    }
    std::filesystem::path dir = backup_dir;
    if (dir.empty()) dir = backup::latest_for("wooh booster_config.cfg");
    if (dir.empty()) {
        report.notes.push_back("Бэкап booster_config.cfg не найден");
        return report;
    }
    std::string error;
    if (!backup::restore(dir, error)) {
        report.notes.push_back("Откат не удался: " + error);
        return report;
    }
    report.ok = true;
    report.notes.push_back("booster_config.cfg восстановлен из " + str::narrow(dir.filename().wstring()));
    return report;
}

}  // namespace ro::wooh
