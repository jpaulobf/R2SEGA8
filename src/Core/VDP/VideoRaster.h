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
        static constexpr std::uint32_t MasterSystem = 1u << 31;
        std::array<std::uint32_t, Width * Height + Height * SpriteStride> words{};
        unsigned bytes() const { return (words[0] & MasterSystem) ? FrameBytes : sizeof(words); }
    };
}
