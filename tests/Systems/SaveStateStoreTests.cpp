#include "../Support/CartridgeFixture.h"
#include "Core/Systems/SG1000/SG1000.h"
#include "Core/Systems/MasterSystem/MasterSystem.h"
#include "Core/Systems/GameGear/GameGear.h"
#include "Common/Hash.h"
#include "Systems/SaveStateStore.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace
{
    void check(bool condition, const char *message)
    {
        if (!condition)
            throw std::runtime_error(message);
    }

    struct Fixture
    {
        std::filesystem::path directory = std::filesystem::temp_directory_path() /
                                          ("r2sega8-state-store-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        Fixture() { std::filesystem::create_directories(directory); }
        ~Fixture()
        {
            std::error_code error;
            std::filesystem::remove_all(directory, error);
        }
        std::filesystem::path rom(const char *name, char byte) const
        {
            const auto path = directory / name;
            std::ofstream file(path, std::ios::binary);
            file.put(byte);
            file.close();
            check(static_cast<bool>(file), "Unable to write ROM fixture");
            return path;
        }
    };

    void testEeprom()
    {
        using namespace R2SEGA8;
        Fixture fixture;
        const auto base = fixture.directory / "saves";
        std::filesystem::create_directories(base);
        Systems::SaveStateStore store(base);
        const auto legacy = base / "4-af63eb4c86020609.sav";
        std::ofstream(legacy, std::ios::binary).put('x');
        const auto makeCart = []
        { return Core::Cartridge("serial.gg", {0x76}, "serial.gg", Core::CartridgeProfile::Eeprom93C46); };
        auto board = std::make_unique<Core::GameGear>(makeCart());
        const auto clock = [&](unsigned bit)
        {
            board->writeMemory(0x8000, 4 | (bit & 1));
            board->writeMemory(0x8000, 6 | (bit & 1));
            return board->readMemory(0x8000) & 1;
        };
        const auto command = [&](unsigned code)
        {
            board->writeMemory(0x8000, 0);
            for (int i = 8; i >= 0; --i)
                clock(code >> i);
        };
        const auto send = [&](unsigned word)
        {
            for (int i = 15; i >= 0; --i)
                clock(word >> i);
        };
        const auto receive = [&](int bits)
        {
            unsigned word = 0;
            while (bits--)
                word = (word << 1) | clock(0);
            return word;
        };
        board->writeMemory(0xfffc, 8);
        check((board->readMemory(0x8000) & 3) == 3, "EEPROM must report ready during detection");
        command(0x17f); // WRITE 63 antes de EWEN
        send(0);
        check(!board->cartridge().sramDirty(), "EEPROM must start write protected");
        command(0x130); // EWEN
        command(0x17f);
        send(0x8ab5);
        command(0x1bf); // READ 63
        check(!(board->readMemory(0x8000) & 1) && receive(8) == 0x8a, "EEPROM read prefix");
        const auto saved = board->saveState();
        const auto rewind = board->saveRewindState();
        check(receive(8) == 0xb5 && receive(16) == 0xffff, "EEPROM sequential read must wrap");
        board->loadState(saved);
        check(receive(8) == 0xb5, "Save state must resume the serial transfer");
        for (const auto version : {4, 6})
        {
            auto legacyState = saved;
            legacyState[4] = version;
            // Remove o checksum e os registradores EXT ausentes na versão testada.
            legacyState.resize(legacyState.size() - 8 - (version == 4 ? 3 : 1));
            const auto checksum = Common::fnv1a64(legacyState);
            for (unsigned i = 0; i < 8; ++i)
                legacyState.push_back(static_cast<std::uint8_t>(checksum >> (8 * i)));
            board->output(5, 0x38);
            board->loadState(legacyState);
            check(board->input(5) == 0 && receive(8) == 0xb5, "Legacy states must preserve the EEPROM transfer");
        }
        board->loadState(rewind);
        check(receive(8) == 0xb5, "Rewind must resume the serial transfer");
        store.flushSram(*board);
        check(std::filesystem::file_size(base / "4-af63eb4c86020609.eep") == 128 &&
                  std::filesystem::file_size(legacy) == 1,
              "EEPROM must preserve the separate legacy SRAM file");
        auto cart = makeCart();
        store.loadSram(cart, Common::SystemType::GameGear);
        board = std::make_unique<Core::GameGear>(std::move(cart));
        board->writeMemory(0xfffc, 8);
        command(0x1bf);
        check(receive(16) == 0x8ab5, "EEPROM word lost on reopen");
        command(0x130);
        command(0x1ff); // ERASE 63
        command(0x1bf);
        check(receive(16) == 0xffff, "EEPROM erase failed");
        command(0x110); // WRAL
        send(0x1234);
        command(0x100); // EWDS
        command(0x120); // ERAL protegido
        command(0x180);
        check(receive(16) == 0x1234 && receive(16) == 0x1234, "EEPROM write-all or disable failed");
        command(0x130);
        command(0x120);
        command(0x180);
        check(receive(16) == 0xffff, "EEPROM erase-all failed");
    }

    template <class System>
    void testSram(const Fixture &fixture, R2SEGA8::Systems::SaveStateStore &store, System &board,
                  const char *name, const char *save, std::uint8_t marker)
    {
        using namespace R2SEGA8;
        const auto path = fixture.directory / "saves" / save;
        const auto rom = fixture.rom(name, '\x76');
        auto cartridge = Tests::loadCartridge(rom);
        store.loadSram(cartridge, board.type());
        check(cartridge.ram().empty(), "Systems with identical ROM bytes must not share SRAM");
        board.writeMemory(0xfffc, 8);
        board.writeMemory(0x8000, 0);
        store.flushSram(board);
        check(!std::filesystem::exists(path), "Enabling RAM without changing it must not create a save");
        board.writeMemory(0x8000, marker);
        board.writeMemory(0xfffc, 12);
        board.writeMemory(0xbfff, 0xbc);
        board.writeMemory(0xfffc, 0);
        const auto oldState = board.saveState();
        store.flushSram(board);
        check(std::filesystem::file_size(path) == 32768 && !board.cartridge().sramDirty(), "Expected raw 32 KiB SRAM");
        // Uma SRAM Sega existente para os mesmos bytes não pertence ao perfil Codemasters.
        Core::Cartridge cm(rom, {0x76}, name, Core::CartridgeProfile::Codemasters);
        store.loadSram(cm, board.type());
        check(cm.ram().empty(), "Codemasters must ignore Sega SRAM files");
        auto volatileBoard = std::make_unique<System>(std::move(cm));
        volatileBoard->writeMemory(0x4000, 0x81);
        volatileBoard->writeMemory(0xa000, 0x55);
        store.flushSram(*volatileBoard);
        check(!volatileBoard->cartridge().sramDirty(), "Volatile RAM must not request a save");

        board.writeMemory(0xfffc, 12);
        board.writeMemory(0xbfff, 0x7d);
        store.flushSram(board);
        board.loadState(oldState);
        store.flushSram(board);
        store.loadSram(cartridge, board.type());
        auto reopened = std::make_unique<System>(std::move(cartridge));
        reopened->writeMemory(0xfffc, 8);
        check(reopened->readMemory(0x8000) == marker, "First SRAM bank lost on reopen");
        reopened->writeMemory(0xfffc, 12);
        check(reopened->readMemory(0xbfff) == 0x7d, "Restoring a snapshot must not overwrite the second bank on disk");
        auto different = Tests::loadCartridge(fixture.rom(name, '\x77'));
        store.loadSram(different, board.type());
        check(different.ram().empty(), "Same filename with different ROM data must not share SRAM");

        reopened->writeMemory(0xbfff, 0x45);
        bool failed = false;
        try
        {
            Systems::SaveStateStore(rom).flushSram(*reopened);
        }
        catch (const std::exception &)
        {
            failed = true;
        }
        check(failed && reopened->cartridge().sramDirty(), "A failed save must remain pending");
        store.flushSram(*reopened);
        check(!reopened->cartridge().sramDirty(), "Retry must flush pending changes");
        std::filesystem::resize_file(path, 123);
        auto fresh = Tests::loadCartridge(fixture.rom(name, '\x76'));
        failed = false;
        try
        {
            store.loadSram(fresh, board.type());
        }
        catch (const std::exception &)
        {
            failed = true;
        }
        check(failed && fresh.ram().empty() && std::filesystem::file_size(path) == 123,
              "A truncated save must be rejected without modifying the cartridge or file");
    }
}

int main()
{
    try
    {
        using namespace R2SEGA8;
        Fixture fixture;
        Core::SG1000 board{::R2SEGA8::Tests::loadCartridge(fixture.rom("one.sg", '\x01'))};
        Core::SG1000 other{::R2SEGA8::Tests::loadCartridge(fixture.rom("two.sg", '\x02'))};
        Systems::SaveStateStore store(fixture.directory / "saves");
        board.writeMemory(0xc000, 0x42);
        const auto first = board.saveState();
        check(!store.latestSlot(board), "No slot expected before first save");
        store.save(board, 1);
        check(store.latestSlot(board) == 1 && !store.latestSlot(other), "Latest slot must be isolated by ROM");
        check(std::filesystem::exists(fixture.directory / "saves" / "1-af63bc4c8601b62c.slot1.state"),
              "Existing save state file names must remain compatible");
        const auto occupiedTemporary = fixture.directory / "saves" / "1-af63bc4c8601b62c.slot1.state.tmp";
        {
            std::ofstream occupied(occupiedTemporary, std::ios::binary);
            occupied << "keep";
        }
        store.save(board, 1);
        std::ifstream occupied(occupiedTemporary, std::ios::binary);
        std::string marker;
        occupied >> marker;
        check(marker == "keep", "Saving must not overwrite a preexisting temporary file");
        auto forged = first;
        forged[56] = 3; // SG-1000: modo de interrupção da CPU fora de 0..2.
        const auto payload = forged.size() - 8;
        const auto checksum = Common::fnv1a64(forged.data(), payload);
        for (unsigned i = 0; i < 8; ++i)
            forged[payload + i] = static_cast<std::uint8_t>(checksum >> (8 * i));
        bool rejectedForged = false;
        try
        {
            board.loadState(forged);
        }
        catch (const std::exception &)
        {
            rejectedForged = true;
        }
        check(rejectedForged && board.saveState() == first, "Forged SG-1000 CPU state must be rejected atomically");
        board.writeMemory(0xc000, 0x77);
        const auto second = board.saveState();
        store.save(board, 2);
        const auto firstSlot = fixture.directory / "saves" / "1-af63bc4c8601b62c.slot1.state";
        const auto secondSlot = fixture.directory / "saves" / "1-af63bc4c8601b62c.slot2.state";
        const auto past = std::filesystem::file_time_type::clock::now() - std::chrono::hours(1);
        std::filesystem::last_write_time(firstSlot, past);
        check(store.latestSlot(board) == 2, "Most recently saved slot must win");
        std::filesystem::last_write_time(secondSlot, past - std::chrono::hours(1));
        check(store.latestSlot(board) == 1, "Slot number must not decide recency");
        check(store.load(board, 1) == first && store.load(board, 2) == second, "Slots must preserve their own state");
        store.save(board, 1);
        check(store.load(board, 1) == second, "Saving again must replace the previous state");
        bool rejected = false;
        try
        {
            store.load(other, 1);
        }
        catch (const std::exception &)
        {
            rejected = true;
        }
        check(rejected, "A different ROM must not share the slot");
        rejected = false;
        try
        {
            store.save(board, 0);
        }
        catch (const std::exception &)
        {
            rejected = true;
        }
        check(rejected, "Invalid slots must be rejected");
        Core::MasterSystem sms{::R2SEGA8::Tests::loadCartridge(fixture.rom("game.sms", '\x76'))};
        for (unsigned slot = 1; slot <= 3; ++slot)
        {
            sms.writeMemory(0xc000, static_cast<std::uint8_t>(slot));
            store.save(sms, slot);
        }
        check(std::filesystem::exists(fixture.directory / "saves" / "3-af63eb4c86020609.slot1.state"),
              "Existing Master System save state file names must remain compatible");
        for (unsigned slot = 1; slot <= 3; ++slot)
        {
            sms.loadState(store.load(sms, slot));
            check(sms.readMemory(0xc000) == slot, "Master System slots must preserve independent states");
        }
        auto gg = std::make_unique<Core::GameGear>(::R2SEGA8::Tests::loadCartridge(fixture.rom("game.gg", '\x76')));
        for (unsigned slot = 1; slot <= 3; ++slot)
        {
            gg->writeMemory(0xc000, static_cast<std::uint8_t>(slot + 10));
            store.save(*gg, slot);
        }
        check(std::filesystem::exists(fixture.directory / "saves" / "4-af63eb4c86020609.slot1.state"),
              "Existing Game Gear save state file names must remain compatible");
        for (unsigned slot = 1; slot <= 3; ++slot)
        {
            gg->loadState(store.load(*gg, slot));
            check(gg->readMemory(0xc000) == slot + 10, "Game Gear slots must preserve independent states");
        }
        testSram(fixture, store, sms, "renamed.sms", "3-af63eb4c86020609.sav", 0x42);
        testSram(fixture, store, *gg, "renamed.gg", "4-af63eb4c86020609.sav", 0x54);
        testEeprom();
        std::cout << "Save state store tests passed\n";
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}