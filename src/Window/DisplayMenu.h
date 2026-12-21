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

    // A ordem define os índices salvos nos perfis.
    inline constexpr std::array renderBackends{
        RenderBackend{"Software", "software"}, RenderBackend{"DirectX", "direct3d11"},
        RenderBackend{"OpenGL", "opengl"}, RenderBackend{"Vulkan", "vulkan"}};

    struct RendererSelection
    {
        static constexpr int DirectGPU = -2;
        int active = -1, previous = -1;
        bool gpuAvailable = false, renderWithGPU = false, gpuFailed = false;
        int cpuRenderer() const { return active == DirectGPU ? previous : active; }

        void requestGPU(bool enable, int renderer = -1)
        {
            renderWithGPU = enable && gpuAvailable;
            gpuFailed = false;
            persist = false;
            if (renderWithGPU)
            {
                previous = renderer >= 0 ? renderer : cpuRenderer();
                pending = DirectGPU;
            }
            else if (renderer >= 0 || active == DirectGPU)
                pending = renderer >= 0 ? renderer : previous;
            else
                pending.reset();
        }

        void fallbackToCPU()
        {
            renderWithGPU = false;
            gpuFailed = true;
            pending = previous;
            persist = false;
        }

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