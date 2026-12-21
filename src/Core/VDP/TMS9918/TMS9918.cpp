#include "TMS9918.h"
#include <cstring>
#include <stdexcept>

namespace R2SEGA8::Core
{
    namespace
    {
        // Paleta NTSC em RGBA. A cor zero revela o backdrop, sem vídeo externo.
        constexpr std::uint8_t Palette[16][4] = {
            {0, 0, 0, 255}, {0, 0, 0, 255}, {33, 200, 66, 255}, {94, 220, 120, 255}, {84, 85, 237, 255}, {125, 118, 252, 255}, {212, 82, 77, 255}, {66, 235, 245, 255}, {252, 85, 84, 255}, {255, 121, 120, 255}, {212, 193, 84, 255}, {230, 206, 128, 255}, {33, 176, 59, 255}, {201, 91, 186, 255}, {204, 204, 204, 255}, {255, 255, 255, 255}};
    } // namespace

    TMS9918::TMS9918()
    {
        reset();
    }

    void TMS9918::reset()
    {
        recorded_.fill(0);
        recording_ = skipRaster_ = false;
        state_.registers.fill(0);
        state_.background.fill({});
        state_.outputMode = state_.outputStart = state_.outputWidth = 0;
        state_.outputLine = 0;
        state_.outputValid = false;
        state_.cpuAccessPending = state_.cpuAccessWrite = false;
        state_.cpuAccessData = state_.cpuAccessDelay = state_.refreshRow = 0;
        state_.access = Access::None;
        state_.accessAddress = state_.accessData = 0;
        state_.address = state_.dot = state_.line = 0;
        state_.readBuffer = state_.controlLatch = 0;
        state_.status = 0x1f;
        state_.masterPhase = state_.drawingImage = state_.pattern = state_.colors = 0;
        state_.secondControlByte = false;
        state_.masterTicks = state_.completedFrames = 0;
        state_.evaluatedSprites.fill({});
        state_.nextSprites.fill({});
        state_.sprites.fill({});
        spritePixels_.fill(0);
        state_.selectedSprites = state_.nextSpriteCount = state_.spriteCount = 0;
        state_.extraFetchIndex = 4;
        state_.extraFetchPhase = 0;
        state_.spriteTargetLine = 0;
        state_.spriteEvaluationStopped = true;
        state_.evaluationSpriteUnlimited = state_.spriteUnlimited;
        for (auto &image : state_.images)
        {
            image.fill(0);
            for (unsigned i = 3; i < FrameBytes; i += 4)
                image[i] = 255;
        }
    }

    void TMS9918::incrementAddress()
    {
        state_.address = (state_.address + 1) & 0x3fff;
    }

    std::uint8_t TMS9918::readData()
    {
        state_.secondControlByte = false;
        const auto value = state_.readBuffer;
        requestCPUAccess(false, 0);
        return value;
    }

    void TMS9918::writeData(std::uint8_t value)
    {
        state_.secondControlByte = false;
        state_.readBuffer = value;
        requestCPUAccess(true, value);
    }

    std::uint8_t TMS9918::readStatus()
    {
        const auto value = state_.status;
        state_.status &= 0x1f;
        state_.secondControlByte = false;
        return value;
    }

    void TMS9918::writeControl(std::uint8_t value)
    {
        if (!state_.secondControlByte)
        {
            state_.controlLatch = value;
            state_.address = (state_.address & 0x3f00) | value;
            state_.secondControlByte = true;
            return;
        }
        state_.secondControlByte = false;
        if (value & 0x80)
        {
            // No TMS99xxA, um incremento ocorrido entre os bytes também altera a parte baixa do ponteiro.
            state_.address = static_cast<std::uint16_t>(((value & 0x3f) << 8) | (state_.address & 0xff));
            state_.registers[value & 7] = state_.controlLatch;
        }
        else
        {
            state_.address = static_cast<std::uint16_t>(((value & 0x3f) << 8) | state_.controlLatch);
            if (!(value & 0x40))
                requestCPUAccess(false, 0); // A pré-busca aguarda preparação e um slot livre.
        }
    }

