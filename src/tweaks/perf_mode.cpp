#include "ro/perf_mode.hpp"

#include <powrprof.h>

#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <array>
#include <cwchar>
#include <cstdlib>
#include <filesystem>

#include "ro/fs.hpp"
#include "ro/json.hpp"
#include "ro/log.hpp"
#include "ro/str.hpp"
#include "ro/system_tweaks.hpp"
#include "ro/win32.hpp"

namespace ro::perf_mode {

namespace {

constexpr const wchar_t* kProcessor = L"54533251-82be-4824-96c1-47b60b740d00";
constexpr const wchar_t* kPcie = L"501a4d13-42af-4429-9fd1-a8218c268e20";
constexpr const wchar_t* kDisk = L"0012ee47-9041-4b5d-9b77-535fba8b1442";

constexpr const wchar_t* kPriorityControl = L"SYSTEM\\CurrentControlSet\\Control\\PriorityControl";
constexpr const wchar_t* kSystemProfile =
    L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile";
constexpr const wchar_t* kGamesTask =
    L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games";
constexpr const wchar_t* kPowerThrottling = L"SYSTEM\\CurrentControlSet\\Control\\Power\\PowerThrottling";
constexpr const wchar_t* kMemoryManagement =
    L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management";
constexpr const wchar_t* kPowerControl = L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Power";
constexpr const wchar_t* kDisplayClass =
    L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}";
constexpr const wchar_t* kMouse = L"Control Panel\\Mouse";
constexpr const wchar_t* kVisualFx = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\VisualEffects";
constexpr const wchar_t* kExplorerAdvanced = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced";
constexpr const wchar_t* kDesktop = L"Control Panel\\Desktop";
constexpr const wchar_t* kPersonalize = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
constexpr const wchar_t* kBackgroundApps = L"Software\\Microsoft\\Windows\\CurrentVersion\\BackgroundAccessApplications";
constexpr const wchar_t* kGameBar = L"Software\\Microsoft\\GameBar";
constexpr const wchar_t* kGameDvr = L"Software\\Microsoft\\Windows\\CurrentVersion\\GameDVR";
constexpr const wchar_t* kNvTweak = L"Software\\NVIDIA Corporation\\Global\\NVTweak";

std::filesystem::path state_path() { return fsx::data_dir() / L"maxperf-state.json"; }

bool run_hidden(const std::wstring& command_line, DWORD timeout_ms, std::string& error) {
    std::wstring cmd = command_line;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!::CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        error = "CreateProcessW: " + win::last_error_text();
        return false;
    }
    win::unique_handle process(pi.hProcess);
    win::unique_handle thread(pi.hThread);
    if (::WaitForSingleObject(pi.hProcess, timeout_ms) != WAIT_OBJECT_0) {
        ::TerminateProcess(pi.hProcess, 1);
        error = "команда не завершилась за отведённое время";
        return false;
    }
    DWORD code = 1;
    ::GetExitCodeProcess(pi.hProcess, &code);
    if (code != 0) {
        error = str::fmt("код возврата %lu", code);
        return false;
    }
    return true;
}

std::wstring system32(const wchar_t* exe) {
    wchar_t dir[MAX_PATH]{};
    ::GetSystemDirectoryW(dir, MAX_PATH);
    return std::wstring(dir) + L"\\" + exe;
}

std::optional<GUID> parse_guid(std::wstring_view text) {
    if (text.empty()) return std::nullopt;
    GUID g{};
    if (FAILED(::CLSIDFromString(std::wstring(text).c_str(), &g))) return std::nullopt;
    return g;
}

std::wstring guid_text(const GUID& g) {
    wchar_t buffer[64]{};
    const int n = ::StringFromGUID2(g, buffer, static_cast<int>(std::size(buffer)));
    if (n <= 0) return {};
    return std::wstring(buffer, static_cast<std::size_t>(n - 1));
}

std::optional<GUID> active_scheme() {
    GUID* raw = nullptr;
    if (::PowerGetActiveScheme(nullptr, &raw) != ERROR_SUCCESS || raw == nullptr) return std::nullopt;
    const GUID g = *raw;
    ::LocalFree(raw);
    return g;
}

