#include "SegaMapper.h"
#include <stdexcept>

namespace R2SEGA8::Core
{
    SegaMapper::SegaMapper(const Cartridge &cartridge)
        : codemasters_(cartridge.profile() == CartridgeProfile::Codemasters), eeprom_(cartridge.hasEeprom())
    {
        if ((cartridge.profile() != CartridgeProfile::PlainROM && !codemasters_ && !eeprom_ &&
             cartridge.profile() != CartridgeProfile::GameGearSMS) ||
            cartridge.rom().size() > 0x100000)
            throw std::runtime_error("The Sega mapper profile supports ROMs up to 1 MiB and does not support this cartridge profile.");
        if (codemasters_)
            state_.banks = {0, 1, 0};
        // Linhas de endereço ausentes espelham bancos em potências de dois.
        std::size_t bankCount = 1;
        while (bankCount * 0x4000 < cartridge.rom().size())
            bankCount *= 2;
        bankMask_ = bankCount - 1;
    }

    std::uint8_t SegaMapper::read(const Cartridge &cartridge, const std::vector<std::uint8_t> &ram, std::uint16_t address) const
    {
        if (address >= 0xc000)
            return ram[address & 0x1fff];
        if (codemasters_ && address >= 0xa000 && ramEnabled(state_))
            return cartridge.ram()[address - 0xa000];
        if (eeprom_ && address == 0x8000 && ramEnabled(state_))
            return state_.serial.read();
        if (!codemasters_ && !eeprom_ && address >= 0x8000 && ramEnabled(state_))
            return cartridge.ram()[(state_.control & 0x04 ? 0x4000 : 0) + (address & 0x3fff)];
        const auto slot = address >> 14;
        // Só o mapeador Sega mantém o primeiro KiB fixo no banco zero.
        const auto bank = !codemasters_ && address < 0x0400 ? 0 : (state_.banks[slot] & bankMask_);
        const auto offset = bank * 0x4000 + (address & 0x3fff);
        return offset < cartridge.rom().size() ? cartridge.rom()[offset] : 0xff;
    }

    void SegaMapper::write(Cartridge &cartridge, std::vector<std::uint8_t> &ram, std::uint16_t address, std::uint8_t value)
    {
        if (codemasters_)
        {
            // https://www.smspower.org/Development/Mappers
            // A RAM volátil de Ernie Els Golf ocupa apenas a metade superior da janela 2.
            if (address >= 0xc000)
                ram[address & 0x1fff] = value;
            else if (address >= 0xa000 && ramEnabled(state_))
                cartridge.ram()[address - 0xa000] = value;
            else
            {
                const auto slot = address >> 14;
                if (slot == 1 && (value & 0x80) && cartridge.ram().empty())
                    cartridge.ram().resize(CodemastersRamSize);
                state_.banks[slot] = value;
            }
            return;
        }
        if (address >= 0xc000)
        {
            ram[address & 0x1fff] = value;
            if (address == 0xfffc)
            {
                state_.control = value;
                if (eeprom_)
                {
                    if (value & 0x80)
                        state_.serial = {};
                    else if (!(value & 8))
                        state_.serial.write(cartridge, 0);
                    return;
                }
                // A RAM do cartucho é reservada sob demanda ao ser habilitada.
                if ((value & 0x08) && cartridge.ram().empty())
                    cartridge.ram().resize(SramSize);
            }
            else if (address >= 0xfffd)
                state_.banks[address - 0xfffd] = value;
        }
        else if (address >= 0x8000 && (state_.control & 0x08))
        {
            if (eeprom_)
            {
                if (address == 0x8000)
                    state_.serial.write(cartridge, value);
                return;
            }
            auto &byte = cartridge.ram()[(state_.control & 0x04 ? 0x4000 : 0) + (address & 0x3fff)];
            if (byte != value)
            {
                byte = value;
                cartridge.setSramDirty(true);
            }
        }
    }
}