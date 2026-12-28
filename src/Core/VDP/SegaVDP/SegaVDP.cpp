#include "SegaVDP.h"
#include <cstring>
#include <stdexcept>

namespace R2SEGA8::Core
{
    namespace
    {
        // Equivalentes na CRAM da paleta fixa medida no VDP 315-5124.
        constexpr std::array<std::uint8_t, 16> smsLegacyPalette = {
            0x00, 0x00, 0x08, 0x0c, 0x10, 0x30, 0x01, 0x3c,
            0x02, 0x03, 0x05, 0x0f, 0x04, 0x33, 0x15, 0x3f};
        constexpr unsigned legacySpriteLimit = 4;
        constexpr unsigned smsCollisionDelay = 10;
        // Cada bit opaco ocupa um ou dois dots, em ordem de exibição.
        constexpr auto coverage = []
        {
            std::array<std::array<std::uint16_t, 256>, 2> table{};
            for (unsigned n = 0; n < 256; ++n)
                for (unsigned bit = 0; bit < 8; ++bit)
                    if (n & (128u >> bit))
                    {
                        table[0][n] |= 1u << bit;
                        table[1][n] |= 3u << (bit * 2);
                    }
            return table;
        }();
        // Formato compartilhado com o shader: cabeçalho, CRAM, 32 tiles + divisão em x=192,
        // depois até 64 sprites com posição, escala e os quatro planos originais.
        constexpr unsigned compactFlag = VideoRaster::Compact;
        constexpr unsigned tilesOffset = VideoRaster::Tiles, spritesOffset = VideoRaster::Sprites;
        static_assert(spritesOffset + 64 * 2 <= SegaVDP::Width);

        unsigned lineSample(const std::uint32_t *line, unsigned x)
        {
            const unsigned header = line[0];
            if (!(header & compactFlag))
                return line[x];
            if ((header & 8) && x < 8)
                return (header >> 4) & 4095;
            const unsigned fine = header & 7;
            unsigned index = 0;
            bool priority = false;
            if (x >= fine)
            {
                const unsigned offset = x - fine;
                const unsigned tile = x >= 192 && offset < 192 ? 32 : offset / 8;
                const auto *pair = line + tilesOffset + tile * 2;
                const unsigned column = (offset & 7) ^ ((pair[1] & 512) ? 0 : 7);
                const unsigned ink = (pair[0] >> (column * 4)) & 15;
                index = ((pair[1] >> 7) & 16) | ink;
                priority = ink && (pair[1] & 4096);
            }
            const auto color = [&](unsigned entry)
            {
                return (line[1 + entry / 2] >> ((entry & 1) * 16)) & 4095;
            };
            unsigned sample = color(index) | 0x4000000u | (priority ? 0x2000000u : 0u);
            for (unsigned i = 0; i < ((header >> 16) & 127); ++i)
            {
                const auto *pair = line + spritesOffset + i * 2;
                const unsigned bit = (x + 32 - (pair[0] & 511)) >> (pair[0] >> 9);
                if (bit >= 8)
                    continue;
                const auto planes = pair[1] >> (7 - bit);
                const auto ink = (planes & 1) | ((planes >> 7) & 2) |
                                 ((planes >> 14) & 4) | ((planes >> 21) & 8);
                if (ink)
                {
                    sample |= 0x1000000u | (color(16 + ink) << 12);
                    break;
                }
            }
            return sample;
        }

        // Cada bit do plano contribui para um dos oito pixels de quatro bits.
        constexpr auto spreadPlane = []
        {
            std::array<std::uint32_t, 256> table{};
            for (unsigned byte = 0; byte < table.size(); ++byte)
                for (unsigned bit = 0; bit < 8; ++bit)
                    table[byte] |= ((byte >> bit) & 1u) << (bit * 4);
            return table;
        }();
    }

    void SegaVDP::updatePattern(unsigned address, std::uint8_t value)
    {
        const unsigned plane = address & 3;
        auto &row = patternRows_[address >> 2];
        row = (row & ~(0x11111111u << plane)) | (spreadPlane[value] << plane);
    }

    void SegaVDP::updateColor(unsigned index)
    {
        if (model_ == Model::GameGear)
        {
            const auto low = gameGearCram_[index * 2], high = gameGearCram_[index * 2 + 1];
            rasterColors_[index] = low | (high << 8);
            palette_[index] = {std::uint8_t((low & 15) * 17), std::uint8_t((low >> 4) * 17),
                               std::uint8_t(high * 17), 255};
        }
        else
        {
            const auto color = index < 32 ? state_.cram[index] : smsLegacyPalette[index - 32];
            // Expande cada canal de 2 para 4 bits sem alterar a cor do SMS.
            rasterColors_[index] = ((color & 3) | ((color & 12) << 2) | ((color & 48) << 4)) * 5;
            palette_[index] = {std::uint8_t((color & 3) * 85), std::uint8_t(((color >> 2) & 3) * 85),
                               std::uint8_t(((color >> 4) & 3) * 85), 255};
        }
    }

    void SegaVDP::prepareBackgroundLine()
    {
        const auto &r = state_.registers;
        const unsigned y = state_.line;
        scrollX_ = (r[0] & 0x40) && y < 16 ? 0 : state_.horizontalScroll;
        const bool extended = activeLines_ == 224;
        const unsigned base = extended ? ((r[2] & 0x0c) << 10) + 0x700 : (r[2] & 0x0e) << 10;
        const unsigned mask = model_ != Model::MasterSystem ? 0x3fff : 0x3bff | ((r[2] & 1) << 10);
        // R0 pode fixar as oito colunas da direita.
        const auto row = [&](unsigned tileY)
        {
            return BackgroundRow{(base + (tileY / 8) * 64) & mask, tileY & 7};
        };
        backgroundRows_[0] = row((y + state_.verticalScroll) % (extended ? 256 : 224));
        backgroundRows_[1] = (r[0] & 0x80) ? row(y) : backgroundRows_[0];
    }

    void SegaVDP::updateTableMasks()
    {
        const auto &r = state_.registers;
        const bool sms1 = model_ == Model::MasterSystem;
        // Cada linha decodificada corresponde a quatro bytes da VRAM.
        lowPlaneMask_ = (!sms1 ? 0x3fff : 0x003f | (r[3] << 6)) >> 2;
        highPlaneMask_ = (!sms1 ? 0x3fff : 0x07ff | ((r[4] & 7) << 11)) >> 2;
    }