    void TMS9918::requestCPUAccess(bool writing, std::uint8_t value)
    {
        // O novo pedido troca tipo/dado, mas não reinicia a preparação do pedido já retido.
        if (!state_.cpuAccessPending)
            state_.cpuAccessDelay = CPUAccessDelay;
        state_.cpuAccessPending = true;
        state_.cpuAccessWrite = writing;
        state_.cpuAccessData = value;
    }

    unsigned TMS9918::mode() const
    {
        return (state_.registers[0] & 2) | ((state_.registers[1] & 0x10) >> 4) | ((state_.registers[1] & 8) >> 1);
    }

    bool TMS9918::spritesEnabled() const
    {
        const auto videoMode = mode();
        return (state_.registers[1] & 0x50) == 0x40 && (videoMode == 0 || videoMode == 2 || videoMode == 4);
    }

    std::uint8_t TMS9918::readVRAM(unsigned address, Access owner)
    {
        state_.access = owner;
        state_.accessAddress = static_cast<std::uint16_t>(address & 0x3fff);
        state_.accessData = state_.vram[state_.accessAddress];
        return state_.accessData;
    }

    bool TMS9918::cpuSlot(unsigned cycle, unsigned videoMode, bool active) const
    {
        if (!(cycle & 1))
            return false;
        if (!active)
            return !(cycle >= 53 && cycle <= 305 && (cycle - 53) % 4 == 0);
        if (videoMode == 1)
            return !((cycle >= 59 && cycle <= 293 && (cycle - 59) % 6 == 0) || (cycle >= 63 && cycle <= 297 && (cycle - 63) % 6 == 0));
        const bool graphicsSlot = cycle <= 7 || (cycle >= 29 && cycle <= 35) || (cycle >= 55 && cycle <= 279 && (cycle - 55) % 32 == 0) ||
                                  cycle == 309 || cycle == 311 || cycle == 341;
        return graphicsSlot || (videoMode == 4 && cycle >= 57 && cycle <= 305 && (cycle - 57) % 8 == 0);
    }

    bool TMS9918::fetchBackground(unsigned cycle, unsigned videoMode)
    {
        unsigned column = 0, phase = 0;
        if (videoMode == 1)
        {
            if (cycle >= 59 && cycle <= 293 && (cycle - 59) % 6 == 0)
                column = (cycle - 59) / 6;
            else if (cycle >= 63 && cycle <= 297 && (cycle - 63) % 6 == 0)
            {
                column = (cycle - 63) / 6;
                phase = 2;
            }
            else
                return false;
        }
        else
        {
            if (cycle < 53 || cycle > 307)
                return false;
            column = (cycle - 53) / 8;
            const unsigned offset = (cycle - 53) % 8;
            if (offset == 0)
                phase = 0;
            else if (offset == 4 && videoMode != 4)
                phase = 1;
            else if (offset == 6)
                phase = 2;
            else
                return false;
        }
        const unsigned line = (state_.line + (state_.dot >= 332 ? 1 : 0)) % LinesPerFrame;
        if (line >= Height)
            return true;
        auto &cell = state_.background[column & 1];
        const auto &r = state_.registers;
        if (phase == 0)
        {
            cell = {};
            cell.column = static_cast<std::uint8_t>(column);
            cell.line = static_cast<std::uint16_t>(line);
            cell.mode = static_cast<std::uint8_t>(videoMode);
            cell.name = readVRAM(((r[2] & 15) << 10) + (line / 8) * (videoMode == 1 ? 40 : 32) + column, Access::Name);
            cell.named = true;
            return true;
        }
        if (!cell.named || cell.line != line || cell.column != column || cell.mode != videoMode)
            return true; // Mudanças de modo não inventam um nome que ainda não foi buscado.
        const unsigned offset = ((line & 0xc0) << 5) | (cell.name << 3) | (line & 7);
        const unsigned colorMask = ((r[3] & 0x7f) << 6) | 0x3f;
        if (phase == 1)
        {
            const unsigned address = videoMode == 2 ? ((r[3] & 0x80) << 6) | (offset & colorMask) : (r[3] << 6) + cell.name / 8;
            cell.colors = readVRAM(address, Access::Color);
        }
        else
        {
            const unsigned patternMask = ((r[4] & 3) << 11) | (colorMask & 0x7ff);
            const unsigned address = videoMode == 2 ? ((r[4] & 4) << 11) | (offset & patternMask)
                                                    : ((r[4] & 7) << 11) + cell.name * 8 + (videoMode == 4 ? (line / 4) & 7 : line & 7);
            const auto value = readVRAM(address, Access::Pattern);
            if (videoMode == 4)
                cell.colors = value;
            else
                cell.pattern = value;
            cell.ready = true;
        }
        return true;
    }