// ---- state ----------------------------------------------------------------

json::Value load_state() {
    const auto j = json::parse_file(state_path());
    if (j && j->is_object()) return *j;
    json::Value v = json::Value::object();
    v["schema"] = 1;
    return v;
}

bool save_state(const json::Value& v) {
    fsx::ensure_dir(state_path().parent_path());
    return json::save_file(state_path(), v);
}

bool has_record(const json::Value& list, const std::string& a, const std::string& b, const std::string& c) {
    if (!list.is_array()) return false;
    for (const auto& item : list) {
        if (!item.is_object()) continue;
        if (json::get_string(item, "a") == a && json::get_string(item, "b") == b &&
            json::get_string(item, "c") == c) {
            return true;
        }
    }
    return false;
}

void push_record(json::Value& list, const std::string& a, const std::string& b, const std::string& c) {
    if (!list.is_array()) list = json::Value::array();
    json::Value item = json::Value::object();
    item["a"] = a;
    item["b"] = b;
    item["c"] = c;
    list.push_back(std::move(item));
}

// ---- registry -------------------------------------------------------------

struct ValueState {
    bool existed = false;
    DWORD type = 0;
    unsigned dword = 0;
    std::wstring text;
};

ValueState read_value(HKEY root, const wchar_t* sub, const wchar_t* name) {
    ValueState s;
    auto key = win::reg_open(root, sub, KEY_READ);
    if (!key) return s;
    DWORD type = 0;
    DWORD size = 0;
    if (::RegQueryValueExW(key.get(), name, nullptr, &type, nullptr, &size) != ERROR_SUCCESS) return s;
    if (type == REG_DWORD && size == sizeof(DWORD)) {
        DWORD value = 0;
        size = sizeof(value);
        if (::RegQueryValueExW(key.get(), name, nullptr, &type, reinterpret_cast<LPBYTE>(&value), &size) ==
            ERROR_SUCCESS) {
            s.existed = true;
            s.type = type;
            s.dword = value;
        }
    } else if (type == REG_SZ || type == REG_EXPAND_SZ) {
        std::wstring buffer((size / sizeof(wchar_t)) + 2, L'\0');
        size = static_cast<DWORD>(buffer.size() * sizeof(wchar_t));
        if (::RegQueryValueExW(key.get(), name, nullptr, &type, reinterpret_cast<LPBYTE>(buffer.data()), &size) ==
            ERROR_SUCCESS) {
            s.existed = true;
            s.type = type;
            buffer.resize(wcslen(buffer.c_str()));
            s.text = buffer;
        }
    }
    return s;
}

bool delete_value(HKEY root, const wchar_t* sub, const wchar_t* name) {
    auto key = win::reg_open(root, sub, KEY_SET_VALUE);
    if (!key) return false;
    const LONG rc = ::RegDeleteValueW(key.get(), name);
    return rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND;
}

}  // namespace

std::vector<PowerSetting> power_settings() {
    return {
        // 100 % minimum/maximum processor state: no downclocking.
        {kProcessor, L"893dee8e-2bef-41e0-89c6-b55d0929964c", 100},
        {kProcessor, L"bc5038f7-23e0-4960-96da-33abaf5935ec", 100},
        // Aggressive turbo boost.
        {kProcessor, L"be337238-0d82-4146-a960-4f3749d470c7", 2},
        // C-states off: the cores never go to sleep.
        {kProcessor, L"5d76a2ca-e8c0-402f-a133-2158492d58ad", 1},
        // No core parking.
        {kProcessor, L"0cc5b647-c1df-4637-891a-dec35c318583", 100},
        {kProcessor, L"ea062031-0e34-4ff1-9b6d-eb1059334028", 100},
        // Energy performance preference = maximum performance.
        {kProcessor, L"36687f9e-e3a5-4dbf-b1dc-15eb381c6863", 0},
        // Boost policy = aggressive: hold turbo as long as thermals allow.
        {kProcessor, L"45bcc044-d885-43e2-8605-ee0ec6e96b59", 100},
        // Duty cycling off: the core never toggles between fast/slow cycles.
        {kProcessor, L"4b92d758-5a24-4851-a470-815d78aee119", 0},
        // Ramp up sooner: the default threshold waits for a longer load burst.
        {kProcessor, L"06cadf0e-64ed-448a-8927-ce7bf90eb35d", 10},
        // PCIe link state power management off (GPU stability).
        {kPcie, L"ee12f906-d277-404b-b6da-e5fa1a576df5", 0},
        // Disks never spin down / idle.
        {kDisk, L"6738e2c4-e8a5-4a42-b16a-e040e769756e", 0},
    };
}