    void SegaVDP::updateDisplayMode()
    {
        const bool mode4 = (state_.registers[0] & 4) != 0;
        const bool legacy = legacyGraphics();
        // M4 + M2 + M1, com M3 desligado. O LCD continua exibindo 160 x 144.
        const bool extended = (model_ == Model::GameGear || model_ == Model::MasterSystem2) &&
                              (state_.registers[0] & 6) == 6 &&
                              (state_.registers[1] & 0x18) == 0x10;
        const unsigned lines = extended ? 224 : Height;
        if (recording_ && lines != activeLines_)
        {
            // A origem da imagem mudou no meio do quadro. Termine este quadro na CPU.
            materialize(state_.drawingImage, images_[state_.drawingImage]);
            recorded_[state_.drawingImage] = false;
            recording_ = compact_ = false;
        }
        activeLines_ = lines;
        paletteBase_ = legacy && model_ != Model::GameGear ? 32 : 16;
        if (!(state_.registers[1] & 0x40) || !(legacy || mode4))
            firstVisibleDot_ = Width;
        else
            firstVisibleDot_ = mode4 && (state_.registers[0] & 0x20) ? 8 : 0;
    }

    void SegaVDP::rebuildVideoTables()
    {
        updateDisplayMode();
        updateTableMasks();
        prepareBackgroundLine();
        for (unsigned i = 0; i < (model_ == Model::GameGear ? 32u : palette_.size()); ++i)
            updateColor(i);
    }

    void SegaVDP::deferComposition(bool enabled)
    {
        if (enabled == deferred())
            return;
        if (enabled)
            deferred_ = std::make_unique<std::array<VideoRaster, 2>>();
        else
        {
            for (unsigned i = 0; i < 2; ++i)
                materialize(i, images_[i]);
            const bool rebuild = compact_ || skipRaster_;
            deferred_.reset();
            compact_ = skipRaster_ = false;
            if (rebuild)
                prepareSpritePixels();
        }
        recording_ = skipRaster_ = compact_ = false;
        recorded_.fill(false);
    }

    const VideoRaster *SegaVDP::completedRaster() const
    {
        const auto i = state_.drawingImage ^ 1;
        return recorded_[i] ? &(*deferred_)[i] : nullptr;
    }

    // Reconstrói RGBA somente para snapshots e consumidores que pedem a imagem na CPU.
    void SegaVDP::materialize(unsigned index, Image &image) const
    {
        const bool current = recording_ && index == state_.drawingImage;
        const unsigned y = rasterY();
        const unsigned end = !current || state_.line < (activeLines_ - Height) / 2 ? 0 : y >= Height ? Width * Height
                                                                                                     : y * Width + (state_.dot < Width ? state_.dot : Width);
        const unsigned count = recorded_[index] ? Width * Height : end;
        for (unsigned i = 0; i < count; ++i)
        {
            const auto *line = current && i < end && i / Width == y && state_.dot < Width
                                   ? rasterLine_.data()
                                   : (*deferred_)[index].words.data() + i / Width * Width;
            const auto cell = lineSample(line, i % Width);
            const auto rgb = (cell & 0x3000000u) == 0x1000000u ? cell >> 12 : cell;
            if (filters_)
            {
                auto &frame = filters_->frames[index];
                frame.scroll[i / Width] = (*deferred_)[index].scroll[i / Width];
                auto &sample = frame.samples[i];
                sample = {};
                if (cell & 0x4000000u)
                {
                    const auto rgba = [](unsigned value)
                    {
                        const std::uint8_t bytes[] = {std::uint8_t((value & 15) * 17), std::uint8_t(((value >> 4) & 15) * 17),
                                                      std::uint8_t(((value >> 8) & 15) * 17), 255};
                        std::uint32_t result;
                        std::memcpy(&result, bytes, 4);
                        return result;
                    };
                    sample.background = rgba(cell);
                    if (cell & 0x1000000u)
                        sample.sprite = rgba(cell >> 12);
                    sample.priority = (cell & 0x2000000u) != 0;
                }
            }
            image[i * 4] = (rgb & 15) * 17;
            image[i * 4 + 1] = ((rgb >> 4) & 15) * 17;
            image[i * 4 + 2] = ((rgb >> 8) & 15) * 17;
            image[i * 4 + 3] = 255;
        }
    }

    void SegaVDP::snapshot(Snapshot &s, bool rewind) const
    {
        s.chip = state_;
        s.selectedSprites = selectedSprites_;
        s.selectedSpriteCount = selectedSpriteCount_;
        s.selectedSpriteOverflow = selectedSpriteOverflow_;
        s.spriteSelectionValid = spriteSelectionValid_;
        s.sprites = sprites_;
        s.spriteCount = spriteCount_;
        s.hardwareSpriteCount = hardwareSpriteCount_;
        s.images = images_;
        for (unsigned i = 0; i < 2; ++i)
            materialize(i, s.images[i]);
        // O histórico mostra quadros prontos. Os slots em disco mantêm a imagem original.
        if (rewind && filters_)
            s.images[state_.drawingImage ^ 1] = presentedImage(&s.images[state_.drawingImage ^ 1]);
        s.gameGearCram = gameGearCram_;
        s.gameGearCramLatch = gameGearCramLatch_;
        s.blankStart = blankStart_;
        s.refreshCollisionPending = refreshCollisionPending_;
        s.phaserPulse = phaserPulse_;
        s.phaserLatch = phaserLatch_;
        s.phaserLatchPending = phaserLatchPending_;
    }

