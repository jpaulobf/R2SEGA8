#include "Systems/VDPGPU.h"
#include "Core/Systems/SG1000/SG1000.h"
#include <SDL3/SDL.h>
#include "Core/Systems/MasterSystem/MasterSystem.h"
#include <chrono>
#include <filesystem>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>

namespace
{
    using namespace R2SEGA8;

    bool scenes(Systems::VDPGPU &gpu)
    {
        using VDP = Core::TMS9918;
        auto vdp = std::make_unique<VDP>();
        auto state = std::make_unique<VDP::State>(vdp->state());
        auto direct = std::make_unique<VDP>();
        direct->deferComposition(true);
        const auto verify = [&]()
        {
            const auto *raster = direct->completedRaster();
            return raster && direct->state().status == vdp->state().status &&
                   !std::memcmp(direct->frame().rgba, vdp->frame().rgba, VDP::FrameBytes) &&
                   gpu.verify(*raster, vdp->frame().rgba);
        };
        for (unsigned i = 0; i < state->vram.size(); ++i)
            state->vram[i] = static_cast<std::uint8_t>(i * 73 + (i >> 4));
        for (unsigned i = 0; i < 32; ++i)
        {
            auto *sprite = state->vram.data() + 0x3f80 + 4 * i;
            sprite[0] = 60;
            sprite[1] = static_cast<std::uint8_t>(i * 7);
            sprite[2] = static_cast<std::uint8_t>(i * 4);
            sprite[3] = static_cast<std::uint8_t>((i & 15) | ((i & 1) ? 128 : 0));
        }
        // Graphics I, Graphics II, texto e multicolor, com e sem limite de sprites.
        for (unsigned mode : {0u, 2u, 1u, 4u})
        {
            state->registers = {0, 0x43, 6, 0xff, 3, 0x7f, 1, 0xf3};
            state->registers[0] = mode & 2;
            state->registers[1] |= mode == 1 ? 0x10 : (mode == 4 ? 8 : 0);
            for (bool unlimited : {false, true})
            {
                for (auto *chip : {vdp.get(), direct.get()})
                {
                    chip->restore(*state);
                    chip->setSpriteUnlimited(unlimited);
                    chip->setRenderLayers(true, true);
                    chip->runMasterTicks(VDP::MasterTicksPerFrame);
                }
                if (!verify())
                    return false;
                for (auto *chip : {vdp.get(), direct.get()})
                {
                    constexpr unsigned mid = VDP::MasterTicksPerLine * 66 + 202;
                    chip->runMasterTicks(mid);
                    chip->writeControl(0x9e);
                    chip->writeControl(0x87);
                    chip->runMasterTicks(112);
                    chip->setRenderLayers(false, true);
                    chip->runMasterTicks(VDP::MasterTicksPerLine);
                    chip->setRenderLayers(true, false);
                    chip->runMasterTicks(VDP::MasterTicksPerFrame - mid - 112 - VDP::MasterTicksPerLine);
                }
                if (!verify())
                    return false;
            }
        }
        std::printf("Synthetic: %llu GPU frames, %llu mismatches\n",
                    (unsigned long long)gpu.frames(), (unsigned long long)gpu.mismatches());
        return gpu.frames() == 16 && !gpu.mismatches();
    }

