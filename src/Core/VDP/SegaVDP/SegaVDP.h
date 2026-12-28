#pragma once

#include <array>
#include <memory>
#include <cstdint>
#include "../VideoFrame.h"
#include "../VideoRaster.h"

namespace R2SEGA8::Core
{
    // Graphics I/II e Mode 4, incluindo 224 linhas no Game Gear e Master System II.
    class SegaVDP
    {
    public:
        static constexpr unsigned Width = 256, Height = 192;
        static constexpr unsigned DotsPerLine = 342, LinesPerFrame = 262, PalLinesPerFrame = 313;
        static constexpr unsigned MasterTicksPerFrame = DotsPerLine * 2 * LinesPerFrame;
        static constexpr unsigned FrameBytes = Width * Height * 4;
        static constexpr unsigned MaxHeight = 224;
        using Image = std::array<std::uint8_t, Width * MaxHeight * 4>;
        struct TileFetch
        {
            std::uint16_t entry = 0, pattern = 0;
            std::uint32_t pixels = 0;
            template <class Archive>
            void state(Archive &ar) { ar(entry, pattern, pixels); }
        };
        struct SpriteFetch
        {
            std::uint8_t x = 0;
            std::uint16_t address = 0;
            std::array<std::uint8_t, 4> planes{};
            template <class Archive>
            void state(Archive &ar) { ar(x, address, planes); }
        };
        struct State
        {
            std::array<std::uint8_t, 0x4000> vram{};
            std::array<std::uint8_t, 0x20> cram{};
            std::array<std::uint8_t, 16> registers{};
            std::uint16_t address = 0;
            std::uint8_t code = 0, readBuffer = 0, status = 0;
            bool secondControlByte = false;
            std::uint16_t dot = 0, line = 0;
            std::uint8_t masterPhase = 0, drawingImage = 0;
            std::uint8_t horizontalScroll = 0, verticalScroll = 0;
            std::uint8_t lineCounter = 0;
            bool lineInterruptPending = false, frameInterruptPending = false;
            std::uint64_t completedFrames = 0;
            // Mode 4: a VRAM pode mudar depois de cada busca, inclusive antes de salvar.
            std::array<TileFetch, 4> tiles{};
            std::array<std::uint8_t, 64> spriteY{};
            std::array<SpriteFetch, 8> fetchedSprites{};
            bool spritesFetched = false;
            bool accessPending = false, accessWrite = false;
            std::uint16_t accessAddress = 0;
            std::uint8_t accessData = 0;
            template <class Archive>
            void stateArchive(Archive &ar)
            {
                ar(vram, cram, registers, address, code, readBuffer, status, secondControlByte, dot, line,
                   masterPhase, drawingImage, horizontalScroll, verticalScroll, lineCounter,
                   lineInterruptPending, frameInterruptPending, completedFrames);
                ar(tiles, spriteY, fetchedSprites, spritesFetched, accessPending, accessWrite, accessAddress, accessData);
            }
        };

        struct SpriteLine
        {
            int x = 0;
            std::array<std::uint8_t, 4> planes{};
            bool doubleWidth = false;
            template <class Archive>
            void state(Archive &ar) { ar(x, planes, doubleWidth); }
        };
        struct SelectedSprite
        {
            std::uint8_t index = 0, row = 0;
            template <class Archive>
            void state(Archive &ar) { ar(index, row); }
        };
        struct Snapshot
        {
            State chip;
            std::array<SelectedSprite, 64> selectedSprites{};
            unsigned selectedSpriteCount = 0;
            bool selectedSpriteOverflow = false, spriteSelectionValid = false;
            std::array<SpriteLine, 64> sprites{};
            unsigned spriteCount = 0, hardwareSpriteCount = 0;
            std::array<Image, 2> images{};
            std::array<std::uint8_t, 64> gameGearCram{};
            std::uint8_t gameGearCramLatch = 0;
            std::uint8_t blankStart = Height;
            bool refreshCollisionPending = false;
            std::uint8_t phaserPulse = 0, phaserLatch = 0;
            bool phaserLatchPending = false;
            template <class Archive>
            void stateArchiveCommon(Archive &ar, bool sms2 = false)
            {
                chip.stateArchive(ar);
                ar(selectedSprites, selectedSpriteCount, selectedSpriteOverflow, spriteSelectionValid,
                   sprites, spriteCount, hardwareSpriteCount);
                // Preserva o formato de 192 linhas dos estados SMS1 e Game Gear.
                for (auto &image : images)
                    ar.bytePrefix(image, sms2 ? image.size() : FrameBytes);
            }
            template <class Archive>
            void stateArchive(Archive &ar, bool sms2 = false)
            {
                stateArchiveCommon(ar, sms2);
                ar(blankStart, refreshCollisionPending, phaserPulse, phaserLatch, phaserLatchPending);
            }
            // O Game Gear acrescenta apenas a CRAM e seu latch ao bloco comum.
            template <class Archive>
            void stateArchiveGameGear(Archive &ar)
            {
                stateArchiveCommon(ar);
                ar(gameGearCram, gameGearCramLatch);
            }
        };

