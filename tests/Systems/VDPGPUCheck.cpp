#include "Systems/VDPGPU.h"
#include "Window/VideoEffects.h"
#include "Core/Systems/SG1000/SG1000.h"
#include <SDL3/SDL.h>
#include "Core/Systems/MasterSystem/MasterSystem.h"
#include "Core/Systems/GameGear/GameGear.h"
#include <chrono>
#include <filesystem>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <type_traits>

namespace
{
    using namespace R2SEGA8;

    bool displayEffects(Systems::VDPGPU &gpu, const Core::VideoRaster &raster, Core::VideoFrame source,
                        bool dithering = false, bool transparency = false)
    {
        std::vector<std::uint8_t> darkened, expected(Core::VideoRaster::FrameBytes);
        for (bool crop : {false, true})
            for (unsigned level : {0u, 5u, 10u, 15u, 20u, 25u})
            {
                const unsigned left = crop ? 8 : 0;
                const unsigned width = source.width - left;
                if (level)
                    Window::applyScanlines(source.rgba, source.pitch, width, source.height, left, level, darkened);
                for (unsigned y = 0; y < source.height; ++y)
                {
                    const auto *row = level ? darkened.data() + y * width * 4 : source.rgba + y * source.pitch + left * 4;
                    std::memcpy(expected.data() + y * Core::VideoRaster::Width * 4, row, width * 4);
                }
                if (!gpu.verify(raster, expected.data(), {crop, level, dithering, transparency}) || gpu.mismatches())
                    return false;
            }
        return true;
    }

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
        return gpu.frames() == 16 && !gpu.mismatches() && displayEffects(gpu, *direct->completedRaster(), vdp->frame());
    }

    bool mode4Scenes(Systems::VDPGPU &gpu)
    {
        using VDP = Core::SegaVDP;
        auto initial = std::make_unique<VDP::Snapshot>();
        auto cpu = std::make_unique<VDP>();
        auto direct = std::make_unique<VDP>();
        direct->deferComposition(true);
        auto &chip = initial->chip;
        for (unsigned i = 0; i < chip.vram.size(); ++i)
            chip.vram[i] = static_cast<std::uint8_t>(i * 73 + i / 23);
        for (unsigned i = 0; i < chip.cram.size(); ++i)
            chip.cram[i] = (i * 13) & 63;
        // Sprites sobrepostos atravessam a borda esquerda e a fronteira de 32 pixels.
        for (unsigned i = 0; i < 64; ++i)
        {
            chip.vram[0x3f00 + i] = 15;
            chip.vram[0x3f80 + 2 * i] = static_cast<std::uint8_t>(i * 5);
        }
        for (unsigned fine = 0; fine < 8; ++fine)
        {
            chip.registers = {0xac, 0x43, 15, 255, 7, 0x7f, 7, 1, std::uint8_t(fine), 19};
            for (auto *vdp : {cpu.get(), direct.get()})
            {
                vdp->restore(*initial);
                constexpr unsigned mid = (VDP::DotsPerLine * 19 + 103) * 2;
                vdp->runMasterTicks(mid);
                vdp->writeControl(17);
                vdp->writeControl(0xc0);
                vdp->writeData(63);
                vdp->runMasterTicks(VDP::MasterTicksPerFrame - mid);
            }
            const auto *raster = direct->completedRaster();
            if (!raster || !(raster->words[0] & (1u << 30)) ||
                direct->state().status != cpu->state().status ||
                std::memcmp(direct->frame().rgba, cpu->frame().rgba, VDP::FrameBytes) ||
                !gpu.verify(*raster, cpu->frame().rgba) || gpu.mismatches())
                return false;
        }
        if (!displayEffects(gpu, *direct->completedRaster(), cpu->frame()))
            return false;
        for (auto *vdp : {cpu.get(), direct.get()})
        {
            vdp->setVideoFilters(true, true);
            vdp->runMasterTicks(VDP::MasterTicksPerFrame);
        }
        if (!displayEffects(gpu, *direct->completedRaster(), cpu->frame(), true, true))
            return false;
        std::puts("Mode 4: GPU frames and filters match");
        return true;
    }

    bool filterScenes(Systems::VDPGPU &gpu)
    {
        using VDP = Core::SegaVDP;
        auto initial = std::make_unique<VDP::Snapshot>();
        auto expected = std::make_unique<VDP::Snapshot>();
        auto actual = std::make_unique<VDP::Snapshot>();
        auto &chip = initial->chip;
        chip.registers = {4, 0x40, 15, 255, 7, 0x7f, 0, 0, 0, 0};
        chip.cram[0] = 3;
        chip.cram[1] = 48;
        chip.cram[17] = 12;
        initial->gameGearCram[0] = initial->gameGearCram[3] = 15;
        initial->gameGearCram[34] = 240;
        // A sprite mesh and a solid sprite behind a priority checkerboard.
        chip.vram[0x3f00] = chip.vram[0x3f01] = 39;
        chip.vram[0x3f02] = 0xd0;
        chip.vram[0x3f80] = 96;
        chip.vram[0x3f81] = 1;
        chip.vram[0x3f82] = 104;
        chip.vram[0x3f83] = 2;
        chip.vram[0x3800 + 5 * 64 + 13 * 2 + 1] = 0x10;
        for (auto model : {VDP::Model::MasterSystem, VDP::Model::GameGear})
        {
            auto cpu = std::make_unique<VDP>(model);
            auto direct = std::make_unique<VDP>(model);
            direct->deferComposition(true);
            for (unsigned pattern : {0xaau, 0xccu})
            {
                for (unsigned row = 0; row < 8; ++row)
                {
                    chip.vram[row * 4] = chip.vram[32 + row * 4] = std::uint8_t(row & 1 ? ~pattern : pattern);
                    chip.vram[64 + row * 4] = 255;
                }
                for (unsigned flags = 1; flags <= 3; ++flags)
                {
                    const bool smooth = flags & 1, transparent = flags & 2;
                    for (auto *vdp : {cpu.get(), direct.get()})
                    {
                        vdp->setVideoFilters(smooth, transparent);
                        vdp->restore(*initial);
                        vdp->runMasterTicks(VDP::MasterTicksPerFrame);
                    }
                    cpu->snapshot(*expected, true);
                    direct->snapshot(*actual, true);
                    const auto *raster = direct->completedRaster();
                    if (!raster || expected->images != actual->images ||
                        !displayEffects(gpu, *raster, cpu->frame(), smooth, transparent))
                        return false;
                }
            }
        }
        std::puts("Mode 4 meshes: GPU filters and rewind match");
        return true;
    }

    bool gameGearScenes(Systems::VDPGPU &gpu)
    {
        using VDP = Core::SegaVDP;
        auto initial = std::make_unique<VDP::Snapshot>();
        auto cpu = std::make_unique<VDP>(VDP::Model::GameGear);
        auto direct = std::make_unique<VDP>(VDP::Model::GameGear);
        direct->deferComposition(true);
        for (unsigned i = 0; i < initial->chip.vram.size(); ++i)
            initial->chip.vram[i] = static_cast<std::uint8_t>(i * 11 + i / 37);
        for (unsigned i = 0; i < 32; ++i)
        {
            initial->gameGearCram[2 * i] = static_cast<std::uint8_t>(i * 29);
            initial->gameGearCram[2 * i + 1] = (i * 7) & 15;
        }
        for (std::uint8_t mode : {0x40, 0x50})
        {
            initial->chip.registers = {0x86, mode, 14, 255, 7, 126, 0, 0, 5, 23};
            for (auto *vdp : {cpu.get(), direct.get()})
            {
                vdp->restore(*initial);
                constexpr unsigned mid = (VDP::DotsPerLine * 80 + 92) * 2;
                vdp->runMasterTicks(mid);
                vdp->writeControl(0);
                vdp->writeControl(0xc0);
                vdp->writeData(0xb7);
                vdp->runMasterTicks(10);
                vdp->writeData(0x0d);
                vdp->runMasterTicks(VDP::MasterTicksPerFrame - mid - 10);
            }
            const auto *raster = direct->completedRaster();
            if (!raster || !raster->lcd() || !gpu.verify(*raster, cpu->frame().rgba) || gpu.mismatches())
                return false;
            if (!displayEffects(gpu, *raster, cpu->frame()))
                return false;
            auto expected = std::make_unique<VDP::Snapshot>();
            auto actual = std::make_unique<VDP::Snapshot>();
            for (unsigned ticks : {0u, 89123u})
            {
                cpu->runMasterTicks(ticks);
                direct->runMasterTicks(ticks);
                cpu->snapshot(*expected);
                direct->snapshot(*actual);
                if (expected->images != actual->images || expected->chip.status != actual->chip.status)
                    return false;
            }
        }
        std::puts("Game Gear: 192/224 lines, GPU and snapshots match");
        return true;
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
        const auto bytesBefore = gpu.uploadedBytes();
        Clock::duration submitted{};
        const auto start = Clock::now();
        for (int frame = 0; frame < 300; ++frame)
        {
            board->runCycles(board->cyclesPerFrame());
            const auto *raster = board->vdp().completedRaster();
            const auto submitting = Clock::now();
            if (!raster || !gpu.submit(*raster))
                return 1;
            submitted += Clock::now() - submitting;
        }
        const auto waiting = Clock::now();
        if (!gpu.waitIdle())
            return 1;
        const auto end = Clock::now();
        const auto direct = end - start;
        std::printf("Upload %.0f bytes/frame, emulation %.1f us/frame, CPU submission %.1f us/frame, final wait %.1f us\n",
                    (gpu.uploadedBytes() - bytesBefore) / 300.0,
                    std::chrono::duration<double, std::micro>(waiting - start - submitted).count() / 300,
                    std::chrono::duration<double, std::micro>(submitted).count() / 300,
                    std::chrono::duration<double, std::micro>(end - waiting).count());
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
            {
                std::fprintf(stderr, "Frame %d: %s\n", frame, raster ? SDL_GetError() : "missing raster");
                return 1;
            }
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
            const auto actual = board->videoFrame(), expected = reference->videoFrame();
            if (actual.width != expected.width || actual.height != expected.height)
                return false;
            for (unsigned y = 0; y < actual.height; ++y)
                if (std::memcmp(actual.rgba + y * actual.pitch, expected.rgba + y * expected.pitch, actual.width * 4))
                    return false;
            return true;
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
        if constexpr (!std::is_same_v<Board, Core::SG1000>)
        {
            board->setVideoFilters(true, true);
            reference->setVideoFilters(true, true);
            for (int frame = 0; frame < 16; ++frame)
            {
                board->runCycles(board->cyclesPerFrame());
                reference->runCycles(reference->cyclesPerFrame());
                const auto *raster = board->completedRaster();
                if (!raster || !gpu.verify(*raster, reference->videoFrame().rgba, {false, 0, true, true}) ||
                    gpu.mismatches() || !equal())
                    return 1;
            }
        }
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
    if (!scenes(*gpu) || !mode4Scenes(*gpu) || !gameGearScenes(*gpu) || !filterScenes(*gpu))
        return 1;
    for (int i = 1; i < argc; ++i)
    {
        std::ifstream input(argv[i], std::ios::binary);
        if (!input)
            return 1;
        std::vector<std::uint8_t> rom((std::istreambuf_iterator<char>(input)), {});
        const auto extension = std::filesystem::path(argv[i]).extension();
        const int result = extension == ".gg" || extension == ".GG"
                               ? checkRom<Core::GameGear>(*gpu, argv[i], std::move(rom))
                           : extension == ".sms" || extension == ".SMS"
                               ? checkRom<Core::MasterSystem>(*gpu, argv[i], std::move(rom))
                               : checkRom<Core::SG1000>(*gpu, argv[i], std::move(rom));
        if (result)
            return result;
    }
    gpu.reset();
    SDL_Quit();
}