    template <class Board>
    int checkRom(Systems::VDPGPU &gpu, const char *path, std::vector<std::uint8_t> rom)
    {
        auto board = std::make_unique<Board>(Core::Cartridge(path, std::move(rom), path));
        using Clock = std::chrono::steady_clock;
        const auto initial = board->saveState();
        const auto begin = Clock::now();
        for (int frame = 0; frame < 300; ++frame)
            board->runCycles(board->cyclesPerFrame());
        const auto cpu = Clock::now() - begin;
        board->loadState(initial);
        board->deferComposition(true);
        const auto start = Clock::now();
        for (int frame = 0; frame < 300; ++frame)
        {
            board->runCycles(board->cyclesPerFrame());
            const auto *raster = board->vdp().completedRaster();
            if (!raster || !gpu.submit(*raster))
                return 1;
        }
        if (!gpu.waitIdle())
            return 1;
        const auto direct = Clock::now() - start;
        std::printf("ms/frame CPU %.3f, GPU direct %.3f (no window)\n",
                    std::chrono::duration<double, std::milli>(cpu).count() / 300,
                    std::chrono::duration<double, std::milli>(direct).count() / 300);
        auto reference = std::make_unique<Board>(board->cartridge());
        reference->loadState(initial);
        board->loadState(initial);
        const auto before = gpu.frames();
        for (int frame = 0; frame < 300; ++frame)
        {
            board->runCycles(board->cyclesPerFrame());
            reference->runCycles(reference->cyclesPerFrame());
            const auto *raster = board->vdp().completedRaster();
            if (!raster || !gpu.verify(*raster, reference->videoFrame().rgba))
                return 1;
        }
        std::printf("%s: %llu GPU frames, %llu total mismatches\n", path,
                    (unsigned long long)(gpu.frames() - before), (unsigned long long)gpu.mismatches());
        if (gpu.frames() - before != 300 || gpu.mismatches())
            return 1;

        // Snapshot durante a linha ativa. O quadro parcial precisa sobreviver sem a textura.
        const auto half = board->cyclesPerFrame() / 2;
        board->runCycles(half);
        reference->runCycles(half);
        const auto partial = board->saveRewindState();
        board->loadState(partial);
        const auto equal = [&]()
        {
            return std::memcmp(board->videoFrame().rgba, reference->videoFrame().rgba,
                               Core::VideoRaster::FrameBytes) == 0;
        };
        if (!equal())
            return 1;
        board->runCycles(board->cyclesPerFrame() - half);
        reference->runCycles(reference->cyclesPerFrame() - half);
        if (!equal())
            return 1;
        board->runCycles(board->cyclesPerFrame());
        reference->runCycles(reference->cyclesPerFrame());
        if (!board->vdp().completedRaster() || !equal())
            return 1;
        // Intercale lotes de TAB e apresentação normal com a mesma entrada nas duas placas.
        for (int n = 0; n < 128; ++n)
        {
            const bool skip = n % 16 < 14;
            if (skip)
                board->skipNextRaster();
            for (auto *machine : {board.get(), reference.get()})
            {
                machine->setButtons(0, n % 32 < 5 ? Common::mask(Common::Button::A) : 0);
                machine->runCycles(machine->cyclesPerFrame());
            }
            const auto *raster = board->vdp().completedRaster();
            if (board->vdp().state().status != reference->vdp().state().status ||
                board->cpu().state().pc != reference->cpu().state().pc ||
                (!skip && (!raster || !equal() || !gpu.verify(*raster, reference->videoFrame().rgba))))
                return 1;
        }
        if (gpu.mismatches())
            return 1;
        board->deferComposition(false);
        if (!equal())
            return 1;
        return 0;
    }
}

int main(int argc, char **argv)
{
    using namespace R2SEGA8;
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        std::fprintf(stderr, "%s\n", SDL_GetError());
        return 1;
    }
    auto gpu = std::make_unique<Systems::VDPGPU>();
    if (!gpu->initialize())
    {
        std::fprintf(stderr, "%s\n", SDL_GetError());
        return 1;
    }
    if (!scenes(*gpu))
        return 1;
    for (int i = 1; i < argc; ++i)
    {
        std::ifstream input(argv[i], std::ios::binary);
        if (!input)
            return 1;
        std::vector<std::uint8_t> rom((std::istreambuf_iterator<char>(input)), {});
        const auto extension = std::filesystem::path(argv[i]).extension();
        const int result = extension == ".sms" || extension == ".SMS"
                               ? checkRom<Core::MasterSystem>(*gpu, argv[i], std::move(rom))
                               : checkRom<Core::SG1000>(*gpu, argv[i], std::move(rom));
        if (result)
            return result;
    }
    gpu.reset();
    SDL_Quit();
}