    void SegaVDP::validateSnapshot(const Snapshot &s) const
    {
        if (s.chip.address >= 0x4000 || s.chip.accessAddress >= 0x4000 || s.chip.code > 3 || s.chip.dot >= DotsPerLine ||
            s.chip.line >= linesPerFrame() || s.chip.masterPhase > 1 || s.chip.drawingImage > 1 ||
            s.selectedSpriteCount > 64 || s.spriteCount > 64 || s.hardwareSpriteCount > 8 ||
            s.hardwareSpriteCount > s.spriteCount || s.blankStart > Height || s.phaserPulse > PhaserPulseDots)
            throw std::invalid_argument("Invalid Sega VDP state.");
        for (const auto &tile : s.chip.tiles)
            if (tile.pattern >= patternRows_.size())
                throw std::invalid_argument("Invalid VDP tile fetch.");
        for (const auto &sprite : s.chip.fetchedSprites)
            if (sprite.address > 0x3ffc)
                throw std::invalid_argument("Invalid VDP sprite fetch.");
        for (const auto &sprite : s.selectedSprites)
            if (sprite.index >= 64 || sprite.row >= 32)
                throw std::invalid_argument("Invalid Sega VDP sprite selection.");
        for (const auto &sprite : s.sprites)
            if (sprite.x < -32 || sprite.x >= static_cast<int>(Width))
                throw std::invalid_argument("Invalid Sega VDP sprite position.");
        if (model_ == Model::GameGear)
            for (std::size_t i = 1; i < s.gameGearCram.size(); i += 2)
                if (s.gameGearCram[i] > 15)
                    throw std::invalid_argument("Invalid Game Gear palette state.");
    }

    void SegaVDP::restore(const Snapshot &s)
    {
        validateSnapshot(s);
        state_ = s.chip;
        for (unsigned i = 0; i < patternRows_.size(); ++i)
        {
            const auto *planes = state_.vram.data() + i * 4;
            patternRows_[i] = spreadPlane[planes[0]] | (spreadPlane[planes[1]] << 1) |
                              (spreadPlane[planes[2]] << 2) | (spreadPlane[planes[3]] << 3);
        }
        selectedSprites_ = s.selectedSprites;
        selectedSpriteCount_ = s.selectedSpriteCount;
        selectedSpriteOverflow_ = s.selectedSpriteOverflow;
        spriteSelectionValid_ = s.spriteSelectionValid;
        sprites_ = s.sprites;
        spriteCount_ = s.spriteCount;
        hardwareSpriteCount_ = s.hardwareSpriteCount;
        images_ = s.images;
        recorded_.fill(false);
        recording_ = skipRaster_ = compact_ = false;
        if (filters_)
        {
            for (auto &frame : filters_->frames)
                frame.samples.fill({});
            filters_->cached = false;
        }
        gameGearCram_ = s.gameGearCram;
        gameGearCramLatch_ = s.gameGearCramLatch;
        rebuildVideoTables();
        blankStart_ = s.blankStart;
        refreshCollisionPending_ = s.refreshCollisionPending;
        phaserPulse_ = s.phaserPulse;
        phaserLatch_ = s.phaserLatch;
        phaserLatchPending_ = s.phaserLatchPending;
        prepareSpritePixels();
    }

    bool SegaVDP::legacyGraphics() const
    {
        return !(state_.registers[0] & 0x04) && !(state_.registers[1] & 0x18);
    }

    unsigned SegaVDP::legacyBackgroundColor(unsigned x, unsigned y) const
    {
        const auto &r = state_.registers;
        const unsigned name = state_.vram[((r[2] & 15) << 10) + (y / 8) * 32 + x / 8];
        unsigned patternAddress, colorAddress;
        if (r[0] & 0x02)
        {
            // Graphics II usa um banco para cada faixa de 64 linhas e uma cor por linha do padrão.
            const unsigned offset = ((y & 0xc0) << 5) | (name << 3) | (y & 7);
            const bool sms = model_ == Model::MasterSystem;
            const unsigned patternMask = sms ? ((r[4] & 3) << 11) | 0x07ff : 0x1fff;
            const unsigned colorMask = sms ? ((r[3] & 0x7f) << 6) | 0x003f : 0x1fff;
            patternAddress = ((r[4] & 4) << 11) | (offset & patternMask);
            colorAddress = ((r[3] & 0x80) << 6) | (offset & colorMask);
        }
        else
        {
            patternAddress = ((r[4] & 7) << 11) + name * 8 + (y & 7);
            colorAddress = (r[3] << 6) + name / 8;
        }
        const auto pattern = state_.vram[patternAddress];
        const auto colors = state_.vram[colorAddress];
        return pattern & (0x80 >> (x & 7)) ? colors >> 4 : colors & 15;
    }

    void SegaVDP::selectSprites(unsigned line)
    {
        selectedSpriteCount_ = 0;
        selectedSpriteOverflow_ = false;
        spriteSelectionValid_ = true;
        const bool legacy = legacyGraphics();
        // A seleção continua com a tela apagada: o overflow independe de BLK.
        if (line >= activeLines_ || (!legacy && !(state_.registers[0] & 0x04)))
            return;
        const unsigned base = (state_.registers[5] & (legacy ? 0x7f : 0x7e)) << 7;
        const unsigned height = (state_.registers[1] & 2) ? 16 : 8;
        const unsigned scale = (state_.registers[1] & 1) ? 2 : 1;
        const unsigned entries = legacy ? 32 : 64;
        const unsigned limit = legacy ? legacySpriteLimit : 8;
        for (unsigned index = 0; index < entries; ++index)
        {
            const auto y = !legacy && state_.dot == Width ? state_.spriteY[index]
                                                          : state_.vram[base + index * (legacy ? 4 : 1)];
            if (y == 0xd0 && activeLines_ == Height)
                break;
            const unsigned row = (line - y - 1) & 0xff;
            if (row >= height * scale)
                continue;
            const SelectedSprite selected{static_cast<std::uint8_t>(index), static_cast<std::uint8_t>(row)};
            if (selectedSpriteCount_ == limit)
            {
                selectedSpriteOverflow_ = true;
                if (!spriteUnlimited_)
                {
                    if (legacy)
                        selectedSprites_[limit] = selected; // Índice do quinto sprite, sem desenhá-lo.
                    break;
                }
            }
            selectedSprites_[selectedSpriteCount_++] = selected;
        }
    }

    unsigned SegaVDP::spritePatternAddress(unsigned tile, unsigned row) const
    {
        tile |= (state_.registers[6] & 4) << 6;
        const unsigned mask = model_ != Model::MasterSystem ? 0x3fff : (0x27ff | ((state_.registers[6] & 3) << 11));
        return (tile * 32 + row * 4) & mask;
    }