std::vector<RegEntry> registry_plan(bool large_ram) {
    std::vector<RegEntry> plan = {
        {RegEntry::Kind::dword, HKEY_LOCAL_MACHINE, kPriorityControl, L"Win32PrioritySeparation", 0x26u, nullptr},
        {RegEntry::Kind::dword, HKEY_LOCAL_MACHINE, kSystemProfile, L"SystemResponsiveness", 0u, nullptr},
        {RegEntry::Kind::dword, HKEY_LOCAL_MACHINE, kSystemProfile, L"NetworkThrottlingIndex", 0xFFFFFFFFu,
         nullptr},
        {RegEntry::Kind::dword, HKEY_LOCAL_MACHINE, kGamesTask, L"GPU Priority", 8u, nullptr},
        {RegEntry::Kind::dword, HKEY_LOCAL_MACHINE, kGamesTask, L"Priority", 6u, nullptr},
        {RegEntry::Kind::text, HKEY_LOCAL_MACHINE, kGamesTask, L"Scheduling Category", 0u, L"High"},
        {RegEntry::Kind::text, HKEY_LOCAL_MACHINE, kGamesTask, L"SFIO Priority", 0u, L"High"},
        {RegEntry::Kind::dword, HKEY_LOCAL_MACHINE, kPowerThrottling, L"PowerThrottlingOff", 1u, nullptr},
        // Aggressive turbo: PerfBoostMode 2 makes the scheduler ask for the
        // highest P-state immediately instead of ramping up.
        {RegEntry::Kind::dword, HKEY_LOCAL_MACHINE, kPowerControl, L"PerfBoostMode", 2u, nullptr},
        {RegEntry::Kind::dword, HKEY_CURRENT_USER, kMouse, L"MouseSpeed", 0u, nullptr},
        {RegEntry::Kind::dword, HKEY_CURRENT_USER, kMouse, L"MouseThreshold1", 0u, nullptr},
        {RegEntry::Kind::dword, HKEY_CURRENT_USER, kMouse, L"MouseThreshold2", 0u, nullptr},
        {RegEntry::Kind::dword, HKEY_CURRENT_USER, kVisualFx, L"VisualFXSetting", 2u, nullptr},
        // Shell animations and transparency: the compositor has less work to do.
        {RegEntry::Kind::dword, HKEY_CURRENT_USER, kExplorerAdvanced, L"TaskbarAnimations", 0u, nullptr},
        {RegEntry::Kind::dword, HKEY_CURRENT_USER, kExplorerAdvanced, L"ListviewAlphaSelect", 0u, nullptr},
        {RegEntry::Kind::dword, HKEY_CURRENT_USER, kExplorerAdvanced, L"ListviewShadow", 0u, nullptr},
        {RegEntry::Kind::text, HKEY_CURRENT_USER, kDesktop, L"MenuShowDelay", 0u, L"0"},
        {RegEntry::Kind::text, HKEY_CURRENT_USER, kDesktop, L"DragFullWindows", 0u, L"0"},
        {RegEntry::Kind::dword, HKEY_CURRENT_USER, kPersonalize, L"EnableTransparency", 0u, nullptr},
        // Background UWP apps: no wake-ups while the game is in the foreground.
        {RegEntry::Kind::dword, HKEY_CURRENT_USER, kBackgroundApps, L"GlobalUserDisabled", 1u, nullptr},
        {RegEntry::Kind::dword, HKEY_CURRENT_USER, kGameBar, L"AutoGameModeEnabled", 1u, nullptr},
        {RegEntry::Kind::dword, HKEY_CURRENT_USER, kGameDvr, L"AppCaptureEnabled", 0u, nullptr},
    };
    if (large_ram) {
        // Keep the kernel and drivers resident instead of paging them out.
        plan.push_back({RegEntry::Kind::dword, HKEY_LOCAL_MACHINE, kMemoryManagement, L"DisablePagingExecutive",
                        1u, nullptr});
    }
    // NVIDIA PowerMizer: prefer maximum performance (ignored on other vendors).
    plan.push_back({RegEntry::Kind::dword, HKEY_CURRENT_USER, kNvTweak, L"PowerMizerEnable", 1u, nullptr});
    plan.push_back({RegEntry::Kind::dword, HKEY_CURRENT_USER, kNvTweak, L"PowerMizerLevel", 1u, nullptr});
    plan.push_back({RegEntry::Kind::dword, HKEY_CURRENT_USER, kNvTweak, L"PowerMizerLevelAC", 1u, nullptr});
    return plan;
}

