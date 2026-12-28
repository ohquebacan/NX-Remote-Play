// Modified by OH! QUÉ BACÁN (https://github.com/ohquebacan) in December 2026 for OQB Remote Play; see CAMBIOS-OQB.md.
#pragma once

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include "glad.h"
#define IMGUI_DEFINE_MATH_OPERATORS
#include "imgui/imgui.h"
#include "imgui/imgui_internal.h"

namespace UI
{
constexpr uint32_t WindowWidth = 1280;
constexpr uint32_t WindowHeight = 720;

extern GLFWwindow *MainWindow;

extern float WRatio;
extern float HRatio;

void SmallFont();
// Text, big titles and pixel letters. Fuente gives the smallest one loaded that is at least `size` tall.
enum class Letra
{
    Texto,
    Titulo,
    Pixel
};
ImFont *Fuente(Letra face, float size);
void PopFont();

bool Init();
void Exit();

void StartFrame();
void EndFrame();

} // namespace UI

namespace Glfw
{
// while true, a window-close request raised by the + button is ignored (see MainLoop in UI.cpp).
extern bool BlockPlusExit;
bool MainLoop();
void SetShouldClose();
} // namespace Glfw
