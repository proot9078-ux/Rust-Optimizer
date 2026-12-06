#pragma once
// Runtime dependency check: a fresh Windows install often lacks the Visual C++
// runtime and DirectX 9 pieces the games (and some launchers) need. The check is
// read-only; `ensure` installs what is missing through winget when available.
#include <string>
#include <vector>

namespace ro::deps {

struct Dependency {
    std::wstring name;
    bool installed = false;
    std::wstring detail;
    std::string winget_id;  // empty when Windows/registry only
};

struct EnsureReport {
    bool ok = true;
    int installed = 0;
    std::vector<Dependency> deps;
    std::vector<std::string> notes;
};

std::vector<Dependency> check();

// Installs missing dependencies silently. `install` false only checks.
EnsureReport ensure(bool install);

}  // namespace ro::deps