std::optional<DisplayMode> pick_max_refresh(const std::vector<DisplayMode>& modes, DisplayMode current) {
    std::optional<DisplayMode> best;
    for (const auto& m : modes) {
        if (current.width > 0 && (m.width != current.width || m.height != current.height)) continue;
        if (m.hz <= current.hz) continue;
        if (!best || m.hz > best->hz) best = m;
    }
    return best;
}

namespace {

std::vector<std::wstring> attached_displays() {
    std::vector<std::wstring> out;
    for (DWORD i = 0;; ++i) {
        DISPLAY_DEVICEW dd{};
        dd.cb = sizeof(dd);
        if (!::EnumDisplayDevicesW(nullptr, i, &dd, 0)) break;
        if ((dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) == 0) continue;
        out.emplace_back(dd.DeviceName);
    }
    return out;
}

bool change_display(const std::wstring& device, const DEVMODEW& mode, DWORD flags) {
    return ::ChangeDisplaySettingsExW(device.c_str(), const_cast<DEVMODEW*>(&mode), nullptr, flags, nullptr) ==
           DISP_CHANGE_SUCCESSFUL;
}

}  // namespace

bool set_max_refresh_rate(std::string& detail, std::string& error) {
    json::Value state = load_state();
    json::Value displays = state.contains("display") ? state["display"] : json::Value::array();
    if (!displays.is_array()) displays = json::Value::array();

    int switched = 0;
    std::wstring summary;
    for (const auto& device : attached_displays()) {
        DEVMODEW current{};
        current.dmSize = sizeof(current);
        if (!::EnumDisplaySettingsW(device.c_str(), ENUM_CURRENT_SETTINGS, &current)) continue;
        DisplayMode current_mode{static_cast<int>(current.dmPelsWidth), static_cast<int>(current.dmPelsHeight),
                                 static_cast<int>(current.dmDisplayFrequency)};

        std::vector<DisplayMode> modes;
        for (DWORD i = 0;; ++i) {
            DEVMODEW m{};
            m.dmSize = sizeof(m);
            if (!::EnumDisplaySettingsW(device.c_str(), i, &m)) break;
            if (m.dmBitsPerPel != current.dmBitsPerPel) continue;
            modes.push_back({static_cast<int>(m.dmPelsWidth), static_cast<int>(m.dmPelsHeight),
                             static_cast<int>(m.dmDisplayFrequency)});
        }
        const auto best = pick_max_refresh(modes, current_mode);
        if (!best) {
            if (summary.empty()) summary = L"уже максимальная частота";
            continue;
        }
        DEVMODEW next = current;
        next.dmPelsWidth = static_cast<DWORD>(best->width);
        next.dmPelsHeight = static_cast<DWORD>(best->height);
        next.dmDisplayFrequency = static_cast<DWORD>(best->hz);
        next.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY;
        if (!change_display(device, next, CDS_UPDATEREGISTRY)) {
            error = "драйвер отклонил режим " + std::to_string(best->hz) + " Гц";
            continue;
        }
        // Remember the original mode once per device, so revert works even
        // after several apply calls.
        const std::string key = str::narrow(device);
        if (!has_record(displays, key, "display", "")) {
            push_record(displays, key, "display", "");
            auto& last = displays.back();
            last["width"] = current_mode.width;
            last["height"] = current_mode.height;
            last["hz"] = current_mode.hz;
        }
        ++switched;
        if (!summary.empty()) summary += L", ";
        summary += std::to_wstring(current_mode.hz) + L" → " + std::to_wstring(best->hz) + L" Гц";
    }
    if (!displays.empty()) {
        state["display"] = displays;
        save_state(state);
    }
    if (switched == 0) {
        if (error.empty()) error = str::narrow(summary.empty() ? L"нет доступных режимов" : summary);
        return false;
    }
    detail = str::narrow(summary);
    log::success("perf: display refresh rate raised (" + detail + ")");
    return true;
}

