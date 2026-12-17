#include "Common/Hash.h"
#include "Core/State/StateArchive.h"
#include "Core/Systems/GameGear/GameGear.h"
#include "Core/Systems/MasterSystem/MasterSystem.h"
#include "Core/Systems/SG1000/SG1000.h"
#include <algorithm>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace
{
    using namespace R2SEGA8::Core;
    template <class System>
    void verify(const char *name)
    {
        constexpr bool sg = std::is_same_v<System, SG1000>;
        constexpr bool gg = std::is_same_v<System, GameGear>;
        const auto make = [name]
        {
            return std::make_unique<System>(Cartridge(name, std::vector<std::uint8_t>(32768), name));
        };
        auto source = make(), target = make(), control = make();
        source->runCycles(1043);
        for (auto *board : {target.get(), control.get()})
            board->runCycles(315);
        for (bool corruptVideo : {true, false})
        {
            auto bad = source->saveState();
            auto cpu = source->cpu().snapshot();
            auto audio = source->psg().snapshot();
            using Video = std::conditional_t<sg, TMS9918::State, SegaVDP::Snapshot>;
            auto video = std::make_unique<Video>();
            if constexpr (sg)
                *video = source->vdp().state();
            else
                source->vdp().snapshot(*video);
            if (!corruptVideo)
                audio.sampleRate = 0;
            else if constexpr (sg)
                video->dot = TMS9918::DotsPerLine;
            else
                video->chip.dot = SegaVDP::DotsPerLine;

            // Reconstruir só os componentes. Manter cabeçalho, RAM e controles.
            std::vector<std::uint8_t> components;
            StateArchive ar(components);
            cpu.stateArchive(ar);
            if constexpr (gg)
            {
                video->stateArchiveGameGear(ar);
                audio.stateArchiveGameGear(ar);
            }
            else
            {
                video->stateArchive(ar);
                audio.stateArchive(ar);
            }
            constexpr unsigned header = sg ? 28 : gg ? 25
                                                     : 26;
            std::copy(components.begin(), components.end(), bad.begin() + header);
            const auto checksum = R2SEGA8::Common::fnv1a64(bad.data(), bad.size() - 8);
            for (unsigned i = 0; i < 8; ++i)
                bad[bad.size() - 8 + i] = static_cast<std::uint8_t>(checksum >> (8 * i));
            const auto before = target->saveState();
            bool rejected = false;
            try
            {
                target->loadState(bad);
            }
            catch (const std::invalid_argument &e)
            {
                const char *component = corruptVideo ? (sg ? "TMS9918" : "VDP") : "SN76489";
                rejected = std::string(e.what()).find(component) != std::string::npos;
            }
            if (!rejected || target->saveState() != before)
                throw std::runtime_error(std::string(name) + " failed atomic rejection");
            target->runCycles(4096);
            control->runCycles(4096);
            std::vector<float> a, b;
            target->takeAudio(a);
            control->takeAudio(b);
            if (a.empty() || a != b || target->saveState() != control->saveState())
                throw std::runtime_error(std::string(name) + " diverged after rejection");
        }
    }
}

int main()
{
    try
    {
        verify<R2SEGA8::Core::MasterSystem>("test.sms");
        verify<R2SEGA8::Core::GameGear>("test.gg");
        verify<R2SEGA8::Core::SG1000>("test.sg");
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}