    void SegaVDP::resumeSpriteEvaluation()
    {
        const auto &r = state_.registers;
        const unsigned start = blankStart_;
        blankStart_ = Height;

        // Modelo empírico do SMS1 (docs/Building.md). A reativação no início
        // da linha pode deixar dados repetidos da SAT no circuito de colisão.
        // Restringir à fase observada, sem ampliar a área de desenho/avaliação.
        if ((state_.line & 7) || start >= state_.line || !(r[5] & 1))
            return;
        const unsigned sat = (r[5] & 0x7e) << 7;
        // Hipótese para o bloco $80 do refresh: o byte +4 serve de Y e
        // a comparação na fase 3 seleciona uma fileira a cada oito linhas.
        constexpr unsigned index = 4;
        const unsigned y = state_.vram[sat + 0x80 + index];
        const unsigned row = (3u - y) & 7;
        const unsigned scan = y + row;
        if (scan < start || scan >= state_.line)
            return;
        const unsigned tile = state_.vram[sat + 0x80 + index * 2 + 1];
        const unsigned address = spritePatternAddress(tile, row);
        for (unsigned plane = 0; plane < 4; ++plane)
            if (state_.vram[address + plane])
                refreshCollisionPending_ = true;
    }

    void SegaVDP::fetchSprite(unsigned slot, unsigned phase)
    {
        if (slot >= selectedSpriteCount_)
            return;
        auto &fetch = state_.fetchedSprites[slot];
        if (phase == 0)
        {
            const auto &r = state_.registers;
            const auto &selected = selectedSprites_[slot];
            const unsigned base = ((r[5] & 0x7e) << 7) | ((model_ != Model::MasterSystem || (r[5] & 1)) ? 0x80 : 0);
            const unsigned attribute = base + selected.index * 2;
            fetch.x = state_.vram[attribute];
            const unsigned tile = state_.vram[attribute + 1] & ((r[1] & 2) ? 0xfe : 0xff);
            fetch.address = static_cast<std::uint16_t>(spritePatternAddress(tile, selected.row >> (r[1] & 1)));
        }
        else
        {
            const unsigned plane = phase == 1 ? 0 : 2;
            fetch.planes[plane] = state_.vram[fetch.address + plane];
            fetch.planes[plane + 1] = state_.vram[fetch.address + plane + 1];
        }
    }

    void SegaVDP::prepareSprites()
    {
        spriteCount_ = hardwareSpriteCount_ = 0;
        if (legacyGraphics())
        {
            prepareLegacySprites();
            prepareSpritePixels();
            return;
        }
        if (!(state_.registers[0] & 0x04))
        {
            prepareSpritePixels();
            return;
        }
        const unsigned base = (state_.registers[5] & 0x7e) << 7;
        const unsigned height = (state_.registers[1] & 2) ? 16 : 8;
        const unsigned scale = (state_.registers[1] & 1) ? 2 : 1;
        for (unsigned i = 0; i < selectedSpriteCount_; ++i)
        {
            if (state_.spritesFetched && i < 8)
            {
                const auto &fetch = state_.fetchedSprites[i];
                auto &sprite = sprites_[spriteCount_++];
                sprite.x = fetch.x - ((state_.registers[0] & 8) ? 8 : 0);
                sprite.planes = fetch.planes;
                continue;
            }
            const unsigned index = selectedSprites_[i].index;
            // No 315-5124, R5 bit 0 mascara A7 das leituras de X e padrão.
            const auto attribute = (base + ((model_ != Model::MasterSystem || (state_.registers[5] & 1)) ? 0x80 : 0) + index * 2) & 0x3fff;
            auto &sprite = sprites_[spriteCount_++];
            sprite.x = state_.vram[attribute] - ((state_.registers[0] & 8) ? 8 : 0);
            unsigned tile = state_.vram[(attribute + 1) & 0x3fff];
            if (height == 16)
                tile &= ~1u;
            const unsigned address = spritePatternAddress(tile, selectedSprites_[i].row / scale);
            for (unsigned plane = 0; plane < 4; ++plane)
                sprite.planes[plane] = state_.vram[(address + plane) & 0x3fff];
        }
        hardwareSpriteCount_ = spriteCount_ < 8 ? spriteCount_ : 8;
        // Perfil SMS1: os últimos quatro sprites selecionados só ampliam verticalmente.
        for (unsigned i = 0; i < spriteCount_; ++i)
            sprites_[i].doubleWidth = scale == 2 && (model_ != Model::MasterSystem || i >= 8 || i + 4 < hardwareSpriteCount_);
        prepareSpritePixels();
    }

    void SegaVDP::prepareLegacySprites()
    {
        const auto &r = state_.registers;
        const unsigned attributes = (r[5] & 0x7f) << 7;
        const unsigned patterns = (r[6] & 7) << 11;
        const bool large = (r[1] & 2) != 0;
        const unsigned scale = (r[1] & 1) ? 2 : 1;
        const auto halfWidth = static_cast<int>(8 * scale);
        for (unsigned i = 0; i < selectedSpriteCount_ && i < 32; ++i)
        {
            const auto &selection = selectedSprites_[i];
            const unsigned entry = attributes + (selection.index & 31) * 4;
            const auto flags = state_.vram[entry + 3];
            const unsigned color = flags & 15;
            if (!color)
                continue;
            int x = state_.vram[entry + 1] - ((flags & 0x80) ? 32 : 0);
            const unsigned name = state_.vram[entry + 2] & (large ? 0xfc : 0xff);
            const unsigned row = selection.row / scale;
            // Cada metade de oito pixels cabe no mesmo formato planar usado pelo Mode 4.
            for (unsigned half = 0; half < (large ? 2u : 1u) && x < static_cast<int>(Width); ++half, x += halfWidth)
            {
                const auto pattern = state_.vram[(patterns + name * 8 + row + half * 16) & 0x3fff];
                auto &sprite = sprites_[spriteCount_++];
                sprite.x = x;
                sprite.doubleWidth = scale == 2;
                for (unsigned plane = 0; plane < 4; ++plane)
                    sprite.planes[plane] = color & (1u << plane) ? pattern : 0;
                if (i < legacySpriteLimit)
                    ++hardwareSpriteCount_;
            }
        }
    }