namespace {

void restore_display(const json::Value& displays) {
    if (!displays.is_array()) return;
    for (const auto& item : displays) {
        if (!item.is_object()) continue;
        const std::wstring device = str::widen(json::get_string(item, "a"));
        if (device.empty()) continue;
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        mode.dmPelsWidth = static_cast<DWORD>(json::get_int(item, "width", 0));
        mode.dmPelsHeight = static_cast<DWORD>(json::get_int(item, "height", 0));
        mode.dmDisplayFrequency = static_cast<DWORD>(json::get_int(item, "hz", 0));
        mode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY;
        if (change_display(device, mode, CDS_UPDATEREGISTRY)) {
            log::info("perf: display mode restored for " + str::narrow(device));
        }
    }
}

bool activate_plan(const std::wstring& text) {
    const auto g = parse_guid(text);
    if (!g) return false;
    return ::PowerSetActiveScheme(nullptr, &*g) == ERROR_SUCCESS;
}

}  // namespace

namespace {

// Writes one registry value and records the original value exactly once, so
// `revert` can put it back. Shared by the static plan and the dynamic GPU
// adapter entries.
bool apply_entry(json::Value& state, const RegEntry& entry) {
    const std::string hive = entry.root == HKEY_LOCAL_MACHINE ? "HKLM" : "HKCU";
    const std::string sub = str::narrow(entry.subkey);
    const std::string name = str::narrow(entry.name);
    if (!has_record(state["registry"], hive, sub, name)) {
        const auto old = read_value(entry.root, entry.subkey, entry.name);
        push_record(state["registry"], hive, sub, name);
        auto& last = state["registry"].back();
        last["existed"] = old.existed;
        last["kind"] = entry.kind == RegEntry::Kind::dword ? "dword" : "text";
        if (old.type == REG_DWORD) last["dword"] = old.dword;
        if (old.type == REG_SZ || old.type == REG_EXPAND_SZ) last["text"] = str::narrow(old.text);
    }
    return entry.kind == RegEntry::Kind::dword
               ? win::reg_write_dword(entry.root, entry.subkey, entry.name, entry.dword)
               : win::reg_write_string(entry.root, entry.subkey, entry.name, entry.text);
}

}  // namespace

