#pragma once
#include "Cartridge.h"
#include <stdexcept>

namespace R2SEGA8::Core
{
    // Microwire 93C46 em modo 64 x 16. DI, CLK e CS ocupam os bits 0, 1 e 2.
    class Eeprom93C46
    {
    public:
        std::uint8_t read() const { return 0x02 | output_; }
        void write(Cartridge &cart, std::uint8_t value);

        template <class Archive>
        void state(Archive &ar)
        {
            ar(pins_, output_, enabled_, command_, bits_, data_);
            if (pins_ > 7 || output_ > 1 || bits_ > Done || command_ > 0x1ff)
                throw std::runtime_error("Invalid 93C46 state.");
        }

    private:
        // 9 bits de comando, até 16 de dados e um estado final até CS baixar.
        static constexpr std::uint8_t Done = 26;
        std::uint8_t pins_ = 0, output_ = 1;
        bool enabled_ = false;
        std::uint16_t command_ = 0;
        std::uint8_t bits_ = 0;
        std::uint16_t data_ = 0;
    };
}