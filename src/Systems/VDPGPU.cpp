#include "VDPGPU.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#include <d3dcompiler.h>
#endif

namespace R2SEGA8::Systems
{
    using VDP = Core::VideoRaster;
    static_assert(VDP::Width == 256 && VDP::Height == 192 && VDP::SpriteStride == 65);

    VDPGPU::~VDPGPU()
    {
        if (!device_)
            return;
        for (auto *target : {&full_, &lcd_, &cropped_, &croppedLcd_})
        {
            if (target->view)
                SDL_DestroyTexture(target->view);
            if (target->output)
                SDL_ReleaseGPUTexture(device_, target->output);
        }
        if (upload_)
            SDL_ReleaseGPUTransferBuffer(device_, upload_);
        if (download_)
            SDL_ReleaseGPUTransferBuffer(device_, download_);
        if (input_)
            SDL_ReleaseGPUBuffer(device_, input_);
        if (pipeline_)
            SDL_ReleaseGPUComputePipeline(device_, pipeline_);
        if (filtered_)
            SDL_ReleaseGPUComputePipeline(device_, filtered_);
        if (ownsDevice_)
            SDL_DestroyGPUDevice(device_);
    }

    SDL_GPUComputePipeline *VDPGPU::createPipeline(bool layers)
    {
#ifdef _WIN32
        static constexpr char shader[] =
#include "TMS9918Shader.inc"
            ;
        ID3DBlob *code = nullptr, *errors = nullptr;
        const char *entrypoint = layers ? "filtered" : "main";
        const auto hr = D3DCompile(shader, sizeof(shader) - 1, "tms9918.hlsl", nullptr, nullptr,
                                   entrypoint, "cs_5_1", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
        if (errors)
        {
            std::fprintf(stderr, "VDPGPU: %s\n", static_cast<char *>(errors->GetBufferPointer()));
            errors->Release();
        }
        if (FAILED(hr))
        {
            SDL_SetError("Unable to compile VDP compute shader");
            return nullptr;
        }
        SDL_GPUComputePipelineCreateInfo info{};
        info.code = static_cast<const Uint8 *>(code->GetBufferPointer());
        info.code_size = code->GetBufferSize();
        info.entrypoint = entrypoint;
        info.format = SDL_GPU_SHADERFORMAT_DXBC;
        info.num_readonly_storage_buffers = info.num_readwrite_storage_textures = 1;
        info.num_uniform_buffers = 1;
        info.threadcount_x = layers ? 256 : 16;
        info.threadcount_y = layers ? 1 : 16;
        info.threadcount_z = 1;
        auto *pipeline = SDL_CreateGPUComputePipeline(device_, &info);
        code->Release();
        return pipeline;
#else
        (void)layers;
        return nullptr;
#endif
    }

    bool VDPGPU::initialize(SDL_Renderer *renderer)
    {
        if (attempted_)
            return ready_;
        attempted_ = true;
#ifdef _WIN32
        ownsDevice_ = !renderer;
        device_ = renderer ? SDL_GetGPURendererDevice(renderer)
                           : SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXBC, false, "direct3d12");
        if (!device_)
            return false;
        pipeline_ = createPipeline(false);
        if (!pipeline_)
            return false;
        const SDL_GPUBufferCreateInfo in{SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ, VDP::MaxUploadBytes, 0};
        const SDL_GPUTransferBufferCreateInfo up{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, in.size, 0};
        const SDL_GPUTransferBufferCreateInfo down{SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, VDP::FrameBytes, 0};
        input_ = SDL_CreateGPUBuffer(device_, &in);
        upload_ = SDL_CreateGPUTransferBuffer(device_, &up);
        renderer_ = renderer;
        if (!renderer)
            download_ = SDL_CreateGPUTransferBuffer(device_, &down);
        ready_ = input_ && upload_ && (renderer || download_);
        return ready_;
#else
        return SDL_SetError("VDPGPU prototype requires DXBC and D3D12");
#endif
    }

