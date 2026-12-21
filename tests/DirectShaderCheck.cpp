#include "Window/NtscShaderPipeline.h"
#include "Systems/VDPGPU.h"
#include "Core/VDP/SegaVDP/SegaVDP.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

using namespace R2SEGA8;

static void check(bool ok)
{
    if (!ok)
        throw std::runtime_error(SDL_GetError());
}

static bool compare(SDL_Renderer *renderer, Systems::VDPGPU &gpu, const char *preset, bool lcd)
{
    Window::NtscShaderPipeline reference, direct;
    std::string error;
    if (!reference.initialize(preset, error) || !direct.initialize(preset, error, renderer))
        throw std::runtime_error(error);

    using VDP = Core::SegaVDP;
    auto initial = std::make_unique<VDP::Snapshot>();
    auto vdp = std::make_unique<VDP>(lcd ? VDP::Model::GameGear : VDP::Model::MasterSystem);
    auto &chip = initial->chip;
    chip.registers = {4, 0x40, 15, 255, 7, 0x7f, 0, 0, 0, 0};
    for (unsigned i = 0; i < chip.vram.size(); ++i)
        chip.vram[i] = static_cast<uint8_t>(i * 73 + i / 23);
    for (unsigned i = 0; i < 32; ++i)
    {
        chip.cram[i] = (i * 13) & 63;
        initial->gameGearCram[2 * i] = uint8_t(i * 29);
        initial->gameGearCram[2 * i + 1] = (i * 7) & 15;
    }
    vdp->deferComposition(true);
    vdp->restore(*initial);
    vdp->runMasterTicks(VDP::MasterTicksPerFrame);
    const auto frame = vdp->frame();
    unsigned errors = 0, worst = 0;
    bool ok = true;
    const bool scaleFX = std::string(preset).find("scalefx") != std::string::npos;
    const bool crt = std::string(preset).find("crt/") != std::string::npos;
    for (int n = 0; n < 3; ++n)
    {
        const int crop = n == 2 ? 8 : 0;
        auto *input = gpu.present(*vdp->completedRaster(), {crop != 0});
        check(input != nullptr);
        const int w = input->w, h = input->h;
        std::vector<uint32_t> argb(w * h), expected;
        check(SDL_ConvertPixels(w, h, SDL_PIXELFORMAT_RGBA32, frame.rgba + crop * 4, frame.pitch,
                                SDL_PIXELFORMAT_ARGB8888, argb.data(), w * 4));
        Window::ShaderPassSize size{n == 2 ? 421 : 512, n == 2 ? 317 : 384};
        if (!reference.render(argb.data(), w, {w, h}, size, expected, error))
            throw std::runtime_error(error);
        auto *output = direct.renderDirect(input, size, error);
        if (!output)
            throw std::runtime_error(error);
        auto *target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, size.width, size.height);
        check(target && SDL_SetRenderTarget(renderer, target) && SDL_RenderTexture(renderer, output, nullptr, nullptr));
        auto *surface = SDL_RenderReadPixels(renderer, nullptr);
        std::vector<uint32_t> actual(expected.size());
        check(surface && SDL_ConvertPixels(size.width, size.height, surface->format, surface->pixels, surface->pitch,
                                           SDL_PIXELFORMAT_ARGB8888, actual.data(), size.width * 4));
        SDL_DestroySurface(surface);
        check(SDL_SetRenderTarget(renderer, nullptr));
        SDL_DestroyTexture(target);
        unsigned large = 0, central = 0;
        for (size_t i = 0; i < expected.size(); ++i)
        {
            if ((actual[i] >> 24) != 255)
                return false;
            expected[i] |= 0xff000000u;
            if (actual[i] != expected[i])
                ++errors;
            unsigned delta = 0;
            for (int shift : {0, 8, 16, 24})
                delta = std::max(delta, unsigned(std::abs(int(uint8_t(actual[i] >> shift)) - int(uint8_t(expected[i] >> shift)))));
            worst = std::max(worst, delta);
            if (delta > 1)
            {
                ++large;
                if ((size.width % 2 && i % size.width == size.width / 2u) ||
                    (size.height % 2 && i / size.width == size.height / 2u))
                    ++central;
            }
        }
        // Odd viewport centers land exactly between input texels. Point sampling
        // can choose either neighbor. ScaleFX also branches on floating-point distances.
        if (crt ? large != 0 : (large - central) > (scaleFX ? actual.size() / 1000 : 0))
            ok = false;
        if (large)
            std::printf("frame %d >1: %u, central: %u\n", n, large, central);
    }
    std::printf("%s %s: %u differing pixels, max delta %u\n", preset, lcd ? "GG" : "SMS", errors, worst);
    return ok;
}

int main()
{
    try
    {
        check(SDL_Init(SDL_INIT_VIDEO));
        auto *window = SDL_CreateWindow("Direct shader check", 512, 384, SDL_WINDOW_HIDDEN);
        auto props = SDL_CreateProperties();
        SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER, window);
        SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING, SDL_GPU_RENDERER);
        SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "direct3d12");
        auto *renderer = SDL_CreateRendererWithProperties(props);
        SDL_DestroyProperties(props);
        check(renderer != nullptr);
        bool ok = true;
        {
            Systems::VDPGPU gpu;
            check(gpu.initialize(renderer));
            for (bool lcd : {false, true})
                for (auto *path : {"shaders/hqx/hq2x-visual.cgp", "shaders/scalefx/scalefx-visual.cgp",
                                   "shaders/crt/crt-hyllian-3d-nes.cgp", "shaders/crt/crt-lottes.cgp",
                                   lcd ? "shaders/ntsc/ntsc-160px-gauss-scanline.cgp" : "shaders/ntsc/ntsc-256px-gauss-scanline.cgp"})
                    ok &= compare(renderer, gpu, path, lcd);
        }
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return ok ? 0 : 1;
    }
    catch (const std::exception &e)
    {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}