ApplyReport apply(bool large_ram) {
    ApplyReport report;
    json::Value state = load_state();
    if (!state.contains("registry")) state["registry"] = json::Value::array();
    if (!state.contains("power")) state["power"] = json::Value::array();
    const bool first_run = !fsx::is_regular_file(state_path());

    // 1. Power plan: high/ultimate first, then the per-setting values.
    std::string error;
    const auto original_scheme = active_scheme();
    if (first_run && original_scheme) state["power_plan"] = str::narrow(guid_text(*original_scheme));
    if (system_tweaks::set_power_plan(true, error)) {
        ++report.applied;
        report.notes.push_back("схема питания переключена на максимальную производительность");
    } else {
        report.notes.push_back("схема питания: " + error);
    }
    const auto scheme = active_scheme();
    if (scheme) {
        const std::string scheme_text = str::narrow(guid_text(*scheme));
        const auto sub_guid = [](const wchar_t* text) {
            GUID g{};
            if (FAILED(::CLSIDFromString(text, &g))) return std::optional<GUID>{};
            return std::optional<GUID>{g};
        };
        for (const auto& ps : power_settings()) {
            ++report.total;
            const auto subgroup = sub_guid(ps.subgroup);
            const auto setting = sub_guid(ps.setting);
            if (!subgroup || !setting) continue;
            const std::string sub = str::narrow(ps.subgroup);
            const std::string set = str::narrow(ps.setting);
            const bool recorded = has_record(state["power"], sub, set, scheme_text);
            DWORD previous = 0;
            if (!recorded) {
                if (::PowerReadACValueIndex(nullptr, &*scheme, &*subgroup, &*setting, &previous) == ERROR_SUCCESS) {
                    push_record(state["power"], sub, set, scheme_text);
                    auto& last = state["power"].back();
                    last["existed"] = true;
                    last["value"] = previous;
                } else {
                    push_record(state["power"], sub, set, scheme_text);
                    state["power"].back()["existed"] = false;
                }
            }
            if (::PowerWriteACValueIndex(nullptr, &*scheme, &*subgroup, &*setting, ps.value) == ERROR_SUCCESS) {
                ++report.applied;
            }
        }
        ::PowerSetActiveScheme(nullptr, &*scheme);
    }

    // 2. Registry values.
    for (const auto& entry : registry_plan(large_ram)) {
        ++report.total;
        if (apply_entry(state, entry)) {
            ++report.applied;
        } else {
            report.notes.push_back("реестр: не удалось записать " + std::string(str::narrow(entry.name)) + " (" +
                                   win::last_error_text() + ")");
        }
    }

    state["schema"] = 1;
    if (!save_state(state)) {
        report.notes.push_back("не удалось сохранить исходные настройки для отката");
    } else {
        report.notes.push_back(str::fmt("профиль максимальной производительности: %d из %d параметров", report.applied,
                                        report.total));
    }
    report.ok = report.applied > 0;
    if (report.ok) log::success("perf: maximum performance profile applied");
    return report;
}

bool is_applied() { return fsx::is_regular_file(state_path()); }