        // Inicializa o perfil Master System com temporização NTSC ou PAL.
        explicit SegaVDP(bool pal = false) : pal_(pal) { rebuildVideoTables(); }
        enum class Model
        {
            MasterSystem,
            MasterSystem2,
            GameGear,
            GameGearSMS // VDP do portátil com paleta e área visível do Master System.
        };

        // Inicializa o modelo indicado com temporização NTSC ou PAL.
        explicit SegaVDP(Model model, bool pal = false) : pal_(pal), model_(model)
        {
            // No Game Gear sem BIOS, R10 e o contador começam em $FF.
            // Rise of the Robots habilita H-INT antes da primeira escrita em R10.
            if (model == Model::GameGear)
                state_.lineCounter = state_.registers[10] = 0xff;
            rebuildVideoTables();
        }

        // Retorna o total de linhas do quadro no perfil de temporização atual.
        unsigned linesPerFrame() const { return pal_ ? PalLinesPerFrame : LinesPerFrame; }

        // Contador horizontal em pixels/2; salta de 93 para E9 durante o retorno.
        std::uint8_t horizontalCounter() const
        {
            const unsigned dot = (state_.dot + 1) % DotsPerLine;
            return static_cast<std::uint8_t>(dot < 296 ? dot / 2 : 0xe9 + (dot - 296) / 2);
        }

        // A porta de VRAM disputa slots com as buscas do Mode 4 durante a imagem ativa.
        std::uint8_t readData();
        void writeData(std::uint8_t value);
        std::uint8_t readStatus();
        void writeControl(std::uint8_t value);
        void runMasterTicks(unsigned count);

        // No NTSC o salto de seis linhas ocorre após DA (192) ou EA (224).
        std::uint8_t verticalCounter() const
        {
            // A mudança ocorre no apagamento horizontal, antes do próximo pixel visível.
            const unsigned line = (state_.line + (state_.dot >= HBlankEventDot - 1 ? 1 : 0)) % linesPerFrame();
            return static_cast<std::uint8_t>(pal_ ? (line <= (activeLines_ == 224 ? 0x102 : 0xf2) ? line : line - 57)
                                                  : (line <= (activeLines_ == 224 ? 0xea : 0xda) ? line : line - 6));
        }

        // Informa se uma interrupção de linha ou quadro está habilitada e pendente.
        bool interrupt() const
        {
            return (state_.frameInterruptPending && (state_.registers[1] & 0x20)) ||
                   (state_.lineInterruptPending && (state_.registers[0] & 0x10));
        }

        // Retorna o último quadro completo; no Game Gear expõe apenas a área central.
        VideoFrame frame() const;
        void deferComposition(bool enabled);
        bool deferred() const { return deferred_ != nullptr; }
        const VideoRaster *completedRaster() const;
        void skipNextRaster()
        {
            skipRaster_ = deferred() && !state_.line && !state_.dot && !state_.masterPhase;
        }
        void setVideoFilters(bool dithering, bool transparency);

        // Ativa ou desativa a apresentação do fundo.
        void setRenderTiles(bool enabled)
        {
            if (enabled != renderTiles_)
                expandLine();
            renderTiles_ = enabled;
        }

        // Ativa ou desativa a apresentação dos sprites.
        void setRenderSprites(bool enabled)
        {
            if (enabled != renderSprites_)
                expandLine();
            renderSprites_ = enabled;
        }

        // Configura a seleção de sprites além do limite físico por linha.
        void setSpriteUnlimited(bool enabled) { spriteUnlimited_ = enabled; }

        // Permite validar a interface sem alterar latches ou memórias.
        const State &state() const { return state_; }

        void setLightPhaserPosition(int x, int y)
        {
            // Mover a mira impede novas detecções sem encurtar um pulso já emitido.
            if (x >= 0 && y >= 0)
                expandLine();
            const bool resume = skipRaster_ && (phaserX_ < 0 || phaserY_ < 0) && x >= 0 && y >= 0;
            phaserX_ = x;
            phaserY_ = y;
            if (resume)
                prepareSpritePixels();
        }
        bool lightPhaserLight() const { return phaserPulse_ != 0; }
        bool takeLightPhaserLatch(std::uint8_t &value)
        {
            if (!phaserLatchPending_)
                return false;
            value = phaserLatch_;
            phaserLatchPending_ = false;
            return true;
        }

        // Copia o estado, a imagem e a paleta específica do modelo para o snapshot.
        void snapshot(Snapshot &snapshot, bool rewind = false) const;

        // Valida e restaura o snapshot de vídeo do modelo atual.
        void validateSnapshot(const Snapshot &snapshot) const;
        void restore(const Snapshot &snapshot);

