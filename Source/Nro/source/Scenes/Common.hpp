// Modified by OH! QUÉ BACÁN (https://github.com/ohquebacan) in December 2026 for OQB Remote Play; see CAMBIOS-OQB.md.
#pragma once

#include <string>
#include <cstdint>
#include <string_view>
#include <cstring>
#include <cctype>
#include <algorithm>

#include "../UI/UI.hpp"
#include "../UI/Image.hpp"
#include "../Platform/Platform.hpp"

#include <switch.h>

static void SetupMainWindow(const char *name, float padding = 0)
{
    ImGui::SetNextWindowSize({UI::WindowWidth - padding, UI::WindowHeight});
    ImGui::SetNextWindowPos({(UI::WindowWidth - (UI::WindowWidth - padding)) / 2, 0});

    ImGui::Begin(name, 0,
                 (ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize) &
                     ~ImGuiWindowFlags_NoScrollbar);
}
