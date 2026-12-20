#pragma once

#include "Callbacks.h"
#include "FullscreenController.h"
#include <array>
#include <optional>
#include <string_view>

namespace R2SEGA8::Window
{
    enum class DisplayShader
    {
        None,
        Gauss,
        HQ2,
        CRT,
        CRT3D,
        ScaleFX
    };
    enum class FullscreenMode
    {
        None,
        Stretched,
        Aspect
    };

    struct RenderBackend
    {
        const char *label;
        const char *driver;
    };

    // Ordem persistida nos perfis desde a versão 3.
    inline constexpr std::array renderBackends{
        RenderBackend{"Software", "software"}, RenderBackend{"DirectX", "direct3d11"},
        RenderBackend{"OpenGL", "opengl"}, RenderBackend{"Vulkan", "vulkan"}};

    struct RendererSelection
    {
        int active = -1;
        std::array<bool, renderBackends.size()> available{};
        std::optional<int> pending;
        bool persist = false;
        bool fallback = false;
    };

    struct DisplayMenuContext
    {
        Callbacks &callbacks;
        FullscreenController &resolution;
        SDL_Window *window;
        unsigned &scale;
        unsigned &pendingScale;
        FullscreenMode &pendingFullscreen;
        DisplayShader &shader;
        RendererSelection &render;
    };

    void drawDisplayMenu(DisplayMenuContext context);
}