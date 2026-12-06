#include "ro/deps.hpp"

#include <windows.h>

#include <algorithm>
#include <cstdlib>

#include "ro/fs.hpp"
#include "ro/log.hpp"
#include "ro/str.hpp"
#include "ro/win32.hpp"

namespace ro::deps {

namespace {

std::wstring system32() {
    wchar_t dir[MAX_PATH]{};
    ::GetSystemDirectoryW(dir, MAX_PATH);
    return std::wstring(dir);
}

bool system32_has(const wchar_t* file) {
    return fsx::is_regular_file(std::filesystem::path(system32()) / file);
}

bool run_hidden(const std::wstring& command_line, DWORD timeout_ms, std::string& output) {
    std::wstring cmd = command_line;
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE read_end = nullptr;
    HANDLE write_end = nullptr;
    if (!::CreatePipe(&read_end, &write_end, &sa, 0)) return false;
    ::SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = write_end;
    si.hStdError = write_end;
    PROCESS_INFORMATION pi{};
    if (!::CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si,
                          &pi)) {
        ::CloseHandle(read_end);
        ::CloseHandle(write_end);
        return false;
    }
    ::CloseHandle(write_end);
    win::unique_handle process(pi.hProcess);
    win::unique_handle thread(pi.hThread);
    const DWORD wait = ::WaitForSingleObject(pi.hProcess, timeout_ms);
    if (wait != WAIT_OBJECT_0) ::TerminateProcess(pi.hProcess, 1);
    char buffer[4096]{};
    DWORD got = 0;
    while (::ReadFile(read_end, buffer, sizeof(buffer) - 1, &got, nullptr) && got > 0) {
        buffer[got] = '\0';
        output += buffer;
    }
    ::CloseHandle(read_end);
    DWORD code = 1;
    ::GetExitCodeProcess(pi.hProcess, &code);
    return wait == WAIT_OBJECT_0 && code == 0;
}

int dotnet_release() {
    if (auto v = win::reg_read_dword(HKEY_LOCAL_MACHINE,
                                     L"SOFTWARE\\Microsoft\\NET Framework Setup\\NDP\\v4\\Full", L"Release")) {
        return static_cast<int>(*v);
    }
    return 0;
}

bool winget_available() {
    wchar_t found[MAX_PATH * 2]{};
    const DWORD n = ::SearchPathW(nullptr, L"winget.exe", nullptr, static_cast<DWORD>(std::size(found)), found,
                                  nullptr);
    if (n > 0 && n < std::size(found)) return true;
    // WindowsApps is not always on PATH; probe the per-user alias as well.
    wchar_t local[MAX_PATH * 2]{};
    if (::GetEnvironmentVariableW(L"LOCALAPPDATA", local, static_cast<DWORD>(std::size(local))) > 0) {
        return fsx::is_regular_file(std::filesystem::path(local) / L"Microsoft" / L"WindowsApps" / L"winget.exe");
    }
    return false;
}

std::wstring winget_path() {
    wchar_t found[MAX_PATH * 2]{};
    const DWORD n = ::SearchPathW(nullptr, L"winget.exe", nullptr, static_cast<DWORD>(std::size(found)), found,
                                  nullptr);
    if (n > 0 && n < std::size(found)) return found;
    wchar_t local[MAX_PATH * 2]{};
    if (::GetEnvironmentVariableW(L"LOCALAPPDATA", local, static_cast<DWORD>(std::size(local))) > 0) {
        const auto p = std::filesystem::path(local) / L"Microsoft" / L"WindowsApps" / L"winget.exe";
        if (fsx::is_regular_file(p)) return p.wstring();
    }
    return L"winget.exe";
}

}  // namespace

std::vector<Dependency> check() {
    std::vector<Dependency> out;

    Dependency vc;
    vc.name = L"Visual C++ 2015–2022 (x64)";
    vc.installed = system32_has(L"vcruntime140.dll") && system32_has(L"msvcp140.dll");
    vc.detail = vc.installed ? L"установлен" : L"отсутствует — нужен для RUST/WOOH";
    vc.winget_id = "Microsoft.VCRedist.2015+.x64";
    out.push_back(vc);

    Dependency dx;
    dx.name = L"DirectX 9 / 11 runtime";
    dx.installed = system32_has(L"d3dx9_43.dll") || system32_has(L"d3d11.dll");
    dx.detail = dx.installed ? L"установлен" : L"нет d3dx9_43.dll — некоторые игры не запустятся";
    dx.winget_id = "Microsoft.DirectX";
    out.push_back(dx);

    Dependency net;
    net.name = L".NET Framework 4.8";
    const int release = dotnet_release();
    net.installed = release >= 528040;
    net.detail = net.installed ? (L"установлен (release " + std::to_wstring(release) + L")")
                               : L"отсутствует или устарел";
    net.winget_id = "Microsoft.DotNet.Framework.Development";
    out.push_back(net);

    return out;
}

EnsureReport ensure(bool install) {
    EnsureReport report;
    const bool has_winget = winget_available();
    std::string output;

    for (const auto& dep : check()) {
        report.deps.push_back(dep);
        if (dep.installed) continue;
        report.ok = false;
        report.notes.push_back(str::narrow(dep.name) + ": " + str::narrow(dep.detail));
        if (!install) continue;
        if (dep.winget_id.empty()) continue;
        if (!has_winget) {
            report.notes.push_back("winget недоступен — установите «App Installer» из Microsoft Store, "
                                   "затем повторите проверку");
            continue;
        }
        const std::wstring cmd = winget_path() + L" install --id " + str::widen(dep.winget_id) +
                                 L" -e --silent --accept-package-agreements --accept-source-agreements";
        if (run_hidden(cmd, 600000, output)) {
            ++report.installed;
            report.notes.push_back(str::narrow(dep.name) + ": установлено");
            log::success("deps: installed " + str::narrow(dep.name));
        } else {
            report.notes.push_back(str::narrow(dep.name) + ": установка не удалась (" + str::trim(output) + ")");
            log::warn("deps: failed to install " + str::narrow(dep.name));
        }
    }
    if (report.deps.size() == 0) report.ok = true;
    if (report.ok) report.notes.push_back("все зависимости на месте");
    return report;
}

}  // namespace ro::deps