    void SegaVDP::beginLine()
    {
        rasterLine_[0] = rasterFlags() | compactFlag | (scrollX_ & 7) |
                         firstVisibleDot_ | (rasterColors_[16 + (state_.registers[7] & 15)] << 4) |
                         (spriteCount_ << 16);
        std::memcpy(&rasterLine_[1], rasterColors_.data(), 32 * sizeof(rasterColors_[0]));
        for (unsigned i = 0; i < spriteCount_; ++i)
        {
            const auto &sprite = sprites_[i];
            auto *pair = &rasterLine_[spritesOffset + i * 2];
            pair[0] = (sprite.x + 32) | (sprite.doubleWidth << 9);
            std::memcpy(pair + 1, sprite.planes.data(), 4);
        }
    }

    void SegaVDP::recordTile(unsigned x)
    {
        const unsigned offset = x - (scrollX_ & 7);
        const auto &tile = state_.tiles[(offset / 8) & 3];
        const unsigned slot = x == 192 && offset < 192 ? 32 : offset / 8;
        rasterLine_[tilesOffset + slot * 2] = tile.pixels;
        rasterLine_[tilesOffset + slot * 2 + 1] = tile.entry;
    }

    // Uma escrita no meio da linha só altera os dots seguintes.
    void SegaVDP::expandLine()
    {
        if (!compact_)
            return;
        const auto saved = rasterLine_;
        for (unsigned x = 0; x < state_.dot; ++x)
            rasterLine_[x] = rasterFlags() | lineSample(saved.data(), x);
        compact_ = false;
        prepareSpritePixels();
    }

    void SegaVDP::prepareCollisionMasks()
    {
        // Para o latch basta saber se pelo menos um plano é opaco em cada posição.
        std::array<unsigned, 9> occupied{};
        for (unsigned i = 0; i < hardwareSpriteCount_; ++i)
        {
            const auto &s = sprites_[i];
            const auto &p = s.planes;
            unsigned mask = coverage[s.doubleWidth][p[0] | p[1] | p[2] | p[3]];
            if (!mask)
                continue;
            if (s.x < 0)
                mask = s.x <= -16 ? 0 : mask >> -s.x;
            const unsigned x = s.x < 0 ? 0 : s.x;
            const unsigned slot = x / 32;
            const auto shifted = std::uint64_t(mask) << (x & 31);
            const auto prev = occupied[slot] | (std::uint64_t(occupied[slot + 1]) << 32);
            unsigned overlap = (prev >> (x & 31)) & mask;
            occupied[slot] |= static_cast<unsigned>(shifted);
            occupied[slot + 1] |= static_cast<unsigned>(shifted >> 32);
            for (unsigned pos = x; overlap && pos < Width; ++pos, overlap >>= 1)
                if (overlap & 1)
                    spriteOverlaps_[pos] = 2;
        }
    }

    void SegaVDP::prepareSpritePixels()
    {
        spriteOverlaps_.fill(0);
        if (compact_ || (skipRaster_ && (phaserX_ < 0 || phaserY_ < 0)))
        {
            prepareCollisionMasks();
            return;
        }
        spritePixels_.fill(0);
        for (unsigned i = 0; i < spriteCount_; ++i)
        {
            const auto &sprite = sprites_[i];
            const auto &p = sprite.planes;
            const auto pixels = spreadPlane[p[0]] | (spreadPlane[p[1]] << 1) |
                                (spreadPlane[p[2]] << 2) | (spreadPlane[p[3]] << 3);
            if (!pixels)
                continue;
            const unsigned width = sprite.doubleWidth ? 16 : 8;
            for (unsigned offset = 0; offset < width; ++offset)
            {
                const int x = sprite.x + static_cast<int>(offset);
                if (x < 0 || x >= static_cast<int>(Width))
                    continue;
                const unsigned bit = 7 - offset / (sprite.doubleWidth ? 2 : 1);
                const unsigned color = (pixels >> (bit * 4)) & 15;
                if (!color)
                    continue;
                if (!spritePixels_[x])
                    spritePixels_[x] = static_cast<std::uint8_t>(color);
                if (i < hardwareSpriteCount_ && spriteOverlaps_[x] < 2)
                    ++spriteOverlaps_[x];
            }
        }
    }

    inline void SegaVDP::fetchTile(unsigned column, unsigned phase, bool locked)
    {
        auto &tile = state_.tiles[column & 3];
        if (!phase)
        {
            const auto &line = backgroundRows_[locked || column >= 24];
            const unsigned address = line.nameAddress + ((column - (scrollX_ >> 3)) & 31) * 2;
            tile.entry = state_.vram[address] | (state_.vram[address + 1] << 8);
            const unsigned row = (tile.entry & 0x0400) ? 7 - line.row : line.row;
            tile.pattern = static_cast<std::uint16_t>((tile.entry & 0x1ff) * 8 + row);
        }
        else if (phase == 4)
            tile.pixels = patternRows_[tile.pattern & lowPlaneMask_] & 0x33333333u;
        else
            tile.pixels |= patternRows_[tile.pattern & highPlaneMask_] & 0xccccccccu;
    }

    inline void SegaVDP::clockEvenDot()
    {
        if (state_.line < activeLines_ || state_.line + 1u == linesPerFrame() ||
            (state_.line + 2u == linesPerFrame() && state_.dot >= 318))
            clockMode4();
        else if (state_.accessPending)
            serviceVRAM();
    }

    inline void SegaVDP::clockMode4()
    {
        // Origem no primeiro pixel ativo. As buscas do fundo adiantam oito dots.
        const unsigned dot = state_.dot;
        const unsigned sat = (state_.registers[5] & 0x7e) << 7;
        if (dot < 248)
        {
            if ((dot & 7) != 2)
            {
                if (state_.line < activeLines_)
                    fetchTile(1 + dot / 8, dot & 7);
            }
            else if ((dot & 31) != 26)
            {
                const unsigned index = 16 + (dot / 32) * 6 + ((dot & 31) / 8) * 2;
                state_.spriteY[index] = state_.vram[sat + index];
                state_.spriteY[index + 1] = state_.vram[sat + index + 1];
            }
            else if (state_.accessPending)
                serviceVRAM();
        }
        else if (dot >= 318 && dot < 334)
        {
            const unsigned index = dot - 318;
            state_.spriteY[index] = state_.vram[sat + index];
            state_.spriteY[index + 1] = state_.vram[sat + index + 1];
        }
        else if ((dot >= 256 && dot < 280) || (dot >= 290 && dot < 314))
        {
            // Dois grupos de quatro. Cada par lê X/nome, depois os planos 0/1 e 2/3.
            const unsigned offset = dot < 280 ? dot - 256 : dot - 290;
            const unsigned pair = (dot < 280 ? 0 : 4) + (offset / 12) * 2;
            const unsigned step = (offset % 12) / 2;
            const unsigned slot = pair + (step == 1 || step >= 4);
            fetchSprite(slot, step < 2 ? 0 : 1 + (step & 1));
            if (dot == 312)
                state_.spritesFetched = true;
        }
        else if (state_.accessPending && (dot < 334 || dot == 336))
            serviceVRAM();
    }

