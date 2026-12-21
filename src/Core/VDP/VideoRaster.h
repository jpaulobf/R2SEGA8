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
        static constexpr std::uint32_t Compact = 1u << 30;
        static constexpr unsigned Tiles = 17, Sprites = Tiles + 33 * 2;
        static constexpr unsigned LcdX = 48, LcdY = 24, LcdWidth = 160, LcdHeight = 144;
        std::array<std::uint32_t, Width * Height + Height * SpriteStride> words{};
        // O filtro de padrões alinha linhas adjacentes pelo scroll do fundo.
        std::array<std::uint8_t, Height> scroll{};
        bool lcd() const { return (words[0] & LCD) != 0; }
        // Índices das linhas seguidos dos dados usados pelo shader, em palavras de 32 bits.
        static constexpr unsigned MaxUploadBytes = (Width + SpriteStride + 1) * Height * 4;
        unsigned upload(void *destination, bool layers = false) const;
    };
}