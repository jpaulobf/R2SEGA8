#include "VideoRaster.h"
#include <cstring>

namespace R2SEGA8::Core
{
    unsigned VideoRaster::upload(void *destination, bool layers) const
    {
        // Não leia de volta o buffer mapeado. Escreva o índice de linhas em um único bloco.
        auto *dst = static_cast<std::uint32_t *>(destination);
        std::array<std::uint32_t, Height> offsets;
        // Os filtros precisam das bordas do VDP antes de recortar o LCD.
        const bool handheld = lcd() && !layers;
        static_assert(MaxUploadBytes / 4 < 65536);
        if (handheld && !(words[0] & Sega))
            return 0;
        const unsigned rows = handheld ? LcdHeight : Height;
        unsigned pos = rows;
        auto append = [&](const std::uint32_t *src, unsigned count)
        {
            std::memcpy(dst + pos, src, count * sizeof(*src));
            pos += count;
        };
        if (!(words[0] & Sega))
        {
            // SG-1000: os pixels continuam contíguos. As listas de sprites variam por linha.
            append(words.data(), Width * Height);
            for (unsigned y = 0; y < Height; ++y)
            {
                offsets[y] = pos;
                const auto *sprites = words.data() + Width * Height + y * SpriteStride;
                if (sprites[0] > 32)
                    return 0;
                append(sprites, 1 + sprites[0] * 2);
            }
        }
        else
        {
            for (unsigned y = 0; y < rows; ++y)
            {
                const auto *line = words.data() + (y + (handheld ? LcdY : 0)) * Width;
                offsets[y] = pos | Sega | (layers ? unsigned(scroll[y]) << 16 : 0u);
                if (!(line[0] & Compact))
                {
                    append(line + (handheld ? LcdX : 0), handheld ? LcdWidth : Width);
                    continue;
                }
                const unsigned spriteWords = ((line[0] >> 16) & 127) * 2;
                if (spriteWords > 128)
                    return 0;
                if (handheld)
                {
                    // x=48..207 com scroll fino usa os tiles 5..25 e a divisão em x=192.
                    append(line, Tiles);
                    append(line + Tiles + 5 * 2, 21 * 2);
                    append(line + Sprites - 2, 2 + spriteWords);
                }
                else
                    append(line, Sprites + spriteWords);
            }
        }
        std::memcpy(dst, offsets.data(), rows * sizeof(*dst));
        return pos * sizeof(*dst);
    }
}