    void TMS9918::clockExtraSprite()
    {
        // A extensão lê um byte por dot para os sprites 5..32 sem ocupar o slot físico.
        if (!state_.evaluationSpriteUnlimited || state_.extraFetchIndex >= state_.selectedSprites || !spritesEnabled())
            return;
        fetchSprite(state_.evaluatedSprites[state_.extraFetchIndex], state_.extraFetchPhase, state_.spriteTargetLine, false);
        if (++state_.extraFetchPhase == 6)
        {
            state_.extraFetchPhase = 0;
            ++state_.extraFetchIndex;
        }
    }

    void TMS9918::clockMemory()
    {
        state_.access = Access::None;
        // Slots físicos caem em dots pares. A extensão de sprites também usa os ímpares.
        if (state_.dot & 1)
        {
            clockExtraSprite();
            return;
        }
        const unsigned videoMode = mode(), cycle = (state_.dot + 63) % DotsPerLine;
        const bool enabled = (state_.registers[1] & 0x40) && (videoMode == 0 || videoMode == 1 || videoMode == 2 || videoMode == 4);
        // A margem anterior já busca a primeira célula e os sprites antes da primeira linha visível.
        const bool active = enabled && (state_.line < Height || state_.line == LinesPerFrame - 1 ||
                                        (state_.line == LinesPerFrame - 2 && state_.dot >= 316));
        clockSprites();
        if (state_.access != Access::None)
            return; // Um slot pertence a um único acesso físico, mesmo durante mudanças de modo.
        if (active && fetchBackground(cycle, videoMode))
            return;
        if (!active && cycle >= 53 && cycle <= 305 && (cycle - 53) % 4 == 0)
        {
            state_.access = Access::Refresh;
            state_.accessAddress = state_.refreshRow;
            state_.refreshRow = (state_.refreshRow + 1) & 0x7f;
            return;
        }
        if (!state_.cpuAccessPending || state_.cpuAccessDelay || !cpuSlot(cycle, videoMode, active))
            return;
        if (state_.cpuAccessWrite)
        {
            state_.access = Access::CPUWrite;
            state_.accessAddress = state_.address;
            state_.accessData = state_.cpuAccessData;
            state_.vram[state_.address] = state_.cpuAccessData;
        }
        else
            state_.readBuffer = readVRAM(state_.address, Access::CPURead);
        incrementAddress();
        state_.cpuAccessPending = false;
    }

