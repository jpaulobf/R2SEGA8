#include "Common/Hash.h"
#include "Core/CPU/Z80/Z80.h"
#include "Core/State/StateArchive.h"
#include <initializer_list>
#include "Core/Audio/SN76489/SN76489.h"
#include "Core/Systems/GameGear/GameGear.h"
#include "Core/Systems/MasterSystem/MasterSystem.h"
#include "Core/Systems/SG1000/SG1000.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <memory>
#include <string_view>
#include <type_traits>
#include <vector>

namespace
{
    using namespace R2SEGA8::Core;

    // Mesma cena Mode 4 nas portas da placa e no VDP isolado.
    template <class Output>
    void setup(Output output)
    {
        auto reg = [&](unsigned index, unsigned value)
        {
            output(0xbf, value);
            output(0xbf, 0x80 | index);
        };
        std::uint32_t seed = 32;
        auto fill = [&](unsigned code, unsigned size)
        {
            output(0xbf, 0);
            output(0xbf, code);
            for (unsigned i = 0; i < size; ++i)
            {
                seed = 1664525u * seed + 1013904223u;
                output(0xbe, seed >> 24);
            }
        };
        fill(0x40, 0x4000);
        fill(0xc0, 64);
        reg(0, 4);
        reg(1, 0x40);
        reg(2, 15);
        reg(3, 255);
        reg(4, 7);
        reg(5, 126);
        reg(8, 5);
        reg(9, 42);
    }

    template <class Run>
    void measure(const char *label, Run frame)
    {
        using Clock = std::chrono::steady_clock;
        constexpr unsigned frames = 30;
        std::array<double, 9> times{};
        for (unsigned i = 0; i < frames; ++i)
            frame();
        for (auto &time : times)
        {
            const auto start = Clock::now();
            for (unsigned i = 0; i < frames; ++i)
                frame();
            time = std::chrono::duration<double, std::milli>(Clock::now() - start).count() / frames;
        }
        std::sort(times.begin(), times.end());
        std::cout << label << "  " << times[times.size() / 2] << " ms/frame";
    }

    void benchmarkSegaVDP(const char *name, SegaVDP::Model model)
    {
        std::cout << name << '\n';
        auto vdp = std::make_unique<SegaVDP>(model);
        setup([&](unsigned port, std::uint8_t value)
              { port == 0xbf ? vdp->writeControl(value) : vdp->writeData(value); });
        measure("VDP ", [&]
                {
                    for (unsigned i = 0; i < SegaVDP::MasterTicksPerFrame / 3; ++i)
                        vdp->runMasterTicks(3); });
        auto video = std::make_unique<SegaVDP::Snapshot>();
        vdp->snapshot(*video);
        std::cout << "  rgba=" << std::hex
                  << R2SEGA8::Common::fnv1a64(video->images[video->chip.drawingImage ^ 1].data(), SegaVDP::FrameBytes)
                  << std::dec << '\n';
    }

    // Graphics II com tabela de nomes em 1800h, SAT em 1B00h e cores em 2000h.
    template <class Output, class Advance>
    void setupSG(Output output, Advance advance)
    {
        output(0xbf, 0);
        output(0xbf, 0x40);
        std::uint32_t seed = 32;
        for (unsigned i = 0; i < 0x4000; ++i)
        {
            seed = 1664525u * seed + 1013904223u;
            const bool spriteY = i >= 0x1b00 && i < 0x1b80 && i % 4 == 0;
            output(0xbe, spriteY ? (i - 0x1b00) / 4 * 6 : seed >> 24);
            advance(); // A escrita só termina quando o VDP concede um slot de VRAM.
        }
        constexpr std::uint8_t registers[] = {2, 0x43, 6, 0xff, 3, 0x36, 3, 0xf1};
        for (unsigned i = 0; i < 8; ++i)
        {
            output(0xbf, registers[i]);
            output(0xbf, 0x80 | i);
        }
    }

    void benchmarkTMS()
    {
        std::cout << "benchmark.sg\n";
        auto vdp = std::make_unique<TMS9918>();
        setupSG([&](unsigned port, std::uint8_t value)
                { port == 0xbf ? vdp->writeControl(value) : vdp->writeData(value); },
                [&]
                { vdp->runMasterTicks(48); });
        measure("VDP ", [&]
                {
                    for (unsigned i = 0; i < TMS9918::MasterTicksPerFrame / 3; ++i)
                        vdp->runMasterTicks(3); });
        std::cout << "  rgba=" << std::hex
                  << R2SEGA8::Common::fnv1a64(vdp->frame().rgba, TMS9918::FrameBytes) << std::dec << '\n';
    }

    struct BenchmarkBus final : Z80Bus
    {
        std::array<std::uint8_t, 65536> memory{};
        std::uint8_t readMemory(std::uint16_t address) const override { return memory[address]; }
        void writeMemory(std::uint16_t address, std::uint8_t value) override { memory[address] = value; }
        std::uint8_t input(std::uint16_t) override { return 0xff; }
        void output(std::uint16_t, std::uint8_t) override {}
    };