    template <bool Deferred>
    void SegaVDP::drawPixel()
    {
        // Apenas o Game Gear recorta o modo estendido para a janela central.
        const unsigned x = state_.dot, y = rasterY();
        if (y >= outputHeight())
            return;
        const bool phaser = phaserX_ >= 0 && phaserY_ >= 0;
        const bool visible = x >= firstVisibleDot_;
        const bool mode4 = (state_.registers[0] & 4) != 0;
        unsigned paletteIndex = paletteBase_ + (state_.registers[7] & 15);
        bool backgroundPriority = false;
        if (visible && renderTiles_ && mode4)
        {
            // O scroll fino deixa uma faixa inicial na cor zero da paleta de fundo.
            if (x < (scrollX_ & 7))
                paletteIndex = 0;
            else
            {
                const unsigned tileX = (x - scrollX_) & 0xff;
                const auto &tile = state_.tiles[((x - (scrollX_ & 7)) / 8) & 3];
                const auto entry = tile.entry;
                const unsigned column = (entry & 0x0200) ? tileX & 7 : 7 - (tileX & 7);
                const unsigned color = (tile.pixels >> (column * 4)) & 15;
                paletteIndex = ((entry & 0x0800) ? 16 : 0) + color;
                backgroundPriority = (entry & 0x1000) && color;
            }
        }
        else if (visible && renderTiles_)
        {
            const auto color = legacyBackgroundColor(x, state_.line);
            if (color)
                paletteIndex = paletteBase_ + color;
        }
        const unsigned sprite = visible && renderSprites_ ? spritePixels_[x] : 0;
        if (Deferred && recording_)
        {
            // A cor preta também pode ser opaca. O bit 24 indica presença, o 25 prioridade.
            rasterLine_[x] =
                rasterFlags() | rasterColors_[paletteIndex] |
                (sprite ? 0x1000000u | (rasterColors_[paletteBase_ + sprite] << 12) : 0u) |
                (backgroundPriority ? 0x2000000u : 0u) |
                (visible && mode4 && renderTiles_ ? 0x4000000u : 0u);
            if (!phaser)
                return;
        }
        if (filters_)
        {
            auto &frame = filters_->frames[state_.drawingImage];
            if (x == 0)
                frame.scroll[y] = scrollX_;
            auto &sample = frame.samples[y * Width + x];
            sample = {};
            if (visible && mode4 && renderTiles_)
            {
                std::memcpy(&sample.background, palette_[paletteIndex].data(), 4);
                if (sprite)
                    std::memcpy(&sample.sprite, palette_[paletteBase_ + sprite].data(), 4);
                sample.priority = backgroundPriority;
            }
        }
        if (sprite && !backgroundPriority)
            paletteIndex = paletteBase_ + sprite;
        auto &image = images_[state_.drawingImage];
        const auto offset = (y * Width + x) * 4;
        const auto &rgba = palette_[paletteIndex];
        std::memcpy(&image[offset], rgba.data(), rgba.size());
        if (phaserX_ < 0 || phaserY_ < 0)
            return;
        const int dx = static_cast<int>(x) - phaserX_, dy = static_cast<int>(y) - phaserY_;
        if (dx < -5 || dx > 5 || dy < -5 || dy > 5 || dx * dx + dy * dy > 25)
            return;
        if (rgba[0] * 299 + rgba[1] * 587 + rgba[2] * 114 < 160000)
            return;
        if (!lightPhaserLight())
        {
            // O sinal óptico chega depois do pixel; jogos calibram o contador
            // incluindo esse atraso e o deslocamento horizontal do vídeo.
            phaserLatch_ = static_cast<std::uint8_t>(horizontalCounter() + 0x16);
            phaserLatchPending_ = true;
        }
        // Persiste por parte da linha, como o sensor, para que o Z80 consiga
        // amostrar o pulso entre leituras consecutivas da porta TH.
        phaserPulse_ = PhaserPulseDots;
    }

    void SegaVDP::detectSpriteCollision(unsigned x)
    {
        if (spriteOverlaps_[x] > 1 && x >= firstVisibleDot_)
            state_.status |= 0x20;
    }