    void TMS9918::latchBackground()
    {
        const unsigned videoMode = mode(), x = state_.dot;
        // O formato faz parte da célula carregada: trocar GI por Multicolor não reinterpreta seus bytes.
        const bool continuing = state_.outputValid && state_.outputLine == state_.line && x >= state_.outputStart &&
                                x < state_.outputStart + state_.outputWidth;
        if (!continuing)
        {
            state_.outputValid = false;
            const bool supported = videoMode == 0 || videoMode == 1 || videoMode == 2 || videoMode == 4;
            const unsigned start = videoMode == 1 ? 6 : 0, width = videoMode == 1 ? 6 : 8;
            const bool inside = videoMode != 1 || (x >= 6 && x < 246);
            if (supported && inside && (x - start) % width == 0)
            {
                const unsigned column = (x - start) / width;
                const auto &cell = state_.background[column & 1];
                if (cell.ready && cell.line == state_.line && cell.column == column && cell.mode == videoMode)
                {
                    state_.pattern = cell.pattern;
                    state_.colors = cell.colors;
                    state_.outputMode = static_cast<std::uint8_t>(videoMode);
                    state_.outputStart = static_cast<std::uint8_t>(x);
                    state_.outputWidth = static_cast<std::uint8_t>(width);
                    state_.outputLine = state_.line;
                    state_.outputValid = true;
                }
            }
        }
    }

    std::uint8_t TMS9918::backgroundColor() const
    {
        if (!state_.outputValid)
            return state_.registers[7] & 15;
        const unsigned pixel = state_.dot - state_.outputStart;
        if (state_.outputMode == 1)
            return (state_.pattern & (0x80 >> pixel)) ? state_.registers[7] >> 4 : state_.registers[7] & 15;
        const bool foreground = state_.outputMode == 4 ? pixel < 4 : (state_.pattern & (0x80 >> pixel)) != 0;
        return foreground ? state_.colors >> 4 : state_.colors & 15;
    }

    void TMS9918::evaluateSprite(unsigned index)
    {
        if (state_.spriteEvaluationStopped || !spritesEnabled())
            return;
        const unsigned base = (state_.registers[5] & 0x7f) << 7;
        const unsigned y = readVRAM(base + index * 4, Access::SpriteY);
        if (!(state_.status & 0x40))
            state_.status = static_cast<std::uint8_t>((state_.status & 0xe0) | index);
        if (y == 0xd0)
        {
            state_.spriteEvaluationStopped = true;
            return;
        }
        const int top = (y > 0xe0 ? static_cast<int>(y) - 256 : static_cast<int>(y)) + 1;
        const unsigned size = (state_.registers[1] & 2) ? 16 : 8, scale = (state_.registers[1] & 1) ? 2 : 1;
        const int row = static_cast<int>(state_.spriteTargetLine) - top;
        if (row < 0 || row >= static_cast<int>(size * scale))
            return;
        if (state_.selectedSprites == 4)
        {
            // 5S independe da opção visual: informa o primeiro quinto sprite e não gera INT.
            if (!(state_.status & 0xc0))
                state_.status = static_cast<std::uint8_t>((state_.status & 0xa0) | 0x40 | index);
            if (!state_.evaluationSpriteUnlimited)
            {
                state_.spriteEvaluationStopped = true;
                return;
            }
        }
        // Estados restaurados podem combinar uma seleção cheia com uma fase anterior da avaliação.
        // Mesmo nesse caso, a extensão sem limite continua restrita aos 32 sprites da SAT.
        if (state_.selectedSprites >= state_.evaluatedSprites.size())
        {
            state_.spriteEvaluationStopped = true;
            return;
        }
        state_.evaluatedSprites[state_.selectedSprites++].index = static_cast<std::uint8_t>(index);
    }

