#include "catch_amalgamated.hpp"

#include <windows.h>

#include <algorithm>
#include <string>
#include <vector>

#include "ro/perf_mode.hpp"

using namespace ro;

TEST_CASE("perf power plan covers turbo, C-states and core parking", "[perf]") {
    const auto settings = perf_mode::power_settings();
    REQUIRE(settings.size() >= 8);

    // No duplicated (subgroup, setting) pairs: writing the same value twice is
    // harmless, but a duplicate means a copy/paste error in the plan.
    for (std::size_t i = 0; i < settings.size(); ++i) {
        for (std::size_t j = i + 1; j < settings.size(); ++j) {
            const bool same = std::wstring(settings[i].subgroup) == settings[j].subgroup &&
                              std::wstring(settings[i].setting) == settings[j].setting;
            REQUIRE_FALSE(same);
        }
    }

    bool min_state = false;
    bool boost = false;
    bool cstates = false;
    bool parking = false;
    bool boost_policy = false;
    bool duty_cycle = false;
    for (const auto& s : settings) {
        const std::wstring id(s.setting);
        if (id == L"893dee8e-2bef-41e0-89c6-b55d0929964c") min_state = s.value == 100;
        if (id == L"be337238-0d82-4146-a960-4f3749d470c7") boost = s.value == 2;
        if (id == L"5d76a2ca-e8c0-402f-a133-2158492d58ad") cstates = s.value == 1;
        if (id == L"0cc5b647-c1df-4637-891a-dec35c318583") parking = s.value == 100;
        if (id == L"45bcc044-d885-43e2-8605-ee0ec6e96b59") boost_policy = s.value == 100;
        if (id == L"4b92d758-5a24-4851-a470-815d78aee119") duty_cycle = s.value == 0;
    }
    REQUIRE(min_state);
    REQUIRE(boost);
    REQUIRE(cstates);
    REQUIRE(parking);
    REQUIRE(boost_policy);
    REQUIRE(duty_cycle);
}

TEST_CASE("perf registry plan is safe and RAM aware", "[perf]") {
    const auto small = perf_mode::registry_plan(false);
    const auto large = perf_mode::registry_plan(true);

    const auto find = [](const std::vector<perf_mode::RegEntry>& plan, const wchar_t* name) {
        return std::find_if(plan.begin(), plan.end(),
                            [&](const perf_mode::RegEntry& e) { return std::wstring(e.name) == name; });
    };

    const auto separation = find(large, L"Win32PrioritySeparation");
    REQUIRE(separation != large.end());
    REQUIRE(separation->dword == 0x26);  // short, variable quanta for the foreground

    REQUIRE(find(small, L"DisablePagingExecutive") == small.end());
    REQUIRE(find(large, L"DisablePagingExecutive") != large.end());

    const auto games_priority = find(large, L"Priority");
    REQUIRE(games_priority != large.end());
    REQUIRE(games_priority->dword == 6);

    const auto category = find(large, L"Scheduling Category");
    REQUIRE(category != large.end());
    REQUIRE(category->kind == perf_mode::RegEntry::Kind::text);
    REQUIRE(std::wstring(category->text) == L"High");

    const auto boost_mode = find(large, L"PerfBoostMode");
    REQUIRE(boost_mode != large.end());
    REQUIRE(boost_mode->dword == 2);
    REQUIRE(boost_mode->root == HKEY_LOCAL_MACHINE);
}

TEST_CASE("max refresh picks the fastest mode at the current resolution", "[perf][display]") {
    using perf_mode::DisplayMode;
    const DisplayMode current{1920, 1080, 60};

    const std::vector<DisplayMode> modes = {
        {1920, 1080, 60}, {1920, 1080, 144}, {2560, 1440, 165}, {1920, 1080, 120},
    };
    const auto best = perf_mode::pick_max_refresh(modes, current);
    REQUIRE(best.has_value());
    REQUIRE(best->hz == 144);
    REQUIRE(best->width == 1920);

    // Already at the maximum: nothing to change.
    const std::vector<DisplayMode> only_current = {{1920, 1080, 60}, {1920, 1080, 50}};
    REQUIRE_FALSE(perf_mode::pick_max_refresh(only_current, current).has_value());

    // Unknown current rate: take the fastest mode available.
    REQUIRE(perf_mode::pick_max_refresh(modes, DisplayMode{1920, 1080, 0})->hz == 144);
    REQUIRE_FALSE(perf_mode::pick_max_refresh({}, current).has_value());
}
