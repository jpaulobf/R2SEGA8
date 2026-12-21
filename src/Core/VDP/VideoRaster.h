#pragma once
#include <array>
#include <cstdint>

namespace R2SEGA8::Core
{
    // Entrada do shader. Só o TMS9918 usa a tabela de sprites após os pixels.
    struct VideoRaster
    {
        static constexpr unsigned Width = 256, Height = 192, FrameBytes = Width * Height * 4;
        static constexpr unsigned SpriteStride = 1 + 32 * 2;
        static constexpr std::uint32_t Sega = 1u << 31, LCD = 1u << 29;
        static constexpr unsigned LcdX = 48, LcdY = 24, LcdWidth = 160, LcdHeight = 144;
        std::array<std::uint32_t, Width * Height + Height * SpriteStride> words{};
        bool lcd() const { return (words[0] & LCD) != 0; }
        const std::uint32_t *data() const { return words.data() + (lcd() ? LcdY * Width : 0); }
        unsigned bytes() const
        {
            if (lcd())
                return LcdHeight * Width * 4;
            return (words[0] & Sega) ? FrameBytes : sizeof(words);
        }
    };
}
