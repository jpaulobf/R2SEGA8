#pragma once

#include "DisplayMenu.h"
#include "Window.h"
#include "Systems/VDPGPU.h"
#include <memory>
#include <vector>

namespace R2SEGA8::Window
{
    class NtscShaderPipeline;

    // Possui as texturas e os buffers usados para apresentar o quadro da máquina.
    class VideoPresenter
    {
    public:
        VideoPresenter();
        ~VideoPresenter();
        void release();
        void draw(SDL_Window *window, SDL_Renderer *renderer, DisplaySize nativeSize,
                  unsigned visibleWidth, FullscreenMode fullscreen, DisplayShader &shader,
                  Callbacks &callbacks, bool pointerAvailable, RendererSelection &backend);

    private:
        std::unique_ptr<Systems::VDPGPU> gpu;
        SDL_Texture *videoTexture = nullptr, *shaderTexture = nullptr;
        DisplayShader initializedShader = DisplayShader::None;
        bool directShader = false;
        unsigned shaderSourceWidth = 0;
        int shaderWidth = 0, shaderHeight = 0;
        unsigned videoWidth = 0, videoHeight = 0;
        std::unique_ptr<NtscShaderPipeline> shaderPipeline;
        std::vector<std::uint32_t> shaderInput, shaderOutput;
        std::vector<std::uint8_t> scanlinePixels;
    };
}