#include "Eeprom93C46.h"

namespace R2SEGA8::Core
{
    void Eeprom93C46::write(Cartridge &cart, std::uint8_t value)
    {
        const bool rising = !(pins_ & 2) && (value & 2);
        pins_ = value & 7;
        if (!(pins_ & 4))
        {
            command_ = data_ = 0;
            bits_ = 0;
            output_ = 1;
            return;
        }
        if (!rising || bits_ == Done)
            return;

        const auto input = pins_ & 1;
        if (bits_ < 9)
        {
            // Ignora zeros até o bit de início, seguido de opcode e seis bits de endereço.
            if (!bits_ && !input)
                return;
            command_ = (command_ << 1) | input;
            if (++bits_ < 9)
                return;
        }

        // O comando está completo. A partir daqui bits_ indica o próximo pulso.
        const auto opcode = (command_ >> 6) & 3;
        const auto address = command_ & 63;
        const auto sub = address >> 4;
        auto &memory = cart.ram();
        if (opcode == 2)
        {
            // READ começa com um zero e continua na palavra seguinte enquanto CS estiver ativo.
            if (bits_ == 9)
                output_ = 0;
            else
            {
                const auto bit = bits_ - 10;
                output_ = (memory[2 * address + bit / 8] >> (7 - bit % 8)) & 1;
                if (bit == 15)
                {
                    bits_ = 10;
                    command_ = 0x180 | ((address + 1) & 63);
                    return;
                }
            }
            ++bits_;
            return;
        }
        if (!opcode && (sub == 0 || sub == 3))
        {
            enabled_ = sub == 3; // EWEN / EWDS
            bits_ = Done;
            return;
        }
        if (opcode == 1 || (!opcode && sub == 1))
        {
            if (bits_ > 9)
                data_ = (data_ << 1) | input;
            if (++bits_ < Done)
                return;
        }
        else
            data_ = 0xffff; // ERASE / ERAL

        bits_ = Done;
        if (!enabled_)
            return;
        const int first = opcode ? address : 0;
        const int end = opcode ? address + 1 : 64;
        for (int i = first; i < end; ++i)
        {
            if (memory[2 * i] != (data_ >> 8) || memory[2 * i + 1] != (data_ & 0xff))
            {
                memory[2 * i] = data_ >> 8;
                memory[2 * i + 1] = data_ & 0xff;
                cart.setSramDirty(true);
            }
        }
    }
}