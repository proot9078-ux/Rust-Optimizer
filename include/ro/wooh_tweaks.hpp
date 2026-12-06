#pragma once
#include <filesystem>
#include <string>

#include "ro/json.hpp"
#include "ro/report.hpp"

namespace ro::wooh {

// The WoohProject client is a Unity IL2CPP build with the BepInEx/Doorstop
// booster mod. Its settings live next to RustClient.exe in booster_config.cfg
// (INI), while gameplay settings are still in cfg\client.cfg.
struct Paths {
    std::filesystem::path install_dir;
    std::filesystem::path cfg_dir;
    std::filesystem::path client_cfg;
    std::filesystem::path booster_cfg;
    std::filesystem::path doorstop_cfg;
};

struct Options {
    // World / rendering.
    bool weather_off = true;        // DisableWeather
    bool shadows_off = true;        // DisableShadows
    bool grass_off = true;          // DisableGrass
    bool sky_off = true;            // DisableSky
    bool sun_off = false;           // DisableSun (keeps the sun by default)
    bool no_water_reflections = true;
    bool shadows_near = false;      // ShadowsNear
    bool no_sss = true;             // NoSss
    bool no_gibs = true;            // NoGibs
    bool few_decals = true;         // FewDecals
    bool light_particles = true;    // LightParticles
    bool cheap_physics = true;      // CheapPhysics
    bool terrain_low = true;        // TerrainQuality=0
    bool grass_distance_zero = true;// GrassDistance=0

    // Streaming / memory.
    bool texture_budget = true;     // TextureBudget
    bool skin_unload = true;        // SkinUnload
    bool memory_cleanup = true;     // MemoryCleanup
    bool texture_mode_low = true;   // TextureMode=2
    bool aggressive_lod = true;     // AggressiveLod=2

    // Frame / process.
    bool potato_mode = true;        // PotatoMode
    bool high_priority = true;      // HighProcessPriority
    bool vsync_off = true;          // ForceVSyncOff
    bool timer_resolution = true;   // TimerResolution
    bool game_threads = true;       // GameThreads
    bool light_players = false;     // Keep full player models for visibility
    bool render_scale_085 = true;   // RenderScale=0.85 (0.75 is the mod default)
};

// Resolves <install>\booster_config.cfg and cfg\client.cfg, creating nothing.
Paths resolve_paths(const std::filesystem::path& wooh_exe);

// True when the folder really looks like a WoohProject installation: a
// RustClient.exe plus the booster configuration file next to it.
bool looks_like_install(const std::filesystem::path& install_dir);

// Merges the selected keys into booster_config.cfg. A timestamped backup is
// always created first and the result is verified by re-reading.
ApplyReport apply(const Paths& p, const Options& opt);

// Restores booster_config.cfg from the newest backup (or the given folder).
ApplyReport revert(const Paths& p, const std::filesystem::path& backup_dir);

json::Value to_json(const Options& o);
Options from_json(const json::Value& v);

}  // namespace ro::wooh