    void SegaVDP::runMasterTicks(unsigned count)
    {
        // Cada par de ticks completa um dot. Um tick ímpar só completa
        // outro dot se já havia meio dot pendente. Evita somar 1 a UINT_MAX.
        unsigned dots = (count >> 1) + (count & state_.masterPhase);
        state_.masterPhase ^= count & 1u;
        // Cada T-state avança um ou dois dots. Antes de x=256 no VBlank não há
        // eventos, salvo acessos pendentes e as buscas da última linha.
        const unsigned x = state_.dot;
        if (state_.line >= activeLines_ && state_.line + 1u < linesPerFrame() &&
            !state_.accessPending && !phaserPulse_ && x < Width && dots <= Width - x)
        {
            state_.dot += dots;
            return;
        }
        // Após a última colisão da borda e fora dos eventos de HBlank,
        // restam apenas buscas pares, no máximo uma por T-state.
        if (x >= Width + smsCollisionDelay && dots && dots <= 2 && !phaserPulse_ &&
            (x + dots <= HBlankEventDot - 2 || (x > HBlankEventDot + 1 && x + dots < DotsPerLine)))
        {
            const unsigned even = x + (x & 1);
            if (even < x + dots && (state_.registers[0] & 4))
            {
                state_.dot = even;
                clockEvenDot();
            }
            state_.dot = x + dots;
            return;
        }
        if (!deferred())
            return runDots<false>(dots);

        // No interior da linha, dois dots consecutivos contêm exatamente uma
        // busca par. Deixe a divisão em x=192 e os limites no caminho geral.
        if (dots && dots <= 2 && x && x + dots < Width && (x + dots <= 192 || x > 192) &&
            (compact_ || (skipRaster_ && phaserX_ < 0 && state_.line < activeLines_)) && !phaserPulse_)
        {
            const unsigned even = x + (x & 1);
            if (even < x + dots && (state_.registers[0] & 4))
            {
                state_.dot = even;
                clockMode4();
            }
            if (compact_)
            {
                const unsigned delta = (scrollX_ - x) & 7;
                if (delta < dots)
                    recordTile(x + delta);
            }
            if (hardwareSpriteCount_ > 1 && !(state_.status & 0x20))
            {
                const unsigned delay = model_ == Model::MasterSystem ? smsCollisionDelay : 0;
                if (x >= delay)
                    detectSpriteCollision(x - delay);
                if (dots == 2 && x + 1 >= delay)
                    detectSpriteCollision(x + 1 - delay);
            }
            state_.dot = x + dots;
            return;
        }
        runDots<true>(dots);
    }

    template <bool Deferred>
    void SegaVDP::runDots(unsigned dots)
    {
        const unsigned collisionDelay = model_ == Model::MasterSystem ? smsCollisionDelay : 0;
        while (dots--)
        {
            if (phaserPulse_)
                --phaserPulse_;
            if (state_.dot == 0 && state_.line < activeLines_)
            {
                if (blankStart_ < Height && (state_.registers[1] & 0x40))
                    resumeSpriteEvaluation();
                // O primeiro quadro não tem uma linha anterior para capturar R8.
                if (state_.line == 0 && state_.completedFrames == 0)
                    state_.horizontalScroll = state_.registers[8];
                if (state_.line == 0)
                {
                    // O raster da GPU tem 192 linhas. Com 224 linhas a CPU compõe o quadro inteiro.
                    recording_ = Deferred && !skipRaster_ && outputHeight() == Height;
                    state_.verticalScroll = state_.registers[9];
                }
                prepareBackgroundLine();
                if (state_.registers[0] & 4)
                {
                    // A primeira célula vem da margem anterior, antes das buscas da coluna 1.
                    fetchTile(0, 0);
                    fetchTile(0, 4);
                    fetchTile(0, 6);
                    if (!spriteSelectionValid_)
                        std::memcpy(state_.spriteY.data(), &state_.vram[(state_.registers[5] & 0x7e) << 7], 16);
                }
                if (!spriteSelectionValid_)
                    selectSprites(state_.line); // Inicialização antes da primeira linha emulada.
                if (Deferred && recording_ && rasterY() < Height)
                    (*deferred_)[state_.drawingImage].scroll[rasterY()] = static_cast<std::uint8_t>(scrollX_);
                compact_ = Deferred && recording_ && rasterY() < Height && (state_.registers[0] & 4) && firstVisibleDot_ < Width &&
                           renderTiles_ && renderSprites_ && (phaserX_ < 0 || phaserY_ < 0);
                prepareSprites();
                if (Deferred && compact_)
                    beginLine();
            }
            if (state_.dot == Width)
                selectSprites((state_.line + 1) % linesPerFrame());
            if (!(state_.dot & 1) && (state_.registers[0] & 4))
                clockEvenDot();
            // Com scroll fino a trava vertical pode dividir a última célula móvel.
            if (state_.dot == 192 && state_.line < activeLines_ && (state_.registers[0] & 0x84) == 0x84 && (scrollX_ & 7))
            {
                fetchTile(23, 0, true);
                fetchTile(23, 4);
                fetchTile(23, 6);
            }
            if (state_.line < activeLines_ && state_.dot < Width &&
                (!Deferred || !skipRaster_ || (phaserX_ >= 0 && phaserY_ >= 0)))
            {
                if (Deferred && compact_)
                {
                    if (((state_.dot ^ scrollX_) & 7) == 0 || state_.dot == 192)
                        recordTile(state_.dot);
                }
                else
                    drawPixel<Deferred>();
                if (Deferred && recording_ && state_.dot == Width - 1 && rasterY() < Height)
                {
                    auto *dst = (*deferred_)[state_.drawingImage].words.data() + rasterY() * Width;
                    const unsigned words = compact_ ? spritesOffset + spriteCount_ * 2 : Width;
                    std::memcpy(dst, rasterLine_.data(), words * sizeof(*dst));
                    compact_ = false;
                }
            }
            // O latch de colisão segue o processamento do pixel com atraso;
            // continua na borda direita para incluir o último pixel ativo.
            if (state_.line < activeLines_ && state_.dot >= collisionDelay && state_.dot < Width + collisionDelay)
                detectSpriteCollision(state_.dot - collisionDelay);
            // O raster usa a origem do pixel ativo. Os instantes do Master System
            // foram comparados às leituras do SMS VDP Test.
            if (state_.dot == HBlankEventDot)
            {
                state_.horizontalScroll = state_.registers[8];
            }
            if (state_.line == activeLines_)
            {
                if (state_.dot == HBlankEventDot - 1)
                    state_.status |= 0x80;
                if (model_ == Model::MasterSystem)
                {
                    // Uma leitura de status pode reconhecer o VBlank antes da asserção de INT.
                    if (state_.dot == HBlankEventDot && (state_.status & 0x80))
                        state_.frameInterruptPending = true;
                }
                else if (state_.dot == HBlankEventDot - 2)
                    state_.frameInterruptPending = true;
            }
            if (state_.dot == HBlankEventDot + 1)
            {
                const unsigned nextLine = (state_.line + 1) % linesPerFrame();
                if (nextLine <= activeLines_)
                {
                    if (state_.lineCounter == 0)
                    {
                        state_.lineCounter = state_.registers[10];
                        state_.lineInterruptPending = true;
                    }
                    else
                        --state_.lineCounter;
                }
                else
                    state_.lineCounter = state_.registers[10];
            }
            if (state_.dot == HBlankEventDot - 1 && selectedSpriteOverflow_)
            {
                if (legacyGraphics() && !(state_.status & 0x40))
                    state_.status = (state_.status & 0xe0) | (selectedSprites_[legacySpriteLimit].index & 31);
                state_.status |= 0x40;
            }
            if (++state_.dot == DotsPerLine)
            {
                state_.dot = 0;
                if (refreshCollisionPending_)
                {
                    if (state_.line + 1u < Height && (state_.registers[1] & 0x40))
                        state_.status |= 0x20;
                    refreshCollisionPending_ = false;
                }
                if (++state_.line == activeLines_)
                {
                    blankStart_ = Height;
                    // Soltar TAB pode interromper o lote antes da próxima captura.
                    // Conserve a última imagem completa até haver outra para publicar.
                    if (!skipRaster_)
                    {
                        recorded_[state_.drawingImage] = recording_;
                        state_.drawingImage ^= 1;
                        if (filters_)
                            filters_->cached = false;
                    }
                    recording_ = skipRaster_ = compact_ = false;
                    ++state_.completedFrames;
                }
                else if (state_.line == linesPerFrame())
                    state_.line = 0;
            }
        }
    }

