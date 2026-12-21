#include "VDPGPU.h"
#include <cstdio>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#include <d3dcompiler.h>
#endif

namespace R2SEGA8::Systems
{
    using VDP = Core::TMS9918;
    static_assert(VDP::Width == 256 && VDP::Height == 192 && VDP::Raster::SpriteStride == 65);

    VDPGPU::~VDPGPU()
    {
        if (!device_)
            return;
        if (view_) SDL_DestroyTexture(view_);
        if (upload_) SDL_ReleaseGPUTransferBuffer(device_, upload_);
        if (download_) SDL_ReleaseGPUTransferBuffer(device_, download_);
        if (input_) SDL_ReleaseGPUBuffer(device_, input_);
        if (output_) SDL_ReleaseGPUTexture(device_, output_);
        if (pipeline_) SDL_ReleaseGPUComputePipeline(device_, pipeline_);
        if (ownsDevice_) SDL_DestroyGPUDevice(device_);
    }

    bool VDPGPU::initialize(SDL_Renderer *renderer)
    {
        if (attempted_)
            return ready_;
        attempted_ = true;
#ifdef _WIN32
        static constexpr char shader[] =
#include "TMS9918Shader.inc"
        ;
        ID3DBlob *code = nullptr, *errors = nullptr;
        const auto hr = D3DCompile(shader, sizeof(shader) - 1, "tms9918.hlsl", nullptr, nullptr,
                                   "main", "cs_5_1", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
        if (errors)
        {
            std::fprintf(stderr, "VDPGPU: %s\n", static_cast<char *>(errors->GetBufferPointer()));
            errors->Release();
        }
        if (FAILED(hr))
            return SDL_SetError("Unable to compile TMS9918 compute shader");
        ownsDevice_ = !renderer;
        device_ = renderer ? SDL_GetGPURendererDevice(renderer)
                           : SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXBC, false, "direct3d12");
        if (!device_)
        {
            code->Release();
            return false;
        }
        SDL_GPUComputePipelineCreateInfo info{};
        info.code = static_cast<const Uint8 *>(code->GetBufferPointer());
        info.code_size = code->GetBufferSize();
        info.entrypoint = "main";
        info.format = SDL_GPU_SHADERFORMAT_DXBC;
        info.num_readonly_storage_buffers = info.num_readwrite_storage_textures = 1;
        info.threadcount_x = info.threadcount_y = 16;
        info.threadcount_z = 1;
        pipeline_ = SDL_CreateGPUComputePipeline(device_, &info);
        code->Release();
        if (!pipeline_)
            return false;
        const SDL_GPUBufferCreateInfo in{SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ, sizeof(VDP::Raster::words), 0};
        SDL_GPUTextureCreateInfo out{};
        out.type = SDL_GPU_TEXTURETYPE_2D;
        out.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        out.usage = SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        out.width = VDP::Width;
        out.height = VDP::Height;
        out.layer_count_or_depth = out.num_levels = 1;
        const SDL_GPUTransferBufferCreateInfo up{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, in.size, 0};
        const SDL_GPUTransferBufferCreateInfo down{SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, VDP::FrameBytes, 0};
        input_ = SDL_CreateGPUBuffer(device_, &in);
        output_ = SDL_CreateGPUTexture(device_, &out);
        upload_ = SDL_CreateGPUTransferBuffer(device_, &up);
        if (!input_ || !output_ || !upload_)
            return false;
        if (renderer)
        {
            const auto props = SDL_CreateProperties();
            if (!props)
                return false;
            if (SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32) &&
                SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, VDP::Width) &&
                SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, VDP::Height) &&
                SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, output_))
                view_ = SDL_CreateTextureWithProperties(renderer, props);
            SDL_DestroyProperties(props);
            ready_ = view_ != nullptr;
        }
        else
        {
            download_ = SDL_CreateGPUTransferBuffer(device_, &down);
            ready_ = download_ != nullptr;
        }
        if (ready_)
            std::printf("VDPGPU: TMS9918 on %s, 256x192, %s\n", SDL_GetGPUDeviceDriver(device_),
                        renderer ? "direct texture" : "CPU comparison enabled");
        return ready_;
#else
        return SDL_SetError("VDPGPU prototype requires DXBC and D3D12");
#endif
    }

    bool VDPGPU::dispatch(const Core::TMS9918::Raster &raster, const std::uint8_t *rgba)
    {
        auto *mapped = SDL_MapGPUTransferBuffer(device_, upload_, true);
        if (!mapped)
            return false;
        std::memcpy(mapped, raster.words.data(), sizeof(VDP::Raster::words));
        SDL_UnmapGPUTransferBuffer(device_, upload_);
        auto *cmd = SDL_AcquireGPUCommandBuffer(device_);
        if (!cmd)
            return false;
        const SDL_GPUTransferBufferLocation src{upload_, 0};
        const SDL_GPUBufferRegion in{input_, 0, sizeof(VDP::Raster::words)};
        auto *copy = SDL_BeginGPUCopyPass(cmd);
        SDL_UploadToGPUBuffer(copy, &src, &in, true);
        SDL_EndGPUCopyPass(copy);

        SDL_GPUStorageTextureReadWriteBinding binding{};
        binding.texture = output_;
        auto *pass = SDL_BeginGPUComputePass(cmd, &binding, 1, nullptr, 0);
        SDL_BindGPUComputePipeline(pass, pipeline_);
        SDL_BindGPUComputeStorageBuffers(pass, 0, &input_, 1);
        SDL_DispatchGPUCompute(pass, VDP::Width / 16, VDP::Height / 16, 1);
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
        const SDL_GPUTextureRegion out{output_, 0, 0, 0, 0, 0, VDP::Width, VDP::Height, 1};
        const SDL_GPUTextureTransferInfo dst{download_, 0, VDP::Width, VDP::Height};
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
        if (std::memcmp(result, rgba, VDP::FrameBytes) != 0)
        {
            if (++mismatches_ == 1)
            {
                unsigned i = 0;
                while (result[i] == rgba[i])
                    ++i;
                std::fprintf(stderr, "VDPGPU: frame %llu, x=%u y=%u channel=%u GPU=%u CPU=%u\n",
                             static_cast<unsigned long long>(frames_), i / 4 % VDP::Width, i / 4 / VDP::Width,
                             i % 4, result[i], rgba[i]);
            }
        }
        SDL_UnmapGPUTransferBuffer(device_, download_);
        return true;
    }

    SDL_Texture *VDPGPU::present(const Core::TMS9918::Raster &raster)
    {
        if (!ready_ || !view_)
            return nullptr;
        if (submit(raster))
            return view_;
        ready_ = false;
        std::fprintf(stderr, "VDPGPU: %s. Using CPU.\n", SDL_GetError());
        return nullptr;
    }

}