    void TMS9918::fetchSprite(Sprite &sprite, unsigned phase, unsigned targetLine, bool physical)
    {
        const auto &r = state_.registers;
        const unsigned entry = ((r[5] & 0x7f) << 7) + sprite.index * 4;
        // O fetch extra da opção ilimitada não ocupa o barramento físico.
        const auto read = [&](unsigned address, Access owner)
        {
            return physical ? readVRAM(address, owner) : state_.vram[address & 0x3fff];
        };
        switch (phase)
        {
        case 0:
        {
            sprite.y = read(entry, Access::SpriteAttribute);
            sprite.size = (r[1] & 2) ? 16 : 8;
            sprite.scale = (r[1] & 1) ? 2 : 1;
            const int top = (sprite.y > 0xe0 ? int(sprite.y) - 256 : int(sprite.y)) + 1;
            const int row = static_cast<int>(targetLine) - top;
            sprite.visible = sprite.y != 0xd0 && row >= 0 && row < sprite.size * sprite.scale;
            sprite.row = sprite.visible ? static_cast<std::uint8_t>(row / sprite.scale) : 0;
            break;
        }
        case 1:
            sprite.x = read(entry + 1, Access::SpriteAttribute);
            break;
        case 2:
            sprite.name = read(entry + 2, Access::SpriteAttribute);
            break;
        case 3:
            sprite.attributes = read(entry + 3, Access::SpriteAttribute);
            break;
        default:
        {
            // SIZE=1 ignora os dois bits baixos do nome; os quadrantes são A/B à esquerda, C/D à direita.
            const unsigned name = sprite.name & (sprite.size == 16 ? 0xfc : 0xff);
            const unsigned address = ((r[6] & 7) << 11) + name * 8 + sprite.row + (phase == 5 ? 16 : 0);
            const auto pattern = read(address, Access::SpritePattern);
            if (phase == 4)
                sprite.left = pattern;
            else
                sprite.right = pattern;
            break;
        }
        }
    }

    void TMS9918::clockSprites()
    {
        const unsigned dot = state_.dot;
        if (!dot)
        {
            if (!state_.line)
                recording_ = deferred_ != nullptr;
            state_.sprites = state_.nextSprites;
            state_.spriteCount = state_.nextSpriteCount;
        }
        // Coordenadas do diagrama de temporização convertidas: dot 0 = ciclo 63 (primeiro pixel ativo).
        // A seleção começa na margem anterior, continua durante a imagem e alimenta a linha seguinte.
        if (dot == DotsPerLine - SpriteMargin)
            prepareSpritePixels(state_.nextSprites, state_.nextSpriteCount);
        if (dot == 316)
        {
            state_.spriteTargetLine = (state_.line + 2) % LinesPerFrame;
            state_.selectedSprites = 0;
            state_.extraFetchIndex = 4;
            state_.extraFetchPhase = 0;
            state_.evaluatedSprites.fill({});
            state_.evaluationSpriteUnlimited = state_.spriteUnlimited;
            state_.spriteEvaluationStopped = state_.spriteTargetLine >= Height;
        }
        if (dot >= 316 && dot <= 330)
            evaluateSprite((dot - 316) / 2);
        else if (dot <= 240 && !(dot & 7))
        {
            // Os primeiros oito Y são consecutivos; os demais cedem um slot de cada quatro à CPU.
            const unsigned group = dot / 32, slot = dot % 32;
            if (slot != 24)
                evaluateSprite(8 + group * 3 + slot / 8);
        }

        clockExtraSprite();

        const unsigned target = (state_.line + 1) % LinesPerFrame;
        if (dot == 250)
        {
            state_.nextSprites = state_.evaluatedSprites;
            state_.nextSpriteCount = target < Height && state_.spriteTargetLine == target ? state_.selectedSprites : 0;
        }
        // Y/X/nome/cor/padrão esquerdo/direito são buscados separadamente, inclusive o segundo padrão de SIZE=0.
        // Cada dot tem no máximo uma busca física. Codifica índice * 8 + fase;
        // 255 marca os dots livres entre as buscas do terceiro sprite.
        constexpr std::uint8_t FetchSlot[29] = {
            0, 1, 2, 3, 4, 5, 8, 9, 10, 11, 12, 13,
            16, 17, 255, 255, 255, 255, 255, 18, 19, 20, 21,
            24, 25, 26, 27, 28, 29};
        if (dot >= 250 && dot <= 306 && spritesEnabled())
        {
            const auto slot = FetchSlot[(dot - 250) / 2];
            if (slot != 255 && (slot >> 3) < state_.nextSpriteCount)
                fetchSprite(state_.nextSprites[slot >> 3], slot & 7, target);
        }
    }