    VideoFrame SegaVDP::frame() const
    {
        materialize(state_.drawingImage ^ 1, images_[state_.drawingImage ^ 1]);
        const auto *pixels = presentedImage().data();
        // A área do portátil começa em (48, 24); o passo continua sendo o da imagem completa.
        if (model_ == Model::GameGear)
            return {pixels + (VideoRaster::LcdY * Width + VideoRaster::LcdX) * 4,
                    VideoRaster::LcdWidth, VideoRaster::LcdHeight, Width * 4, state_.completedFrames};
        return {pixels, Width, outputHeight(), Width * 4, state_.completedFrames};
    }

    void SegaVDP::incrementAddress()
    {
        state_.address = (state_.address + 1) & 0x3fff;
    }

    void SegaVDP::requestVRAM(bool write, std::uint8_t data)
    {
        // Um único pedido. O ponteiro da porta avança ao emitir o acesso.
        // Antes do primeiro tick a inicialização direta não disputa o barramento.
        state_.accessAddress = state_.address;
        state_.accessData = data;
        state_.accessWrite = write;
        state_.accessPending = true;
        incrementAddress();
        if (!(state_.registers[0] & 4) || !(state_.registers[1] & 0x40) || state_.line >= activeLines_ ||
            (!state_.completedFrames && !state_.line && !state_.dot && !state_.masterPhase))
            serviceVRAM();
    }

    void SegaVDP::serviceVRAM()
    {
        if (state_.accessWrite)
        {
            state_.vram[state_.accessAddress] = state_.accessData;
            updatePattern(state_.accessAddress, state_.accessData);
        }
        else
            state_.readBuffer = state_.vram[state_.accessAddress];
        state_.accessPending = false;
    }

    std::uint8_t SegaVDP::readData()
    {
        state_.secondControlByte = false;
        const auto result = state_.readBuffer;
        requestVRAM(false);
        return result;
    }

    void SegaVDP::writeData(std::uint8_t value)
    {
        state_.secondControlByte = false;
        if (state_.code == 3 && model_ == Model::GameGear)
        {
            // No Game Gear, a escrita par alimenta um latch; a ímpar grava os dois bytes da cor.
            const auto address = state_.address & 0x3f;
            if (!(address & 1))
                gameGearCramLatch_ = value;
            else
            {
                expandLine();
                gameGearCram_[address - 1] = gameGearCramLatch_;
                gameGearCram_[address] = value & 0x0f;
                updateColor(address >> 1);
            }
        }
        else if (state_.code == 3)
        {
            expandLine();
            const unsigned index = state_.address & 0x1f;
            state_.cram[index] = value & 0x3f;
            updateColor(index);
        }
        else
        {
            state_.readBuffer = value;
            requestVRAM(true, value);
            return;
        }
        state_.readBuffer = value;
        incrementAddress();
    }

    std::uint8_t SegaVDP::readStatus()
    {
        state_.secondControlByte = false;
        const auto result = state_.status;
        state_.status = 0;
        state_.lineInterruptPending = false;
        state_.frameInterruptPending = false;
        return result;
    }

    void SegaVDP::writeControl(std::uint8_t value)
    {
        if (!state_.secondControlByte)
        {
            state_.address = (state_.address & 0x3f00) | value;
            state_.secondControlByte = true;
            return;
        }
        state_.secondControlByte = false;
        state_.address = (state_.address & 0xff) | ((value & 0x3f) << 8);
        state_.code = value >> 6;
        if (state_.code == 0)
        {
            requestVRAM(false);
        }
        else if (state_.code == 2)
        {
            const bool wasLegacyGraphics = legacyGraphics();
            const auto oldR1 = state_.registers[1];
            const unsigned index = value & 0x0f;
            if (index <= 1 || index == 7)
                expandLine();
            state_.registers[index] = static_cast<std::uint8_t>(state_.address);
            if (index <= 1)
                updateDisplayMode();
            if (state_.accessPending && (!(state_.registers[0] & 4) || !(state_.registers[1] & 0x40)))
                serviceVRAM();
            if (index <= 2)
                prepareBackgroundLine();
            if (index == 3 || index == 4)
                updateTableMasks();
            if (!(state_.registers[0] & 4) || (state_.registers[1] & 3))
            {
                blankStart_ = Height;
                refreshCollisionPending_ = false;
            }
            else if (model_ == Model::MasterSystem && state_.line < activeLines_ &&
                     ((oldR1 ^ state_.registers[1]) & 0x40))
            {
                refreshCollisionPending_ = false;
                if (oldR1 & 0x40)
                    blankStart_ = static_cast<std::uint8_t>(state_.line);
                else if (state_.dot != 0 && state_.dot < HBlankEventDot)
                    blankStart_ = Height;
            }
            if (wasLegacyGraphics != legacyGraphics())
            {
                state_.spritesFetched = false;
                // A seleção anterior pertence a outra organização da tabela de sprites.
                selectedSpriteCount_ = spriteCount_ = hardwareSpriteCount_ = 0;
                selectedSpriteOverflow_ = spriteSelectionValid_ = false;
                prepareSpritePixels();
            }
        }
    }
}