bool revert(std::string& error) {
    if (!is_applied()) {
        error = "профиль максимальной производительности не применялся";
        return false;
    }
    const auto j = json::parse_file(state_path());
    if (!j || !j->is_object()) {
        error = "файл отката повреждён";
        return false;
    }
    int restored = 0;

    if (auto it = j->find("registry"); it != j->end() && it->is_array()) {
        for (const auto& item : *it) {
            if (!item.is_object()) continue;
            const bool is_hklm = json::get_string(item, "a") == "HKLM";
            const HKEY root = is_hklm ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
            const std::wstring sub = str::widen(json::get_string(item, "b"));
            const std::wstring name = str::widen(json::get_string(item, "c"));
            if (!json::get_bool(item, "existed", false)) {
                if (delete_value(root, sub.c_str(), name.c_str())) ++restored;
                continue;
            }
            const bool ok = json::get_string(item, "kind") == "text"
                                ? win::reg_write_string(root, sub.c_str(), name.c_str(),
                                                        str::widen(json::get_string(item, "text")))
                                : win::reg_write_dword(root, sub.c_str(), name.c_str(),
                                                       static_cast<std::uint32_t>(json::get_int(item, "dword", 0)));
            if (ok) ++restored;
        }
    }

    if (auto it = j->find("power"); it != j->end() && it->is_array()) {
        for (const auto& item : *it) {
            if (!item.is_object()) continue;
            const auto scheme = parse_guid(str::widen(json::get_string(item, "c")));
            const auto subgroup = parse_guid(str::widen(json::get_string(item, "a")));
            const auto setting = parse_guid(str::widen(json::get_string(item, "b")));
            if (!scheme || !subgroup || !setting) continue;
            if (json::get_bool(item, "existed", false)) {
                if (::PowerWriteACValueIndex(nullptr, &*scheme, &*subgroup, &*setting,
                                             static_cast<DWORD>(json::get_int(item, "value", 0))) ==
                    ERROR_SUCCESS) {
                    ++restored;
                }
            }
        }
    }

    if (auto it = j->find("power_plan"); it != j->end() && it->is_string()) {
        if (activate_plan(str::widen(it->get<std::string>()))) ++restored;
    }

    if (auto it = j->find("display"); it != j->end()) restore_display(*it);

    if (auto it = j->find("nvidia"); it != j->end() && it->is_object()) {
        std::string ignored;
        std::wstring smi = system32(L"nvidia-smi.exe");
        if (!fsx::is_regular_file(smi)) {
            const wchar_t* fallback = L"C:\\Program Files\\NVIDIA Corporation\\NVSMI\\nvidia-smi.exe";
            if (fsx::is_regular_file(fallback)) smi = fallback;
        }
        if (fsx::is_regular_file(smi)) {
            if (json::get_bool(*it, "locked", false)) {
                if (run_hidden(smi + L" -rgc", 15000, ignored)) ++restored;
            }
            if (json::get_bool(*it, "locked_mem", false)) {
                if (run_hidden(smi + L" -rmc", 15000, ignored)) ++restored;
            }
            if (json::get_bool(*it, "persistence", false)) {
                if (run_hidden(smi + L" -pm 0", 15000, ignored)) ++restored;
            }
            const double power_limit = json::get_number(*it, "power_limit_default", 0.0);
            if (power_limit > 0.0) {
                if (run_hidden(smi + L" -pl " + str::widen(str::fmt("%.0f", power_limit)), 15000, ignored)) {
                    ++restored;
                }
            }
        }
    }

    if (restored == 0) {
        error = "не удалось вернуть ни одну настройку";
        return false;
    }
    fsx::remove_file(state_path());
    log::success(str::fmt("perf: restored %d setting(s)", restored));
    return true;
}