    private:
        // Referência interna dos eventos em HBlank, anterior ao próximo pixel ativo.
        static constexpr unsigned HBlankEventDot = DotsPerLine - 24;
        bool pal_ = false;
        int phaserX_ = -1, phaserY_ = -1;
        static constexpr std::uint8_t PhaserPulseDots = 64;
        bool phaserLatchPending_ = false;
        std::uint8_t phaserPulse_ = 0;
        std::uint8_t phaserLatch_ = 0;
        Model model_ = Model::MasterSystem;
        unsigned activeLines_ = Height;
        std::uint8_t blankStart_ = Height;
        bool refreshCollisionPending_ = false;
        void resumeSpriteEvaluation();
        unsigned spritePatternAddress(unsigned tile, unsigned row) const;
        std::array<std::uint8_t, 64> gameGearCram_{};
        std::uint8_t gameGearCramLatch_ = 0;
        State state_{};
        // Valores derivados da CRAM e dos registradores, fora do snapshot.
        std::array<std::array<std::uint8_t, 4>, 48> palette_{}; // CRAM seguida da paleta fixa do SMS.
        struct BackgroundRow
        {
            unsigned nameAddress, row;
        };
        BackgroundRow backgroundRows_[2];
        // Índices de cor do Mode 4 derivados da VRAM. A paleta ainda é consultada por dot.
        std::array<std::uint32_t, 0x4000 / 4> patternRows_{};
        void updatePattern(unsigned address, std::uint8_t value);
        void requestVRAM(bool write, std::uint8_t data = 0);
        void serviceVRAM();
        void fetchTile(unsigned column, unsigned phase, bool locked = false);
        void clockEvenDot();
        void clockMode4();
        void fetchSprite(unsigned slot, unsigned phase);
        unsigned scrollX_, lowPlaneMask_, highPlaneMask_;
        void prepareBackgroundLine();
        unsigned firstVisibleDot_, paletteBase_;
        void updateDisplayMode();
        void updateTableMasks();
        void updateColor(unsigned index);
        void rebuildVideoTables();
        std::array<SelectedSprite, 64> selectedSprites_{};
        unsigned selectedSpriteCount_ = 0;
        bool selectedSpriteOverflow_ = false, spriteSelectionValid_ = false;
        std::array<SpriteLine, 64> sprites_{};
        unsigned spriteCount_ = 0, hardwareSpriteCount_ = 0;
        // Derivados dos sprites da linha; restaurados a partir do snapshot sem alterar seu formato.
        std::array<std::uint8_t, Width> spritePixels_{}, spriteOverlaps_{};
        unsigned outputHeight() const { return model_ == Model::MasterSystem2 ? activeLines_ : Height; }
        mutable std::array<Image, 2> images_{};
        std::unique_ptr<std::array<VideoRaster, 2>> deferred_;
        std::array<bool, 2> recorded_{};
        bool recording_ = false, skipRaster_ = false;
        std::array<std::uint16_t, 48> rasterColors_{};
        unsigned rasterY() const { return state_.line - (activeLines_ - outputHeight()) / 2; }
        unsigned rasterFlags() const { return VideoRaster::Sega | (model_ == Model::GameGear ? VideoRaster::LCD : 0); }
        // Uma linha temporária preserva o restante da imagem anterior em snapshots parciais.
        std::array<std::uint32_t, Width> rasterLine_{};
        bool compact_ = false;
        void beginLine();
        void expandLine();
        void recordTile(unsigned x);
        void prepareCollisionMasks();
        template <bool Deferred>
        void runDots(unsigned dots);
        void materialize(unsigned index, Image &image) const;

        // Captura cores no instante do dot, antes que uma escrita na CRAM as altere.
        // Zero indica camada ausente. As cores da paleta têm alfa 255, inclusive o preto.
        struct Sample
        {
            std::uint32_t background = 0, sprite = 0;
            bool priority = false;
        };
        struct FilterFrame
        {
            std::array<Sample, Width * MaxHeight> samples{};
            std::array<unsigned, MaxHeight> scroll{};
        };
        struct Filters
        {
            std::array<FilterFrame, 2> frames{};
            Image output{};
            std::array<std::uint32_t, Width * MaxHeight> smoothed{};
            bool dithering = false, transparency = false, cached = false;
        };
        std::unique_ptr<Filters> filters_;
        const Image &presentedImage(const Image *source = nullptr) const;
        bool renderTiles_ = true, renderSprites_ = true, spriteUnlimited_ = true;
        // Avança o endereço de VRAM ou CRAM respeitando o espaço de 14 bits.
        void incrementAddress();
        bool legacyGraphics() const;
        unsigned legacyBackgroundColor(unsigned x, unsigned y) const;
        // Compõe o pixel atual de fundo, sprites e paleta.
        template <bool Deferred>
        void drawPixel();
        // Atualiza a colisão com o atraso de processamento em relação ao pixel desenhado.
        void detectSpriteCollision(unsigned x);
        // Seleciona os sprites da linha e registra o excesso.
        void selectSprites(unsigned line);
        // Prepara os dados dos sprites selecionados para o desenho da linha.
        void prepareSprites();
        void prepareLegacySprites();
        // Compõe os pixels e a sobreposição dos sprites já buscados para a linha atual.
        void prepareSpritePixels();
    };
}