    void TMS9918::prepareSpritePixels(const std::array<Sprite, 32> &sprites, unsigned count)
    {
        // Os padrões já foram buscados no dot 306. O status só muda ao atingir cada dot.
        spritePixels_.fill(0);
        for (unsigned index = 0; index < count; ++index)
        {
            const auto &sprite = sprites[index];
            if (!sprite.visible)
                continue;
            const unsigned left = sprite.x + ((sprite.attributes & 0x80) ? 0 : SpriteMargin);
            for (unsigned column = 0; column < sprite.size; ++column)
            {
                const auto pattern = column < 8 ? sprite.left : sprite.right;
                if (!(pattern & (0x80 >> (column & 7))))
                    continue;
                for (unsigned i = 0; i < sprite.scale; ++i)
                {
                    auto &pixel = spritePixels_[left + column * sprite.scale + i];
                    // Bit 4 marca presença mesmo com cor zero. Bit 5 registra a sobreposição.
                    if (pixel)
                        pixel |= 0x20;
                    if (!recording_ && !(pixel & 15))
                        pixel |= sprite.attributes & 15;
                    pixel |= 0x10;
                }
            }
        }
    }

    // Caminho excepcional para snapshots, filtros de CPU e troca de renderizador.
    void TMS9918::Raster::compose(std::uint8_t *rgba, unsigned pixels) const
    {
        for (unsigned i = 0; i < pixels; ++i)
        {
            const auto cell = words[i];
            unsigned color = (cell >> 20) & 15;
            if (cell & (1u << 24))
            {
                const auto x = (cell >> 16) & 7;
                const bool ink = cell & (1u << 19) ? x < 4 : (cell & (128u >> x)) != 0;
                if (const auto tile = (cell >> (ink ? 12 : 8)) & 15)
                    color = tile;
            }
            if (cell & (1u << 25))
            {
                const auto base = Width * Height + (i / Width) * SpriteStride;
                for (unsigned n = 0; n < words[base]; ++n)
                {
                    const auto sprite = words[base + 1 + 2 * n];
                    const auto ink = (sprite >> 8) & 15;
                    if (!(sprite & (1u << 16)) || !ink)
                        continue;
                    const auto dx = i % Width + ((sprite & 0x8000) ? 32u : 0u) - (sprite & 255);
                    const auto bit = dx >> ((sprite >> 18) & 1);
                    if (bit < ((sprite & (1u << 17)) ? 16u : 8u) &&
                        (words[base + 2 + 2 * n] & (0x8000u >> bit)))
                    {
                        color = ink;
                        break;
                    }
                }
            }
            std::memcpy(rgba + i * 4, Palette[color], 4);
        }
    }

    void TMS9918::snapshotImages(State &snapshot) const
    {
        if (deferred_)
            for (unsigned i = 0; i < 2; ++i)
            {
                const auto pixels = i == state_.drawingImage && recording_ && state_.line < Height
                                        ? state_.line * Width + (state_.dot < Width ? state_.dot : Width)
                                        : recorded_[i];
                (*deferred_)[i].compose(snapshot.images[i].data(), pixels);
            }
    }

    void TMS9918::deferComposition(bool enabled)
    {
        if (enabled == bool(deferred_))
            return;
        if (enabled)
            deferred_ = std::make_unique<std::array<Raster, 2>>();
        else
        {
            snapshotImages(state_);
            deferred_.reset();
        }
        recording_ = skipRaster_ = false;
        recorded_.fill(0);
        if (!enabled)
        {
            if (state_.dot == 0 || state_.dot >= DotsPerLine - SpriteMargin)
                prepareSpritePixels(state_.nextSprites, state_.nextSpriteCount);
            else
                prepareSpritePixels(state_.sprites, state_.spriteCount);
        }
    }

    const TMS9918::Raster *TMS9918::completedRaster() const
    {
        const auto i = state_.drawingImage ^ 1;
        return deferred_ && recorded_[i] == Width * Height ? &(*deferred_)[i] : nullptr;
    }