    void benchmarkZ80(const char *label, std::initializer_list<std::uint8_t> program)
    {
        BenchmarkBus bus;
        std::copy(program.begin(), program.end(), bus.memory.begin());
        Z80 cpu(bus);
        measure(label, [&]
                { cpu.runCycles(SegaVDP::MasterTicksPerFrame / 3); });
        auto snapshot = cpu.snapshot();
        std::vector<std::uint8_t> bytes;
        StateArchive archive(bytes);
        snapshot.stateArchive(archive);
        archive(bus.memory);
        std::cout << "  state=" << std::hex << R2SEGA8::Common::fnv1a64(bytes) << std::dec << '\n';
    }

    void benchmarkPSG(const char *label, SN76489::Variant variant, bool stereo)
    {
        SN76489 chip(SN76489::DefaultClock, SN76489::DefaultSampleRate, variant, false, stereo);
        // Três tons, ruído branco ligado ao terceiro tom e panorâmica no Game Gear.
        for (auto value : {0x8e, 0x0f, 0x93, 0xaa, 0x0a, 0xb5, 0xc3, 0x05, 0xd7, 0xe7, 0xf4})
            chip.write(static_cast<std::uint8_t>(value));
        if (stereo)
            chip.setStereoRouting(0xbd);
        std::vector<float> audio;
        measure(label, [&]
                {
                    for (unsigned i = 0; i < SegaVDP::MasterTicksPerFrame / 3; ++i)
                        chip.tick();
                    chip.takeSamples(audio); });
        std::cout << "  pcm=" << std::hex
                  << R2SEGA8::Common::fnv1a64(reinterpret_cast<const std::uint8_t *>(audio.data()),
                                              audio.size() * sizeof(float))
                  << std::dec << '\n';
    }

    template <class System>
    void benchmarkCore(const char *name, unsigned percent = 100)
    {
        // INC A / LD (C000h),A / OUT (7Fh),A / JR para o início.
        std::vector<std::uint8_t> rom{0x3c, 0x32, 0, 0xc0, 0xd3, 0x7f, 0x18, 0xf8};
        rom.resize(0x8000);
        auto board = std::make_unique<System>(Cartridge(name, std::move(rom), name));
        auto output = [&](unsigned port, std::uint8_t value)
        { board->output(port, value); };
        if constexpr (std::is_same_v<System, SG1000>)
            setupSG(output, [&]
                    { board->runCycles(16); });
        else
            setup(output);
        board->setCPUOverclock(percent != 100, percent / 100.0f);
        std::vector<float> audio;
        measure("Core", [&]
                {
                    board->runCycles(board->cyclesPerFrame());
                    board->takeAudio(audio); });
        std::cout << "  state=" << std::hex << R2SEGA8::Common::fnv1a64(board->saveState())
                  << "  pcm=" << R2SEGA8::Common::fnv1a64(reinterpret_cast<const std::uint8_t *>(audio.data()), audio.size() * sizeof(float))
                  << std::dec << '\n';
    }
}

int main(int argc, char **argv)
{
    std::cout << std::fixed << std::setprecision(4);
    if (argc == 2 && std::string_view(argv[1]) == "--clocks")
    {
        for (unsigned percent : {100u, 137u, 200u})
        {
            std::cout << "Z80 " << percent << "%\n";
            std::cout << "SMS ";
            benchmarkCore<MasterSystem>("benchmark.sms", percent);
            std::cout << "GG  ";
            benchmarkCore<GameGear>("benchmark.gg", percent);
            std::cout << "SG  ";
            benchmarkCore<SG1000>("benchmark.sg", percent);
        }
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--psg")
    {
        benchmarkPSG("SMS", SN76489::Variant::Sega, false);
        benchmarkPSG("GG ", SN76489::Variant::Sega, true);
        benchmarkPSG("SG ", SN76489::Variant::TI, false);
        return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--z80")
    {
        // INC B / LD A,B / ADD A,C / XOR B / JR para o início.
        benchmarkZ80("Registers", {0x04, 0x78, 0x81, 0xa8, 0x18, 0xfa});
        // INC A / LD (C000h),A / OUT (7Fh),A / JR para o início.
        benchmarkZ80("Memory/IO", {0x3c, 0x32, 0, 0xc0, 0xd3, 0x7f, 0x18, 0xf8});
        // LD IX,C000h / INC (IX+1) / BIT 0,(IX+1) / JR para INC.
        benchmarkZ80("Indexed  ", {0xdd, 0x21, 0, 0xc0, 0xdd, 0x34, 1, 0xdd, 0xcb, 1, 0x46, 0x18, 0xf7});
        benchmarkZ80("HALT     ", {0x76});
        return 0;
    }
    if (argc != 1)
    {
        std::cerr << "Usage: core_benchmark [--clocks|--psg|--z80]\n";
        return 1;
    }
    benchmarkSegaVDP("benchmark.sms", SegaVDP::Model::MasterSystem);
    benchmarkCore<MasterSystem>("benchmark.sms");
    benchmarkSegaVDP("benchmark.gg", SegaVDP::Model::GameGear);
    benchmarkCore<GameGear>("benchmark.gg");
    benchmarkTMS();
    benchmarkCore<SG1000>("benchmark.sg");
}