#pragma once
#include "Core/VDP/VideoRaster.h"
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_render.h>

namespace R2SEGA8::Systems
{
    struct GPUDisplay
    {
        bool crop = false;
        unsigned scanlineLevel = 0;
        bool dithering = false, transparency = false;
    };

    class VDPGPU final
    {
    public:
        VDPGPU() = default;
        VDPGPU(const VDPGPU &) = delete;
        VDPGPU &operator=(const VDPGPU &) = delete;
        ~VDPGPU();
        bool initialize(SDL_Renderer *renderer = nullptr);
        SDL_Texture *present(const Core::VideoRaster &raster, GPUDisplay display);
        bool submit(const Core::VideoRaster &raster) { return ready_ && dispatch(raster, nullptr, {}); }
        bool waitIdle() const { return ready_ && SDL_WaitForGPUIdle(device_); }
        bool verify(const Core::VideoRaster &raster, const std::uint8_t *reference, GPUDisplay display = {})
        {
            return ready_ && download_ && reference && dispatch(raster, reference, display);
        }
        bool ready() const { return ready_; }
        std::uint64_t uploadedBytes() const { return uploadedBytes_; }
        std::uint64_t frames() const { return frames_; }
        std::uint64_t mismatches() const { return mismatches_; }

    private:
        bool dispatch(const Core::VideoRaster &raster, const std::uint8_t *rgba, GPUDisplay display);
        SDL_GPUDevice *device_ = nullptr;
        SDL_GPUComputePipeline *pipeline_ = nullptr, *filtered_ = nullptr;
        SDL_GPUComputePipeline *createPipeline(bool layers);
        SDL_GPUBuffer *input_ = nullptr;
        struct Target
        {
            unsigned width, height;
            SDL_GPUTexture *output = nullptr;
            SDL_Texture *view = nullptr;
        };
        bool createTarget(Target &target);
        Target full_{Core::VideoRaster::Width, Core::VideoRaster::Height};
        Target lcd_{Core::VideoRaster::LcdWidth, Core::VideoRaster::LcdHeight};
        Target cropped_{Core::VideoRaster::Width - 8, Core::VideoRaster::Height};
        Target croppedLcd_{Core::VideoRaster::LcdWidth - 8, Core::VideoRaster::LcdHeight};
        Target &targetFor(const Core::VideoRaster &raster, GPUDisplay display)
        {
            if (raster.lcd())
                return display.crop ? croppedLcd_ : lcd_;
            return display.crop ? cropped_ : full_;
        }
        SDL_Renderer *renderer_ = nullptr;
        bool ownsDevice_ = false;
        SDL_GPUTransferBuffer *upload_ = nullptr, *download_ = nullptr;
        bool attempted_ = false, ready_ = false;
        std::uint64_t frames_ = 0, mismatches_ = 0, uploadedBytes_ = 0;
    };
}