    void TMS9918::recordPixel(Raster &raster, bool sprites)
    {
        const unsigned x = state_.dot, y = state_.line;
        auto &words = raster.words;
        if (!x)
        {
            unsigned pos = Width * Height + y * Raster::SpriteStride;
            words[pos++] = state_.spriteCount;
            for (unsigned i = 0; i < state_.spriteCount; ++i)
            {
                const auto &s = state_.sprites[i];
                words[pos++] = s.x | (s.attributes << 8) | (unsigned(s.visible) << 16) |
                               (unsigned(s.size == 16) << 17) | (unsigned(s.scale == 2) << 18);
                words[pos++] = (s.left << 8) | s.right;
            }
        }
        // Latches já buscados pelo chip, antes de selecionar bits, cores e prioridade.
        const unsigned colors = state_.outputMode == 1 ? state_.registers[7] : state_.colors;
        const bool tiles = renderTiles_ && (state_.registers[1] & 0x40) && state_.outputValid;
        words[y * Width + x] = state_.pattern | (colors << 8) | (((x - state_.outputStart) & 7) << 16) |
                               (unsigned(state_.outputMode == 4) << 19) | ((state_.registers[7] & 15) << 20) |
                               (unsigned(tiles) << 24) | (unsigned(renderSprites_ && sprites) << 25);
    }

    void TMS9918::drawPixel()
    {
        const auto backdrop = state_.registers[7] & 15;
        latchBackground();
        if (recording_)
        {
            const bool sprites = spritesEnabled();
            recordPixel((*deferred_)[state_.drawingImage], sprites);
            if (sprites)
                state_.status |= spritePixels_[SpriteMargin + state_.dot] & 0x20;
            return;
        }
        const auto background = backgroundColor();
        unsigned color = (state_.registers[1] & 0x40) && renderTiles_ ? background : backdrop;
        if (!color)
            color = backdrop;
        if (spritesEnabled())
        {
            const auto sprite = spritePixels_[SpriteMargin + state_.dot];
            state_.status |= sprite & 0x20;
            if ((sprite & 15) && renderSprites_)
                color = sprite & 15;
        }
        auto &image = state_.images[state_.drawingImage];
        const unsigned offset = (state_.line * Width + state_.dot) * 4;
        std::memcpy(&image[offset], Palette[color], 4);
    }

    void TMS9918::tick()
    {
        ++state_.masterTicks;
        if (state_.cpuAccessDelay)
            --state_.cpuAccessDelay;
        state_.masterPhase ^= 1;
        if (!state_.masterPhase)
            clockDot();
    }

    void TMS9918::clockDot()
    {
        clockMemory();
        if (state_.line < Height && state_.dot < Width)
        {
            if (!skipRaster_)
                drawPixel();
            else
            {
                // A CPU pode ler o status em qualquer dot. Preserve também as
                // últimas células de texto (240) e gráficos (248) da linha.
                if ((spritePixels_[SpriteMargin + state_.dot] & 0x20) && spritesEnabled())
                    state_.status |= 0x20;
                if (state_.dot >= 240)
                    latchBackground();
            }
        }
        else if (spritesEnabled() && !(state_.status & 0x20))
        {
            // O manual da TI inclui coincidências fora da tela. Os dots de borda usam os
            // mesmos bancos já buscados, sem produzir pixels nem ocupar slots extras de VRAM.
            if (state_.line < Height && state_.dot >= Width && state_.dot <= Width + 30)
                state_.status |= spritePixels_[SpriteMargin + state_.dot] & 0x20;
            else if (state_.dot >= DotsPerLine - SpriteMargin && (state_.line + 1) % LinesPerFrame < Height)
                state_.status |= spritePixels_[state_.dot + SpriteMargin - DotsPerLine] & 0x20;
        }
        if (++state_.dot == DotsPerLine)
        {
            state_.dot = 0;
            if (++state_.line == Height)
            {
                // Publica um quadro estável antes de iniciar a próxima área ativa.
                state_.status |= 0x80;
                if (!skipRaster_)
                {
                    recorded_[state_.drawingImage] = recording_ ? Width * Height : 0;
                    state_.drawingImage ^= 1;
                    recorded_[state_.drawingImage] = 0;
                }
                skipRaster_ = false;
                ++state_.completedFrames;
            }
            else if (state_.line == LinesPerFrame)
                state_.line = 0;
        }
    }