bool gpu_max_performance(const std::string& vendor, bool lock_clocks, bool raise_power_limit,
                         std::vector<std::string>& notes, std::string& error) {
    json::Value state = load_state();
    if (!state.contains("nvidia")) state["nvidia"] = json::Value::object();
    bool ok = false;

    if (vendor == "nvidia") {
        std::wstring smi = system32(L"nvidia-smi.exe");
        if (!fsx::is_regular_file(smi)) {
            const wchar_t* fallback = L"C:\\Program Files\\NVIDIA Corporation\\NVSMI\\nvidia-smi.exe";
            if (fsx::is_regular_file(fallback)) smi = fallback;
        }
        if (!fsx::is_regular_file(smi)) {
            error = "nvidia-smi не найден — установите драйвер NVIDIA";
            return false;
        }
        std::string text;
        if (run_hidden(smi + L" -pm 1", 15000, text)) {
            state["nvidia"]["persistence"] = true;
            notes.push_back("GPU: включён режим постоянной работы (persistence mode)");
            ok = true;
        } else {
            notes.push_back("GPU: persistence mode недоступен (" + text + ")");
        }

        if (raise_power_limit) {
            // Lift the vendor power cap to the maximum the card reports. The
            // original value is stored so revert can put it back.
            std::string limits;
            if (run_hidden(smi + L" --query-gpu=power.default_limit,power.max_limit --format=csv,noheader,nounits",
                           15000, limits)) {
                const auto parts = str::split(limits, ',');
                if (parts.size() >= 2) {
                    const double def = std::atof(str::trim(parts[0]).c_str());
                    const double max = std::atof(str::trim(parts[1]).c_str());
                    if (max > def && def > 0.0) {
                        if (!state["nvidia"].contains("power_limit_default")) {
                            state["nvidia"]["power_limit_default"] = def;
                        }
                        if (run_hidden(smi + L" -pl " + str::widen(str::fmt("%.0f", max)), 15000, text)) {
                            notes.push_back(str::fmt("GPU: лимит мощности поднят до %.0f Вт", max));
                            state["nvidia"]["power_limit_raised"] = true;
                            ok = true;
                        } else {
                            notes.push_back("GPU: поднять лимит мощности не удалось (" + text + ")");
                        }
                    } else {
                        notes.push_back("GPU: лимит мощности уже максимальный");
                    }
                }
            }
        }

        if (lock_clocks) {
            // Ask the driver for the maximum supported clocks and pin both the
            // graphics and memory domain there. GeForce drivers often refuse;
            // that is reported, never forced (no voltage or thermal changes).
            std::string query;
            if (run_hidden(smi + L" --query-gpu=clocks.max.graphics,clocks.max.memory --format=csv,noheader,nounits",
                           15000, query)) {
                const auto parts = str::split(query, ',');
                const std::string core = parts.empty() ? "" : str::trim(parts[0]);
                const std::string mem = parts.size() > 1 ? str::trim(parts[1]) : "";
                std::string run_error;
                if (!core.empty() && run_hidden(smi + L" -lgc " + str::widen(core), 15000, run_error)) {
                    state["nvidia"]["locked"] = true;
                    notes.push_back("GPU: ядро зафиксировано на максимуме (" + core + " МГц)");
                    ok = true;
                } else {
                    notes.push_back("GPU: фиксация частоты ядра не поддерживается драйвером");
                }
                if (!mem.empty() && run_hidden(smi + L" -lmc " + str::widen(mem), 15000, run_error)) {
                    state["nvidia"]["locked_mem"] = true;
                    notes.push_back("GPU: память зафиксирована на максимуме (" + mem + " МГц)");
                    ok = true;
                } else if (!mem.empty()) {
                    notes.push_back("GPU: фиксация частоты памяти не поддерживается драйвером");
                }
            }
        } else {
            notes.push_back("GPU: драйверу разрешён максимальный P-State (PowerMizer)");
            ok = true;
        }
    } else if (vendor == "amd") {
        notes.push_back("GPU AMD: выставлен максимальный P-State; для разгона частот используйте AMD Adrenalin "
                        "(Overdrive) — Windows не даёт приложению менять частоты напрямую");
        ok = true;
    } else {
        notes.push_back("GPU: программные ограничения сняты; разгон частот — в BIOS/драйвере");
        ok = true;
    }

    if (ok) {
        save_state(state);
        log::success("perf: GPU maximum performance requested");
    } else if (error.empty()) {
        error = "не удалось применить настройки GPU";
    }
    return ok;
}

bool disable_gpu_ulps(std::vector<std::string>& notes, std::string& error) {
    json::Value state = load_state();
    if (!state.contains("registry")) state["registry"] = json::Value::array();
    int changed = 0;
    bool found = false;
    for (int i = 0; i < 10; ++i) {
        const std::wstring sub = std::wstring(kDisplayClass) + L"\\000" + std::to_wstring(i);
        const auto key = win::reg_open(HKEY_LOCAL_MACHINE, sub.c_str(), KEY_READ);
        if (!key) continue;
        found = true;
        const auto old = read_value(HKEY_LOCAL_MACHINE, sub.c_str(), L"EnableUlps");
        if (!has_record(state["registry"], "HKLM", str::narrow(sub), "EnableUlps")) {
            push_record(state["registry"], "HKLM", str::narrow(sub), "EnableUlps");
            auto& last = state["registry"].back();
            last["existed"] = old.existed;
            last["kind"] = "dword";
            if (old.existed) last["dword"] = old.dword;
        }
        if (win::reg_write_dword(HKEY_LOCAL_MACHINE, sub.c_str(), L"EnableUlps", 0)) ++changed;
    }
    if (!found) {
        error = "адаптеры в реестре не найдены";
        return false;
    }
    if (changed == 0) {
        error = "не удалось отключить ULPS (нужны права администратора)";
        return false;
    }
    save_state(state);
    notes.push_back(str::fmt("GPU: энергосбережение ULPS отключено для %d адаптер(ов)", changed));
    return true;
}

}  // namespace ro::perf_mode
