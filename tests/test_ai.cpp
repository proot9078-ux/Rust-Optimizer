#include <catch_amalgamated.hpp>

#include "ro/ai_advisor.hpp"
#include "ro/deps.hpp"

using namespace ro;

TEST_CASE("ai audit summary reports counts", "[ai]") {
    ai_advisor::AuditReport report;
    REQUIRE(report.summary().find(L"критичных") != std::wstring::npos);

    report.checked = 5;
    report.applied = 2;
    ai_advisor::Finding f;
    f.title = L"Тест";
    f.applied = true;
    report.findings.push_back(f);

    const auto text = report.summary();
    REQUIRE(text.find(L"5") != std::wstring::npos);
    REQUIRE(text.find(L"2") != std::wstring::npos);
    REQUIRE(text.find(L"1") != std::wstring::npos);
}

TEST_CASE("dependency check always covers the core runtimes", "[deps]") {
    const auto deps = deps::check();
    REQUIRE(deps.size() >= 3);

    bool has_vc = false;
    bool has_dx = false;
    bool has_net = false;
    for (const auto& d : deps) {
        REQUIRE_FALSE(d.name.empty());
        REQUIRE_FALSE(d.detail.empty());
        const auto& n = d.name;
        if (n.find(L"Visual C++") != std::wstring::npos) has_vc = true;
        if (n.find(L"DirectX") != std::wstring::npos) has_dx = true;
        if (n.find(L".NET") != std::wstring::npos) has_net = true;
    }
    REQUIRE(has_vc);
    REQUIRE(has_dx);
    REQUIRE(has_net);
}

TEST_CASE("dependency check is read-only and repeatable", "[deps]") {
    const auto a = deps::check();
    const auto b = deps::check();
    REQUIRE(a.size() == b.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        REQUIRE(a[i].name == b[i].name);
        REQUIRE(a[i].installed == b[i].installed);
    }
}
