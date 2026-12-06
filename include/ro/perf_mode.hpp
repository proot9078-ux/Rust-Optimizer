#pragma once
// "Maximum performance" profile: removes the software limits that keep the CPU
// and GPU from running at full speed (core parking, C-states, balanced power
// settings, power throttling, background multimedia reservations) and switches
// the display to its highest refresh rate.
//
// It deliberately does not touch clocks or voltages: real overclocking lives in
// the BIOS/driver. Everything here is reversible through `perf_mode::revert`.
#include <windows.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "ro/report.hpp"

namespace ro::perf_mode {

// A `powercfg` per-setting value applied to the active scheme.
struct PowerSetting {
    const wchar_t* subgroup;
    const wchar_t* setting;
    unsigned value;
};
std::vector<PowerSetting> power_settings();

// Registry values written by the profile. Kept as plain data so the plan can be
// unit-tested without touching the machine.
struct RegEntry {
    enum class Kind { dword, text };
    Kind kind;
    HKEY root;
    const wchar_t* subkey;
    const wchar_t* name;
    unsigned dword;
    const wchar_t* text;
};
std::vector<RegEntry> registry_plan(bool large_ram);

struct DisplayMode {
    int width = 0;
    int height = 0;
    int hz = 0;
};
// Highest refresh rate available at the current resolution. Empty when the
// current mode is already the fastest one.
std::optional<DisplayMode> pick_max_refresh(const std::vector<DisplayMode>& modes, DisplayMode current);

// Applies the whole profile. Requires elevation for the HKLM values; the HKCU
// ones and the display switch work without it. Never fails as a whole: each
// step is reported in `notes`. `large_ram` enables the memory tweaks that only
// make sense with 16 GB or more.
ApplyReport apply(bool large_ram = true);

// Restores every value saved by the first `apply`.
bool revert(std::string& error);
bool is_applied();

// Highest refresh rate at the current resolution. The previous mode is saved
// for `revert`.
bool set_max_refresh_rate(std::string& detail, std::string& error);

// Vendor-specific "prefer maximum performance" plus optional clock lock through
// nvidia-smi (ignored gracefully when the driver does not support it).
// `raise_power_limit` lifts the vendor power cap to the maximum the card
// reports; `lock_clocks` pins graphics and memory clocks to their maximum
// values (NVIDIA: nvidia-smi -lgc/-lmc). Both are reversible.
bool gpu_max_performance(const std::string& vendor, bool lock_clocks, bool raise_power_limit,
                         std::vector<std::string>& notes, std::string& error);

// Disables GPU link-state power saving (ULPS) for every display adapter in the
// registry. Keeps the card awake between frames. Reversible through `revert`.
bool disable_gpu_ulps(std::vector<std::string>& notes, std::string& error);

}  // namespace ro::perf_mode