    void TMS9918::runMasterTicks(std::uint64_t count)
    {
        // A preparação da porta pode terminar em qualquer meio dot, antes da arbitragem.
        while (count && state_.cpuAccessDelay)
        {
            tick();
            --count;
        }
        state_.masterTicks += count;
        auto dots = (count >> 1) + (count & state_.masterPhase);
        state_.masterPhase ^= count & 1u;
        while (dots--)
            clockDot();
    }

    void TMS9918::validateSnapshot(const State &state) const
    {
        if (state.address >= 0x4000 || state.dot >= DotsPerLine || state.line >= LinesPerFrame || state.masterPhase > 1 ||
            state.drawingImage > 1)
            throw std::invalid_argument("Invalid TMS9918 state.");
        if (state.selectedSprites > 32 || state.nextSpriteCount > 32 || state.spriteCount > 32 || state.extraFetchIndex < 4 ||
            state.extraFetchIndex > 32 || state.extraFetchPhase > 5 || state.spriteTargetLine >= LinesPerFrame)
            throw std::invalid_argument("Invalid TMS9918 sprite pipeline state.");
        for (const auto *bank : {&state.evaluatedSprites, &state.nextSprites, &state.sprites})
            for (const auto &sprite : *bank)
                if (sprite.index > 31 || sprite.row > 15 || (sprite.size != 8 && sprite.size != 16) ||
                    (sprite.scale != 1 && sprite.scale != 2))
                    throw std::invalid_argument("Invalid TMS9918 sprite fetch state.");
        if (state.cpuAccessDelay > CPUAccessDelay || state.refreshRow > 127 || state.accessAddress >= 0x4000 ||
            static_cast<unsigned>(state.access) > static_cast<unsigned>(Access::SpritePattern))
            throw std::invalid_argument("Invalid TMS9918 memory sequencer state.");
        if (state.outputLine >= LinesPerFrame || (state.outputWidth != 0 && state.outputWidth != 6 && state.outputWidth != 8) ||
            state.outputStart + state.outputWidth > Width ||
            (state.outputValid &&
             (!state.outputWidth || (state.outputMode != 0 && state.outputMode != 1 && state.outputMode != 2 && state.outputMode != 4))))
            throw std::invalid_argument("Invalid TMS9918 background output latch.");
        for (const auto &cell : state.background)
            if (cell.line >= LinesPerFrame || cell.column > 39 || cell.mode > 7)
                throw std::invalid_argument("Invalid TMS9918 background fetch state.");
    }

    void TMS9918::restore(const State &state)
    {
        validateSnapshot(state);
        recorded_.fill(0);
        recording_ = skipRaster_ = false; // O histórico anterior ao snapshot não está disponível.
        state_ = state;
        // No dot zero o banco seguinte ainda vai ser transferido para a linha ativa.
        if (state_.dot == 0 || state_.dot >= DotsPerLine - SpriteMargin)
            prepareSpritePixels(state_.nextSprites, state_.nextSpriteCount);
        else
            prepareSpritePixels(state_.sprites, state_.spriteCount);
    }

    VideoFrame TMS9918::frame() const
    {
        if (const auto *raster = completedRaster())
        {
            if (!cpuFrame_)
                cpuFrame_ = std::make_unique<std::array<std::uint8_t, FrameBytes>>();
            raster->compose(cpuFrame_->data(), Width * Height);
            return {cpuFrame_->data(), Width, Height, Width * 4, state_.completedFrames};
        }
        return {state_.images[state_.drawingImage ^ 1].data(), Width, Height, Width * 4, state_.completedFrames};
    }
}