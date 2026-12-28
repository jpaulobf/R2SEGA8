#include "../Support/CartridgeFixture.h"
#include "Common/Hash.h"
#include "Core/Systems/GameGear/GameGear.h"
#include "Core/Systems/MasterSystem/MasterSystem.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace
{
    using namespace R2SEGA8;
    void check(bool value, const char *message)
    {
        if (!value)
            throw std::runtime_error(message);
    }
    void rewriteChecksum(std::vector<std::uint8_t> &state)
    {
        const auto payload = state.size() - 8;
        const auto checksum = R2SEGA8::Common::fnv1a64(state.data(), payload);
        for (unsigned i = 0; i < 8; ++i)
            state[payload + i] = static_cast<std::uint8_t>(checksum >> (8 * i));
    }
    struct Fixture
    {
        std::filesystem::path path = std::filesystem::temp_directory_path() /
                                     ("r2sega8-gg-state-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".gg");
        Fixture()
        {
            std::ofstream file(path, std::ios::binary);
            file.put('\x76');
            for (int i = 1; i < 0x10000; ++i)
                file.put(static_cast<char>(i / 0x4000));
            file.close();
            check(bool(file), "ROM fixture failed");
        }
        ~Fixture()
        {
            std::error_code error;
            std::filesystem::remove(path, error);
        }
    };
    void testBootStack()
    {
        // Como em Ecco the Dolphin, a pilha é usada antes de LD SP.
        std::vector<std::uint8_t> rom(0xc000);
        const std::uint8_t program[] = {0xdd, 0xe5, 0xdd, 0xe1, 0xc3, 0x00, 0x60}; // PUSH IX, POP IX, JP $6000
        std::copy_n(program, sizeof(program), rom.begin());
        rom[0x6000] = 0x76; // HALT no banco 1
        auto board = std::make_unique<Core::GameGear>(Core::Cartridge("boot.gg", std::move(rom), "boot.gg"));
        board->runCycles(64);
        check(board->cpu().state().halted && board->readMemory(0x6000) == 0x76,
              "Game Gear boot stack must not overwrite Sega bank registers");
    }
    template <class System>
    void testCodemasters(const char *name)
    {
        std::vector<std::uint8_t> rom(16 * 0x4000);
        for (unsigned bank = 0; bank < 16; ++bank)
            std::fill_n(rom.begin() + bank * 0x4000, 0x4000, bank);
        std::fill_n(rom.begin() + 0x7fe0, 16, 0);
        rom[0x7fe0] = 16;
        rom[0x7fe6] = 1;
        rom[0x7fe8] = rom[0x7fe9] = 0xff;
        auto board = std::make_unique<System>(Core::Cartridge(name, rom, name));
        check(board->readMemory(0) == 0 && board->readMemory(0x4000) == 1 && board->readMemory(0x8000) == 0,
              "Codemasters initial banks must be 0, 1, 0");
        board->writeMemory(0x8000, 10);
        board->writeMemory(0x1234, 3);
        board->writeMemory(0x4000, 4);
        board->writeMemory(0xfffc, 8);
        board->writeMemory(0xffff, 2);
        check(board->readMemory(0xb27f) == 10 && board->readMemory(0xdfff) == 2 && board->cartridge().ram().empty(),
              "Sega registers must act as ordinary RAM on Codemasters cartridges");
        const auto saved = board->saveState();
        board->writeMemory(0xbfff, 5);
        check(board->readMemory(0x8000) == 5, "Codemasters bank register must mirror across the slot");
        board->loadState(saved);
        check(board->readMemory(0) == 3 && board->readMemory(0x4000) == 4 && board->readMemory(0xb27f) == 10,
              "All Codemasters banks including interrupt vectors must be restored");
        // Os 8 KiB superiores são RAM volátil quando o bit 7 da janela 1 está ativo.
        board->writeMemory(0x4000, 0x84);
        board->writeMemory(0xa000, 0x5a);
        board->writeMemory(0xbfff, 0xa5);
        check(board->readMemory(0x4000) == 4 && board->readMemory(0x9fff) == 10 &&
                  board->readMemory(0xa000) == 0x5a && board->readMemory(0xbfff) == 0xa5,
              "Codemasters RAM must only overlay A000-BFFF");
        check(board->cartridge().ram().size() == 8192 && !board->cartridge().sramDirty(),
              "Codemasters work RAM must not trigger battery saves");
        const auto enabled = board->saveState();
        board->writeMemory(0x9fff, 7);
        check(board->readMemory(0x8000) == 7 && board->readMemory(0xa000) == 0x5a,
              "Switching slot 2 must preserve the overlay");
        board->writeMemory(0x7fff, 2);
        check(board->readMemory(0x4000) == 2 && board->readMemory(0xa000) == 7 && board->readMemory(0xbfff) == 7,
              "Disabling RAM through a mirror must expose the current ROM bank");
        const auto hidden = board->saveRewindState();
        board->writeMemory(0x4001, 0x82);
        board->writeMemory(0xa000, 0);
        board->loadState(hidden);
        check(board->readMemory(0xa000) == 7, "Rewind must restore the disabled overlay");
        board->writeMemory(0x4000, 0x82);
        check(board->readMemory(0xa000) == 0x5a, "Rewind must preserve hidden RAM");
        board->loadState(saved);
        check(board->cartridge().ram().empty() && board->readMemory(0xa000) == 10,
              "A state from before RAM activation must still load");
        board->loadState(enabled);
        check(board->readMemory(0x8000) == 10 && board->readMemory(0xbfff) == 0xa5,
              "Save states must restore enabled RAM and ROM banks");
        rom[0x7fe6] = 2;
        check(Core::Cartridge("test.gg", rom, "test.gg").profile() == Core::CartridgeProfile::PlainROM,
              "Invalid checksum complement must not select Codemasters");
    }

    void vdpCommand(Core::GameGear &board, unsigned address, unsigned code)
    {
        board.output(0xbf, static_cast<std::uint8_t>(address));
        board.output(0xbf, static_cast<std::uint8_t>((code << 6) | ((address >> 8) & 0x3f)));
    }
    void testSmsMode()
    {
        std::vector<std::uint8_t> rom(0x20000);
        // Inicializa SP e espera em HALT. A NMI incrementa um contador em RAM.
        const std::uint8_t boot[] = {0x31, 0xf0, 0xdf, 0x76, 0x18, 0xfd};
        const std::uint8_t nmi[] = {0x21, 0x00, 0xc0, 0x34, 0xed, 0x45};
        std::copy(std::begin(boot), std::end(boot), rom.begin());
        std::copy(std::begin(nmi), std::end(nmi), rom.begin() + 0x66);
        auto board = std::make_unique<Core::GameGear>(
            Core::Cartridge("test.gg", rom, "test.gg", Core::CartridgeProfile::GameGearSMS));
        vdpCommand(*board, 0x04, 2); // R0: modo 4, com paleta programável.
        vdpCommand(*board, 16, 3);
        board->output(0xbe, 0x06);
        board->runCycles(board->cyclesPerFrame() * 2);
        const auto frame = board->videoFrame();
        check(frame.width == 256 && frame.height == 192 && frame.rgba[0] == 170 &&
                  frame.rgba[1] == 85 && frame.rgba[2] == 0,
              "Game Gear SMS mode must display the entire frame with 6-bit colors");
        const auto start = Common::mask(Common::Button::Start);
        board->setButtons(0, start);
        board->runCycles(200);
        check(board->readMemory(0xc000) == 1, "Start must trigger Pause NMI in SMS mode");
        const auto saved = board->saveState();
        board->setButtons(0, 0);
        board->loadState(saved);
        board->setButtons(0, start);
        board->runCycles(200);
        check(board->readMemory(0xc000) == 1, "Held Start must not retrigger NMI after restore");
        board->setButtons(0, 0);
        board->setButtons(0, start);
        board->runCycles(200);
        check(board->readMemory(0xc000) == 2, "A new Start press must trigger another NMI");
        auto native = std::make_unique<Core::GameGear>(Core::Cartridge("test.gg", rom, "test.gg"));
        native->setButtons(0, start);
        check(native->videoFrame().width == 160 && !native->cpu().state().nmiPending,
              "Native Game Gear cartridges must keep the LCD viewport and polling input");
    }

    template <typename Action>
    void rejects(Action action, const char *message)
    {
        try
        {
            action();
        }
        catch (const std::exception &)
        {
            return;
        }
        throw std::runtime_error(message);
    }
}

int main()
{
    try
    {
        testBootStack();
        testCodemasters<Core::GameGear>("test.gg");
        testCodemasters<Core::MasterSystem>("test.sms");
        testSmsMode();
        Fixture fixture;
        auto original = std::make_unique<Core::GameGear>(::R2SEGA8::Tests::loadCartridge(fixture.path));
        auto restored = std::make_unique<Core::GameGear>(::R2SEGA8::Tests::loadCartridge(fixture.path));
        check(original->supportsSaveState(), "Game Gear must support save states");
        original->writeMemory(0xfffd, 3);
        original->writeMemory(0xfffc, 0x0c);
        original->writeMemory(0x8123, 0xa5);
        original->writeMemory(0xc100, 0x77);
        original->setInput({Common::mask(Common::Button::Start) | Common::mask(Common::Button::A), 0});
        original->output(0x7f, 0x90);
        original->output(0x06, 0x10);
        vdpCommand(*original, 0x20, 3);
        original->output(0xbe, 0x21);
        original->output(0xbe, 0x03);
        original->runCycles(61321);
        // Salva uma cor pendente entre a escrita par e a ímpar da CRAM.
        vdpCommand(*original, 0x20, 3);
        original->output(0xbe, 0xfe);
        const auto saved = original->saveState();
        restored->loadState(saved);
        check(restored->saveState() == saved, "Game Gear state must round-trip completely");
        check(restored->readMemory(0x8123) == 0xa5 && restored->readMemory(0xc100) == 0x77 &&
                  restored->readMemory(0x0400) == 3 && restored->input(0) == 0x5f && !(restored->input(0xdc) & 0x10),
              "Mapper, memory and controls must be restored");
        std::vector<float> discarded, actual, expected;
        original->takeAudio(discarded);
        original->output(0xbe, 0x04);
        restored->output(0xbe, 0x04);
        original->runCycles(80000);
        restored->runCycles(80000);
        original->takeAudio(expected);
        restored->takeAudio(actual);
        check(actual == expected && !actual.empty(), "Stereo filter, routing and sample phase must continue identically");
        check(original->saveState() == restored->saveState(), "Restored CPU and VDP must continue deterministically");
        const auto frame = restored->videoFrame();
        check(frame.rgba[0] == 238 && frame.rgba[1] == 255 && frame.rgba[2] == 68,
              "Pending palette latch must be restored");
        // A versão 5 guardava apenas os dois registradores paralelos. A versão 2 não guardava nenhum.
        auto parallelOnly = saved;
        parallelOnly[4] = 5;
        parallelOnly.erase(parallelOnly.end() - 9);
        rewriteChecksum(parallelOnly);
        restored->output(5, 0x38);
        restored->loadState(parallelOnly);
        check(restored->input(5) == 0, "Version 5 states must reset serial control");
        auto legacy = saved;
        legacy[4] = 2;
        legacy.erase(legacy.end() - 11, legacy.end() - 8);
        rewriteChecksum(legacy);
        restored->output(2, 0);
        restored->output(1, 0);
        restored->loadState(legacy);
        check(restored->input(1) == 0xff && restored->input(2) == 0xff,
              "Legacy Game Gear states must reset the EXT registers");
        auto bad = saved;
        bad[0] ^= 1;
        const auto before = restored->saveState();
        rejects([&]
                { restored->loadState(bad); }, "Corrupt checksum must be rejected");
        check(restored->saveState() == before, "Checksum failure must preserve the active machine");
        bad.assign(saved.begin(), saved.begin() + 10000);
        auto checksum = Common::fnv1a64(bad);
        for (unsigned i = 0; i < 8; ++i)
            bad.push_back(static_cast<std::uint8_t>(checksum >> (i * 8)));
        rejects([&]
                { restored->loadState(bad); }, "Truncated payload with a valid checksum must be rejected");
        bad = saved;
        bad[24] = 2; // hasCartRam: booleano do cabeçalho.
        rewriteChecksum(bad);
        const auto beforeInvalid = restored->saveState();
        rejects([&]
                { restored->loadState(bad); }, "Forged state boolean must be rejected");
        check(restored->saveState() == beforeInvalid, "Rejected forged state must preserve the machine");
        bad = saved;
        bad[53] = 3; // Z80 IM: apenas 0, 1 ou 2.
        rewriteChecksum(bad);
        rejects([&]
                { restored->loadState(bad); }, "Forged CPU mode must be rejected");
        check(restored->saveState() == beforeInvalid, "Rejected CPU state must preserve the machine");
        auto sms = std::make_unique<Core::MasterSystem>(::R2SEGA8::Tests::loadCartridge(fixture.path));
        rejects([&]
                { restored->loadState(sms->saveState()); }, "Other systems' states must be rejected");
        auto empty = std::make_unique<Core::GameGear>(::R2SEGA8::Tests::loadCartridge(fixture.path));
        restored->loadState(empty->saveState());
        restored->writeMemory(0xfffc, 8);
        restored->writeMemory(0x8000, 0x42);
        check(restored->readMemory(0x8000) == 0x42, "Cartridge RAM must allocate after restoring a state without it");
        {
            std::fstream changed(fixture.path, std::ios::binary | std::ios::in | std::ios::out);
            changed.put('\x00');
            changed.close();
            check(bool(changed), "Unable to modify ROM fixture");
        }
        auto otherRom = std::make_unique<Core::GameGear>(::R2SEGA8::Tests::loadCartridge(fixture.path));
        rejects([&]
                { otherRom->loadState(saved); }, "A different ROM must not accept the state");
        std::cout << "Game Gear save states passed\n";
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}