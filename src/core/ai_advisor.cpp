#include "ro/ai_advisor.hpp"

#include <windows.h>

#include <cstdint>

#include "ro/deps.hpp"
#include "ro/fs.hpp"
#include "ro/hardware.hpp"
#include "ro/log.hpp"
#include "ro/memory.hpp"
#include "ro/perf_mode.hpp"
#include "ro/str.hpp"
#include "ro/system_tweaks.hpp"
#include "ro/win32.hpp"

namespace ro::ai_advisor {

namespace {

std::wstring human(std::uint64_t bytes) { return str::human_bytes_w(bytes); }

std::uint64_t system_drive_free(std::uint64_t& total) {
    wchar_t windows[MAX_PATH]{};
    ::GetWindowsDirectoryW(windows, MAX_PATH);
    const std::wstring root = std::wstring(windows, 3);
    ULARGE_INTEGER free_bytes{};
    ULARGE_INTEGER total_bytes{};
    if (::GetDiskFreeSpaceExW(root.c_str(), &free_bytes, &total_bytes, nullptr)) {
        total = total_bytes.QuadPart;
        return free_bytes.QuadPart;
    }
    total = 0;
    return 0;
}

}  // namespace

std::wstring AuditReport::summary() const {
    if (findings.empty()) return L"ИИ: критичных проблем не найдено";
    return L"ИИ: проверено " + std::to_wstring(checked) + L" пунктов, применено " +
           std::to_wstring(applied) + L", замечаний " + std::to_wstring(findings.size());
}

AuditReport audit(bool apply_safe) {
    AuditReport report;
    const auto hw = ro::gather();
    const bool admin = win::is_admin();

    auto add = [&](std::wstring title, std::wstring detail, bool applied, bool warning = false) {
        ++report.checked;
        if (applied) ++report.applied;
        report.findings.push_back(Finding{std::move(title), std::move(detail), applied, warning});
    };

    if (!admin) {
        add(L"Права администратора", L"часть системных твиков недоступна без UAC — перезапустите от имени "
                                    L"администратора",
            false, true);
    }

    // --- memory -------------------------------------------------------------
    const auto mem = mem::snapshot();
    if (mem.total_bytes > 0) {
        const unsigned used = mem.total_bytes > 0
                                  ? static_cast<unsigned>(100ull * (mem.total_bytes - mem.available_bytes) /
                                                          mem.total_bytes)
                                  : 0;
        if (mem.available_bytes < mem.total_bytes / 10) {
            bool done = false;
            if (apply_safe && admin) {
                const auto purge = mem::purge_standby_list();
                done = purge.ok;
                if (done) log::success("ai: standby list purged, freed " + str::human_bytes(purge.freed_bytes));
            }
            add(L"Мало свободной памяти",
                L"занято " + std::to_wstring(used) + L" %, свободно " + human(mem.available_bytes),
                done, !done);
        } else {
            add(L"Память", L"свободно " + human(mem.available_bytes) + L" из " + human(mem.total_bytes), false);
        }
    }

    // --- power / CPU --------------------------------------------------------
    if (apply_safe && admin) {
        std::string error;
        const bool power = system_tweaks::set_power_plan(true, error);
        add(L"Схема питания", power ? L"включена максимальная производительность"
                                    : L"не удалось: " + str::widen(error),
            power, !power);
    } else {
        add(L"Схема питания", L"включите профиль максимальной производительности", false);
    }

    if (apply_safe && admin) {
        const auto perf = perf_mode::apply(hw.ram_bytes >= 16ull * 1024ull * 1024ull * 1024ull);
        add(L"Профиль Windows", perf.ok ? L"турбо-буст, C-States и парковка ядер настроены"
                                        : L"профиль применить не удалось",
            perf.ok, !perf.ok);
    }

    // --- GPU ----------------------------------------------------------------
    if (hw.gpu.valid) {
        if (hw.hags_supported && !hw.hags_enabled && apply_safe) {
            std::string error;
            const bool ok = system_tweaks::set_hags(true, error);
            add(L"Аппаратное планирование GPU (HAGS)",
                ok ? L"включено — меньше задержка кадров" : L"не удалось: " + str::widen(error), ok, !ok);
        }
        if (apply_safe && admin) {
            std::vector<std::string> notes;
            std::string error;
            const bool gpu = perf_mode::gpu_max_performance(hw.gpu.vendor, false, true, notes, error);
            std::wstring detail = L"максимальный P-State и лимит мощности";
            for (const auto& n : notes) detail += L"; " + str::widen(n);
            add(L"Видеокарта", detail, gpu, !gpu);
            if (gpu) {
                std::vector<std::string> ulps_notes;
                std::string ulps_error;
                perf_mode::disable_gpu_ulps(ulps_notes, ulps_error);
            }
        }
    }

    // --- display ------------------------------------------------------------
    if (apply_safe) {
        std::string detail;
        std::string error;
        const bool refresh = perf_mode::set_max_refresh_rate(detail, error);
        add(L"Монитор", refresh ? str::widen(detail) : L"уже максимальная частота", refresh, false);
    }

    // --- Windows gaming features -------------------------------------------
    const auto fresh = ro::gather();
    if (fresh.game_dvr_enabled) {
        std::string error;
        const bool ok = apply_safe && system_tweaks::set_game_dvr(false, error);
        add(L"Game DVR", ok ? L"фоновая запись отключена" : L"включён — тратит ресурсы", ok, !ok);
    } else {
        add(L"Game DVR", L"уже отключён", false);
    }
    if (!fresh.game_mode_enabled) {
        std::string error;
        const bool ok = apply_safe && system_tweaks::set_game_mode(true, error);
        add(L"Game Mode", ok ? L"включён" : L"выключен — включите для приоритета игры", ok, !ok);
    }

    // --- storage ------------------------------------------------------------
    std::uint64_t total_disk = 0;
    const std::uint64_t free_disk = system_drive_free(total_disk);
    if (total_disk > 0) {
        const unsigned free_pct = static_cast<unsigned>(100ull * free_disk / total_disk);
        add(L"Диск C:", L"свободно " + std::to_wstring(free_pct) + L" % (" + human(free_disk) + L")",
            false, free_pct < 10);
    }

    // --- dependencies -------------------------------------------------------
    const auto dep_report = deps::ensure(apply_safe);
    for (const auto& dep : dep_report.deps) {
        add(dep.name, dep.detail, dep.installed, !dep.installed);
    }
    for (const auto& note : dep_report.notes) log::info("ai/deps: " + note);

    // --- driver / OS hints --------------------------------------------------
    if (hw.gpu.valid && hw.gpu.vendor == "nvidia") {
        add(L"Драйвер NVIDIA", L"держите Game Ready Driver актуальным (GeForce Experience / nvidia.com)", false);
    }
    add(L"Операционная система", hw.os_display, false);

    if (report.applied > 0) log::success("ai: audit applied " + std::to_string(report.applied) + " fix(es)");
    return report;
}

}  // namespace ro::ai_advisor