    bool VDPGPU::createTarget(Target &target)
    {
        SDL_GPUTextureCreateInfo out{};
        out.type = SDL_GPU_TEXTURETYPE_2D;
        out.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        out.usage = SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        out.width = target.width;
        out.height = target.height;
        out.layer_count_or_depth = out.num_levels = 1;
        target.output = SDL_CreateGPUTexture(device_, &out);
        if (!target.output)
            return false;
        std::printf("VDPGPU: %s, %ux%u, %s\n", SDL_GetGPUDeviceDriver(device_), target.width, target.height,
                    renderer_ ? "direct texture" : "CPU comparison enabled");
        if (renderer_)
        {
            const auto props = SDL_CreateProperties();
            if (!props)
                return false;
            if (SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32) &&
                SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, target.width) &&
                SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, target.height) &&
                SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, target.output))
                target.view = SDL_CreateTextureWithProperties(renderer_, props);
            SDL_DestroyProperties(props);
            return target.view != nullptr;
        }
        return true;
    }

    bool VDPGPU::dispatch(const Core::VideoRaster &raster, const std::uint8_t *rgba, GPUDisplay display)
    {
        const bool layers = (raster.words[0] & VDP::Sega) && (display.dithering || display.transparency);
        if (layers && !filtered_)
        {
            filtered_ = createPipeline(true);
            if (!filtered_)
                return false;
        }
        auto &target = targetFor(raster, display);
        if (!target.output && !createTarget(target))
            return false;
        auto *mapped = SDL_MapGPUTransferBuffer(device_, upload_, true);
        if (!mapped)
            return false;
        const auto bytes = raster.upload(mapped, layers);
        SDL_UnmapGPUTransferBuffer(device_, upload_);
        if (!bytes)
            return SDL_SetError("Invalid raster sprite count or display mode");
        auto *cmd = SDL_AcquireGPUCommandBuffer(device_);
        if (!cmd)
            return false;
        const SDL_GPUTransferBufferLocation src{upload_, 0};
        const SDL_GPUBufferRegion in{input_, 0, bytes};
        auto *copy = SDL_BeginGPUCopyPass(cmd);
        SDL_UploadToGPUBuffer(copy, &src, &in, true);
        uploadedBytes_ += bytes;
        SDL_EndGPUCopyPass(copy);

        SDL_GPUStorageTextureReadWriteBinding binding{};
        binding.texture = target.output;
        auto *pass = SDL_BeginGPUComputePass(cmd, &binding, 1, nullptr, 0);
        SDL_BindGPUComputePipeline(pass, layers ? filtered_ : pipeline_);
        SDL_BindGPUComputeStorageBuffers(pass, 0, &input_, 1);
        const Uint32 level = display.scanlineLevel ? std::clamp(display.scanlineLevel, 5u, 25u) : 0;
        const Uint32 effects = (display.dithering ? 1u : 0u) | (display.transparency ? 2u : 0u) | (raster.lcd() ? 4u : 0u);
        const Uint32 params[] = {target.width, display.crop ? 8u : 0u, 100u - level, effects};
        SDL_PushGPUComputeUniformData(cmd, 0, params, sizeof(params));
        if (layers)
            SDL_DispatchGPUCompute(pass, 1, target.height, 1);
        else
            SDL_DispatchGPUCompute(pass, (target.width + 15) / 16, target.height / 16, 1);
        SDL_EndGPUComputePass(pass);
        // A janela amostra a própria textura na fila do mesmo dispositivo SDL.
        if (!rgba)
        {
            if (!SDL_SubmitGPUCommandBuffer(cmd))
                return false;
            ++frames_;
            return true;
        }
        // Somente o verificador precisa ler os pixels de volta.
        const SDL_GPUTextureRegion out{target.output, 0, 0, 0, 0, 0, target.width, target.height, 1};
        const SDL_GPUTextureTransferInfo dst{download_, 0, VDP::Width, target.height};
        copy = SDL_BeginGPUCopyPass(cmd);
        SDL_DownloadFromGPUTexture(copy, &out, &dst);
        SDL_EndGPUCopyPass(copy);
        auto *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        if (!fence)
            return false;
        const bool ok = SDL_WaitForGPUFences(device_, true, &fence, 1);
        SDL_ReleaseGPUFence(device_, fence);
        if (!ok)
            return false;
        auto *result = static_cast<Uint8 *>(SDL_MapGPUTransferBuffer(device_, download_, false));
        if (!result)
            return false;
        ++frames_;
        // O quadro de referência e o download têm passo de 256 pixels, inclusive no LCD.
        for (unsigned y = 0; y < target.height; ++y)
        {
            const unsigned start = y * VDP::Width * 4;
            if (!std::memcmp(result + start, rgba + start, target.width * 4))
                continue;
            if (++mismatches_ == 1)
            {
                unsigned i = start;
                while (result[i] == rgba[i])
                    ++i;
                std::fprintf(stderr, "VDPGPU: frame %llu, x=%u y=%u channel=%u GPU=%u CPU=%u\n",
                             static_cast<unsigned long long>(frames_), i / 4 % VDP::Width, i / 4 / VDP::Width,
                             i % 4, result[i], rgba[i]);
            }
            break;
        }
        SDL_UnmapGPUTransferBuffer(device_, download_);
        return true;
    }

    SDL_Texture *VDPGPU::present(const Core::VideoRaster &raster, GPUDisplay display)
    {
        if (!ready_ || !renderer_)
            return nullptr;
        if (dispatch(raster, nullptr, display))
            return targetFor(raster, display).view;
        ready_ = false;
        std::fprintf(stderr, "VDPGPU: %s. Using CPU.\n", SDL_GetError());
        return nullptr;
    }

}