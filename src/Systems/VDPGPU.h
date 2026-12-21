#pragma once
#include "Core/VDP/TMS9918/TMS9918.h"
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_render.h>

namespace R2SEGA8::Systems
{
    class VDPGPU final
    {
    public:
        VDPGPU() = default;
        VDPGPU(const VDPGPU &) = delete;
        VDPGPU &operator=(const VDPGPU &) = delete;
        ~VDPGPU();
        bool initialize(SDL_Renderer *renderer = nullptr);
        SDL_Texture *present(const Core::TMS9918::Raster &raster);
        bool submit(const Core::TMS9918::Raster &raster) { return ready_ && dispatch(raster, nullptr); }
        bool waitIdle() const { return ready_ && SDL_WaitForGPUIdle(device_); }
        bool verify(const Core::TMS9918::Raster &raster, const std::uint8_t *reference)
        {
            return ready_ && download_ && reference && dispatch(raster, reference);
        }
        bool ready() const { return ready_; }
        std::uint64_t frames() const { return frames_; }
        std::uint64_t mismatches() const { return mismatches_; }

    private:
        bool dispatch(const Core::TMS9918::Raster &raster, const std::uint8_t *rgba);
        SDL_GPUDevice *device_ = nullptr;
        SDL_GPUComputePipeline *pipeline_ = nullptr;
        SDL_GPUBuffer *input_ = nullptr;
        SDL_GPUTexture *output_ = nullptr;
        SDL_Texture *view_ = nullptr;
        bool ownsDevice_ = false;
        SDL_GPUTransferBuffer *upload_ = nullptr, *download_ = nullptr;
        bool attempted_ = false, ready_ = false;
        std::uint64_t frames_ = 0, mismatches_ = 0;
    };
}
