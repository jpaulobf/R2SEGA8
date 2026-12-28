#include "Core/VDP/SegaVDP/SegaVDP.h"
#include "Core/State/StateArchive.h"
#include <iostream>
#include <memory>
#include <stdexcept>

namespace
{
    using R2SEGA8::Core::SegaVDP;

    void check(bool condition, const char *message)
    {
        if (!condition)
            throw std::runtime_error(message);
    }

    void command(SegaVDP &vdp, unsigned address, unsigned code)
    {
        vdp.writeControl(static_cast<std::uint8_t>(address));
        vdp.writeControl(static_cast<std::uint8_t>((code << 6) | ((address >> 8) & 0x3f)));
    }

    void reg(SegaVDP &vdp, unsigned index, unsigned value)
    {
        vdp.writeControl(static_cast<std::uint8_t>(value));
        vdp.writeControl(static_cast<std::uint8_t>(0x80 | index));
    }

    void write(SegaVDP &vdp, unsigned address, unsigned code, std::initializer_list<std::uint8_t> bytes)
    {
        command(vdp, address, code);
        for (auto value : bytes)
            vdp.writeData(value);
    }

    void normalTables(SegaVDP &vdp)
    {
        reg(vdp, 2, 0x0f);
        reg(vdp, 3, 0xff);
        reg(vdp, 4, 0x07);
        reg(vdp, 5, 0x7f);
        reg(vdp, 6, 0x07);
    }

    void pixel(const SegaVDP &vdp, unsigned x, unsigned y, unsigned r, unsigned g, unsigned b)
    {
        const auto frame = vdp.frame();
        const auto *p = frame.rgba + frame.pitch * y + 4 * x;
        if (p[0] != r || p[1] != g || p[2] != b || p[3] != 255)
            std::cerr << "Pixel (" << x << "," << y << "): got " << unsigned(p[0]) << "," << unsigned(p[1])
                      << "," << unsigned(p[2]) << "; expected " << r << "," << g << "," << b << '\n';
        check(p[0] == r && p[1] == g && p[2] == b && p[3] == 255, "VDP pixel mismatch");
    }

    void rasterUpload()
    {
        using Raster = R2SEGA8::Core::VideoRaster;
        auto frame = std::make_unique<Raster>();
        auto dst = std::make_unique<std::array<std::uint32_t, Raster::MaxUploadBytes / 4>>();
        for (unsigned y = 0; y < Raster::Height; ++y)
            frame->words[Raster::Width * Raster::Height + y * Raster::SpriteStride] = 32;
        check(frame->upload(dst->data()) == Raster::MaxUploadBytes, "Full SG-1000 sprite lists");

        for (unsigned y = 0; y < Raster::Height; ++y)
        {
            auto *line = frame->words.data() + y * Raster::Width;
            line[0] = Raster::Sega | Raster::LCD | Raster::Compact | (64u << 16);
            for (unsigned i = 1; i < Raster::Width; ++i)
                line[i] = y * Raster::Width + i;
        }
        // Última linha: uma troca de paleta exigiu a captura por pixel.
        const unsigned last = Raster::LcdY + Raster::LcdHeight - 1;
        frame->words[last * Raster::Width] = Raster::Sega | Raster::LCD;
        const auto bytes = frame->upload(dst->data());
        const auto firstRow = (*dst)[0] & ~Raster::Sega;
        const auto lastRow = (*dst)[Raster::LcdHeight - 1] & ~Raster::Sega;
        check(firstRow == Raster::LcdHeight && bytes == (lastRow + Raster::LcdWidth) * 4,
              "LCD row boundaries");
        check((*dst)[firstRow + Raster::Tiles] == Raster::LcdY * Raster::Width + Raster::Tiles + 10 &&
                  (*dst)[firstRow + 59] == Raster::LcdY * Raster::Width + Raster::Sprites - 2 &&
                  (*dst)[firstRow + 61] == Raster::LcdY * Raster::Width + Raster::Sprites,
              "LCD scroll margins and sprite offset");
        check((*dst)[lastRow] == last * Raster::Width + Raster::LcdX, "LCD per-pixel crop");
    }

    void interruptFastForward(SegaVDP &vdp, unsigned ticks)
    {
        const auto *held = vdp.completedRaster();
        const auto start = vdp.state().completedFrames;
        check(held != nullptr, "Missing raster before fast forward");
        for (unsigned i = 1; i <= 3; ++i)
        {
            vdp.skipNextRaster();
            vdp.runMasterTicks(ticks);
            check(vdp.completedRaster() == held && vdp.state().completedFrames == start + i,
                  "Fast forward lost the last complete raster or stopped the VDP");
        }
        vdp.runMasterTicks(ticks);
        check(vdp.completedRaster() && vdp.completedRaster() != held, "No new raster after fast forward");
    }

    void deferredMasterSystem()
    {
        for (auto model : {SegaVDP::Model::GameGear, SegaVDP::Model::GameGearSMS})
        {
            auto gg = std::make_unique<SegaVDP>(model);
            gg->deferComposition(true);
            gg->runMasterTicks(SegaVDP::MasterTicksPerFrame);
            const auto *raster = gg->completedRaster();
            check(raster && raster->lcd() == (model == SegaVDP::Model::GameGear), "Game Gear display mode");
            interruptFastForward(*gg, SegaVDP::MasterTicksPerFrame);
        }
        for (bool pal : {false, true})
        {
            auto sms = std::make_unique<SegaVDP>(pal);
            const auto ticks = sms->linesPerFrame() * SegaVDP::DotsPerLine * 2;
            reg(*sms, 0, 4);
            write(*sms, 16, 3, {3, 12});
            sms->deferComposition(true);
            sms->runMasterTicks(20);
            reg(*sms, 7, 1);
            sms->runMasterTicks(ticks - 20);
            check(sms->completedRaster(), "Missing SMS raster");
            pixel(*sms, 9, 0, 255, 0, 0);
            pixel(*sms, 10, 0, 0, 255, 0);
            interruptFastForward(*sms, ticks);
            pixel(*sms, 9, 0, 0, 255, 0);
            sms->runMasterTicks(20);
            sms->setVideoFilters(true, false);
            check(sms->deferred(), "Mode 4 filter stopped GPU capture");
            reg(*sms, 7, 0);
            sms->runMasterTicks(ticks - 20);
            pixel(*sms, 9, 0, 0, 255, 0);
            pixel(*sms, 10, 0, 255, 0, 0);
        }
    }

    void gameGear224Lines(bool deferred)
    {
        auto gg = std::make_unique<SegaVDP>(SegaVDP::Model::GameGear);
        gg->deferComposition(deferred);
        reg(*gg, 0, 0x26);
        reg(*gg, 1, 0x30);
        reg(*gg, 2, 0x0e);
        reg(*gg, 5, 0x7e);
        reg(*gg, 9, 216);
        // A primeira linha do LCD corresponde a (40 + 216) % 256 = 0.
        write(*gg, 0x3700 + 6 * 2, 1, {1, 0});
        write(*gg, 32, 1, {0xff, 0, 0, 0});
        write(*gg, 2, 3, {0x0f, 0});
        // D0 é uma coordenada válida e não encerra a lista no modo estendido.
        write(*gg, 0x3f00, 1, {0xd0, 39});
        write(*gg, 0x3f82, 1, {56, 1});
        write(*gg, 34, 3, {0xf0, 0});
        reg(*gg, 1, 0x70);
        constexpr unsigned line = SegaVDP::DotsPerLine * 2;
        gg->runMasterTicks(193 * line);
        check(!gg->interrupt() && gg->frame().number == 0, "224-line mode must not signal VBlank at 192");
        gg->runMasterTicks(32 * line);
        check(gg->interrupt() && gg->frame().number == 1, "224-line VBlank missing");
        check(gg->frame().width == 160 && gg->frame().height == 144, "LCD size changed in extended mode");
        pixel(*gg, 0, 0, 255, 0, 0);
        pixel(*gg, 8, 0, 0, 255, 0);
        gg->runMasterTicks(9 * line);
        check(gg->verticalCounter() == 0xea, "224-line vertical counter jumped early");
        gg->runMasterTicks(line);
        check(gg->verticalCounter() == 0xe5, "224-line vertical counter failed to wrap");
        gg->readStatus();
        reg(*gg, 1, 0x60);
        gg->runMasterTicks((SegaVDP::LinesPerFrame - 235 + 193) * line);
        check(gg->interrupt() && gg->frame().number == 2, "Returning to 192-line mode must restore VBlank timing");
    }

    void graphicsIBackground()
    {
        auto sms = std::make_unique<SegaVDP>();
        reg(*sms, 0, 0x28); // Os bits de máscara da coluna e deslocamento de sprites são do Mode 4.
        reg(*sms, 1, 0x40);
        reg(*sms, 2, 0x0f);
        reg(*sms, 3, 0x40);
        reg(*sms, 4, 1);
        reg(*sms, 5, 0x7f);
        reg(*sms, 7, 6);
        reg(*sms, 8, 7);
        reg(*sms, 9, 8);
        write(*sms, 0x3f80, 1, {0xd0});
        write(*sms, 0x3c00, 1, {8, 15, 16});
        write(*sms, 0x0840, 1, {0x81, 0x40});
        write(*sms, 0x0878, 1, {0x80});
        write(*sms, 0x0880, 1, {0x80});
        write(*sms, 0x1001, 1, {0x24, 0x90});
        write(*sms, 2, 3, {0x3f}); // Graphics I do SMS usa a paleta fixa.
        write(*sms, 0x16, 3, {0x0c});
        sms->runMasterTicks(SegaVDP::MasterTicksPerFrame);
        pixel(*sms, 0, 0, 0, 170, 0);
        pixel(*sms, 1, 0, 0, 0, 85);
        pixel(*sms, 7, 0, 0, 170, 0);
        pixel(*sms, 8, 0, 0, 170, 0); // O grupo de cores abrange os padrões 8 a 15.
        pixel(*sms, 16, 0, 255, 0, 0);
        pixel(*sms, 17, 0, 85, 0, 0); // Cor zero revela R7.
        pixel(*sms, 1, 1, 0, 170, 0);
        reg(*sms, 0, 4);
        reg(*sms, 1, 0);
        sms->runMasterTicks(SegaVDP::MasterTicksPerFrame);
        pixel(*sms, 17, 0, 0, 255, 0); // O backdrop do Mode 4 usa a CRAM escrita em Graphics I.

        auto gg = std::make_unique<SegaVDP>(SegaVDP::Model::GameGear);
        reg(*gg, 1, 0x40);
        reg(*gg, 3, 0x40);
        reg(*gg, 4, 1);
        reg(*gg, 5, 0x7f);
        reg(*gg, 7, 1);
        write(*gg, 0x3f80, 1, {0xd0});
        write(*gg, 3 * 32 + 6, 1, {8}); // Primeira célula da janela LCD (48,24).
        write(*gg, 0x0840, 1, {0x80});
        write(*gg, 0x1001, 1, {0x20});
        write(*gg, 0x04, 3, {0x0f, 0});
        write(*gg, 0x22, 3, {0, 0x0f, 0xf0, 0});
        gg->runMasterTicks(SegaVDP::MasterTicksPerFrame);
        pixel(*gg, 0, 0, 0, 255, 0); // A cor 2 vem do segundo banco da CRAM.
        pixel(*gg, 1, 0, 0, 0, 255);
    }

    void graphicsISprites()
    {
        auto vdp = std::make_unique<SegaVDP>();
        vdp->setSpriteUnlimited(false);
        reg(*vdp, 1, 0x43);
        reg(*vdp, 5, 0x77);
        reg(*vdp, 6, 4);
        write(*vdp, 0x2000, 1, {0x80});
        write(*vdp, 0x2008, 1, {0x40});
        write(*vdp, 0x2010, 1, {0x80});
        write(*vdp, 0x2018, 1, {0x20});
        write(*vdp, 0x3b80, 1, {0xff, 48, 3, 0x89, 0xff, 16, 3, 4, 0xff, 64, 3, 0, 0xff, 80, 3, 4, 0xff, 128, 3, 3, 0xd0, 0, 0, 0, 0xff, 200, 3, 9});
        constexpr auto activeTicks = SegaVDP::Height * SegaVDP::DotsPerLine * 2;
        vdp->runMasterTicks(2);
        auto saved = std::make_unique<SegaVDP::Snapshot>();
        vdp->snapshot(*saved);
        vdp->runMasterTicks(activeTicks - 2);
        pixel(*vdp, 16, 0, 255, 0, 0); // Early clock, prioridade pelo índice e zoom horizontal.
        pixel(*vdp, 17, 0, 255, 0, 0);
        pixel(*vdp, 32, 0, 255, 0, 0); // Metade direita usa o terceiro padrão do grupo.
        pixel(*vdp, 16, 1, 255, 0, 0); // Zoom vertical.
        pixel(*vdp, 18, 16, 255, 0, 0);
        pixel(*vdp, 36, 16, 255, 0, 0); // Quadrante inferior direito.
        pixel(*vdp, 64, 0, 0, 0, 0);
        pixel(*vdp, 80, 0, 0, 0, 85);
        pixel(*vdp, 128, 0, 0, 0, 0);
        check(vdp->readStatus() == 0x64, "Graphics I must report collision and the fifth sprite index");
        vdp->restore(*saved);
        vdp->runMasterTicks(activeTicks - 2);
        pixel(*vdp, 32, 0, 255, 0, 0);
        check(vdp->readStatus() == 0x64, "Graphics I sprite rows and status must survive snapshot restore");
        vdp->setSpriteUnlimited(true);
        vdp->runMasterTicks(SegaVDP::MasterTicksPerFrame);
        pixel(*vdp, 128, 0, 0, 255, 0);
        pixel(*vdp, 200, 0, 0, 0, 0); // O terminador D0 vale mesmo sem limite visual.
        check((vdp->readStatus() & 0x7f) == 0x64, "Unlimited sprites must retain the hardware overflow and collision bits");
    }

    void graphicsIIBackground()
    {
        auto vdp = std::make_unique<SegaVDP>();
        reg(*vdp, 0, 2);
        reg(*vdp, 1, 0x40);
        reg(*vdp, 2, 0x0e);
        reg(*vdp, 3, 0xff);
        reg(*vdp, 4, 3);
        reg(*vdp, 5, 0x7f);
        reg(*vdp, 7, 6);
        write(*vdp, 0x3f80, 1, {0xd0});
        write(*vdp, 0x3800, 1, {1, 9});
        write(*vdp, 0x3900, 1, {1});
        write(*vdp, 0x3a00, 1, {1});
        write(*vdp, 0x0008, 1, {0x80, 0x40});
        write(*vdp, 0x0048, 1, {0x80});
        write(*vdp, 0x0808, 1, {0x40});
        write(*vdp, 0x1008, 1, {0x20});
        write(*vdp, 0x2008, 1, {0x24, 0x36});
        write(*vdp, 0x2048, 1, {0x94});
        write(*vdp, 0x2808, 1, {0x90});
        write(*vdp, 0x3008, 1, {0x5f});
        vdp->runMasterTicks(SegaVDP::MasterTicksPerFrame);
        pixel(*vdp, 0, 0, 0, 170, 0);
        pixel(*vdp, 1, 0, 0, 0, 85);
        pixel(*vdp, 1, 1, 0, 255, 0); // Uma cor por linha do padrão.
        pixel(*vdp, 8, 0, 255, 0, 0);
        pixel(*vdp, 1, 64, 255, 0, 0);
        pixel(*vdp, 0, 64, 85, 0, 0); // A cor zero escolhe o backdrop.
        pixel(*vdp, 2, 128, 0, 0, 255);

        reg(*vdp, 3, 0xfe); // Mascara A6 das cores, mas não dos padrões.
        reg(*vdp, 4, 1);    // Mascara A12 dos padrões, mas não das cores.
        vdp->runMasterTicks(SegaVDP::MasterTicksPerFrame);
        pixel(*vdp, 8, 0, 0, 170, 0);
        pixel(*vdp, 1, 64, 255, 0, 0);
        pixel(*vdp, 0, 128, 0, 0, 255);
        pixel(*vdp, 2, 128, 255, 255, 255);

        auto gg = std::make_unique<SegaVDP>(SegaVDP::Model::GameGear);
        reg(*gg, 0, 2);
        reg(*gg, 1, 0x40);
        reg(*gg, 2, 0x0e);
        reg(*gg, 3, 0x80);
        reg(*gg, 5, 0x7f);
        write(*gg, 0x3f80, 1, {0xd0});
        write(*gg, 0x3800 + 11 * 32 + 6, 1, {9}); // Pixel (48,88) na segunda faixa.
        write(*gg, 0x0848, 1, {0x80});
        write(*gg, 0x2848, 1, {0x20});
        write(*gg, 0x24, 3, {0xf0, 0});
        gg->runMasterTicks(SegaVDP::MasterTicksPerFrame);
        pixel(*gg, 0, 64, 0, 255, 0); // O portátil conserva os bits de endereço mascaráveis no SMS1.
    }

    void rasterAndBackground()
    {
        auto instance = std::make_unique<SegaVDP>();
        auto &vdp = *instance;
        normalTables(vdp);
        reg(vdp, 0, 4);
        reg(vdp, 1, 0x40);
        reg(vdp, 7, 2);
        // Pattern 257: pixel (0,0) is color 5; (7,7) is color 2.
        write(vdp, 257 * 32, 1, {0x80, 0, 0x80, 0});
        write(vdp, 257 * 32 + 28, 1, {0, 1, 0, 0});
        // First tile uses palette 0; the second flips both axes and selects palette 1.
        write(vdp, 0x3800, 1, {1, 1, 1, 0x0f});
        write(vdp, 5, 3, {0x03});
        write(vdp, 0x12, 3, {0x0c});
        write(vdp, 0x15, 3, {0x30});
        vdp.runMasterTicks(SegaVDP::Height * SegaVDP::DotsPerLine * 2 - 1);
        check(vdp.frame().number == 0 && !(vdp.state().status & 0x80), "VBlank arrived early");
        vdp.runMasterTicks(1);
        check(vdp.frame().number == 1 && !(vdp.state().status & 0x80), "Frame publication precedes VBlank IRQ");
        pixel(vdp, 0, 0, 255, 0, 0);
        pixel(vdp, 8, 0, 0, 255, 0);
        pixel(vdp, 15, 7, 0, 0, 255);
        vdp.runMasterTicks(316 * 2);
        check(!(vdp.state().status & 0x80) && !vdp.interrupt(), "VBlank must not latch on line C0");
        vdp.runMasterTicks(2);
        check(vdp.verticalCounter() == 0xc1 && !(vdp.state().status & 0x80),
              "V counter changes before the VBlank status flag");
        vdp.runMasterTicks(2);
        check((vdp.state().status & 0x80) && !vdp.state().frameInterruptPending,
              "VBlank flag must latch on line C1 before the INT phase");
        vdp.runMasterTicks(2);
        check(vdp.state().frameInterruptPending && !vdp.interrupt(), "Frame IRQ remains masked until enabled");
        reg(vdp, 1, 0x60);
        check(vdp.interrupt(), "Enabling pending frame IRQ must assert IRQ");
        check((vdp.readStatus() & 0x80) && !vdp.interrupt(), "Status read must acknowledge IRQ");
        vdp.setRenderTiles(false);
        vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
        pixel(vdp, 0, 0, 0, 255, 0);
        reg(vdp, 1, 0x20);
        vdp.setRenderTiles(true);
        vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
        pixel(vdp, 0, 0, 0, 255, 0);
    }

    void scrolling(bool deferred)
    {
        auto instance = std::make_unique<SegaVDP>();
        auto &vdp = *instance;
        normalTables(vdp);
        reg(vdp, 0, 4);
        reg(vdp, 1, 0x40);
        vdp.deferComposition(deferred);
        // Quatro padrões sólidos distinguem as paridades da linha e da coluna do mapa.
        for (unsigned tile = 1; tile <= 4; ++tile)
        {
            command(vdp, tile * 32, 1);
            for (unsigned row = 0; row < 8; ++row)
                for (unsigned plane = 0; plane < 4; ++plane)
                    vdp.writeData((tile & (1u << plane)) ? 0xff : 0);
        }
        command(vdp, 0x3800, 1);
        for (unsigned row = 0; row < 28; ++row)
            for (unsigned col = 0; col < 32; ++col)
            {
                vdp.writeData(static_cast<std::uint8_t>(1 + (col & 1) + 2 * (row & 1)));
                vdp.writeData(0);
            }
        write(vdp, 1, 3, {0x03, 0x0c, 0x30, 0x3f});
        write(vdp, 16, 3, {0x15});
        reg(vdp, 8, 3);
        reg(vdp, 9, 223);
        vdp.runMasterTicks(SegaVDP::Height * SegaVDP::DotsPerLine * 2);
        pixel(vdp, 0, 0, 0, 0, 0); // The fine-scroll gap uses background palette color zero.
        pixel(vdp, 3, 0, 0, 0, 255);
        pixel(vdp, 3, 1, 255, 0, 0); // y wraps from 223 to 0.
        reg(vdp, 0, 0xc4);
        vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
        pixel(vdp, 0, 0, 0, 0, 255);   // Top rows ignore horizontal scroll.
        pixel(vdp, 192, 0, 255, 0, 0); // Right columns ignore vertical scroll.
        pixel(vdp, 3, 16, 0, 0, 255);  // Horizontal scroll resumes below line 15.
        // Fine scroll splits one tile across the vertical scroll lock at x=192.
        pixel(vdp, 191, 16, 255, 255, 255);
        pixel(vdp, 192, 16, 0, 255, 0);
        reg(vdp, 0, 0x24);
        vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
        pixel(vdp, 0, 0, 85, 85, 85); // Left-column blank uses backdrop.
        pixel(vdp, 8, 0, 0, 0, 255);

        // R9 is captured at frame start, whereas R8 is captured for each scanline.
        reg(vdp, 0, 4);
        reg(vdp, 8, 0);
        reg(vdp, 9, 0);
        vdp.runMasterTicks((SegaVDP::LinesPerFrame - SegaVDP::Height) * SegaVDP::DotsPerLine * 2 + 2);
        reg(vdp, 8, 8);
        reg(vdp, 9, 8);
        vdp.runMasterTicks(SegaVDP::Height * SegaVDP::DotsPerLine * 2 - 2);
        pixel(vdp, 0, 0, 255, 0, 0);
        pixel(vdp, 0, 1, 0, 255, 0);
        vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
        pixel(vdp, 0, 0, 255, 255, 255);
    }

    void fineScrollEdge(bool deferred)
    {
        auto instance = std::make_unique<SegaVDP>();
        auto &vdp = *instance;
        vdp.deferComposition(deferred);
        normalTables(vdp);
        reg(vdp, 6, 3);
        reg(vdp, 0, 4);
        reg(vdp, 1, 0x40);
        // Red priority tiles and a blue background color zero; backdrop is green.
        command(vdp, 32, 1);
        for (unsigned row = 0; row < 8; ++row)
            for (auto value : {0xff, 0, 0, 0})
                vdp.writeData(static_cast<std::uint8_t>(value));
        command(vdp, 0x3800, 1);
        for (unsigned i = 0; i < 32 * 28; ++i)
        {
            vdp.writeData(1);
            vdp.writeData(0x10);
        }
        write(vdp, 0, 3, {0x30, 0x03});
        write(vdp, 16, 3, {0x0c, 0, 0x3f});
        // A white sprite at x=0 checks that the gap has no background priority.
        write(vdp, 64, 1, {0, 0x80, 0, 0});
        write(vdp, 0x3f00, 1, {0xff, 0xd0});
        write(vdp, 0x3f80, 1, {0, 2});
        // Altera R8 no VBlank, antes da captura para a primeira linha.
        vdp.runMasterTicks(SegaVDP::Height * SegaVDP::DotsPerLine * 2);
        for (unsigned fine = 0; fine < 8; ++fine)
        {
            reg(vdp, 8, 8 + fine);
            vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
            if (fine == 0)
                pixel(vdp, 0, 0, 255, 0, 0);
            else
            {
                pixel(vdp, 0, 0, 255, 255, 255);
                for (unsigned x = 1; x < fine; ++x)
                    pixel(vdp, x, 0, 0, 0, 255);
                pixel(vdp, fine, 0, 255, 0, 0);
            }
        }
        reg(vdp, 0, 0x44); // Horizontal scroll is locked on the first 16 lines.
        vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
        pixel(vdp, 1, 0, 255, 0, 0);
        pixel(vdp, 1, 16, 0, 0, 255);
        reg(vdp, 0, 0x24); // Left-column mask uses backdrop, even over the gap and sprite.
        vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
        pixel(vdp, 0, 0, 0, 255, 0);
        pixel(vdp, 1, 0, 0, 255, 0);
        pixel(vdp, 8, 0, 255, 0, 0);
    }

    void sprites(bool deferred)
    {
        auto instance = std::make_unique<SegaVDP>();
        auto &vdp = *instance;
        vdp.deferComposition(deferred);
        normalTables(vdp);
        reg(vdp, 0, 4);
        reg(vdp, 1, 0x40);
        write(vdp, 0x11, 3, {0x03, 0x0c, 0x30});
        // Banco superior de padrões: sprite 0 vermelho, sprite 1 verde.
        for (unsigned tile = 0; tile < 2; ++tile)
        {
            command(vdp, 0x2000 + tile * 32, 1);
            for (unsigned row = 0; row < 8; ++row)
                for (unsigned plane = 0; plane < 4; ++plane)
                    vdp.writeData(plane == tile ? 0xff : 0);
        }
        write(vdp, 0x3f00, 1, {0xff, 0xff, 0xd0});
        write(vdp, 0x3f80, 1, {10, 0, 14, 1});
        vdp.runMasterTicks(SegaVDP::Height * SegaVDP::DotsPerLine * 2);
        pixel(vdp, 10, 0, 255, 0, 0);
        pixel(vdp, 14, 0, 255, 0, 0); // O primeiro sprite tem prioridade.
        pixel(vdp, 20, 0, 0, 255, 0);
        check((vdp.readStatus() & 0x20) != 0, "Overlapping opaque sprites must collide");
        check(!(vdp.readStatus() & 0x60), "Reading status must clear collision and overflow");
        vdp.setRenderSprites(false);
        vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
        pixel(vdp, 10, 0, 0, 0, 0);
        check((vdp.readStatus() & 0x20) != 0, "Hidden sprites must still collide");
        vdp.setRenderSprites(true);
        // Tile de fundo prioritário bloqueia sprites apenas nos pixels não transparentes.
        write(vdp, 0x3f80, 1, {8, 0});
        write(vdp, 32, 1, {0x80, 0, 0, 0});
        write(vdp, 0x3802, 1, {1, 0x10});
        write(vdp, 1, 3, {0x30});
        vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
        pixel(vdp, 8, 0, 0, 0, 255);
        pixel(vdp, 10, 0, 255, 0, 0);
        vdp.setRenderTiles(false);
        vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
        pixel(vdp, 10, 0, 255, 0, 0);

        // Nove sprites com a mesma linha: o nono é visível só com o hack, mas o overflow permanece.
        vdp.setRenderTiles(true);
        command(vdp, 0x3f00, 1);
        for (unsigned i = 0; i < 9; ++i)
            vdp.writeData(0xff);
        vdp.writeData(0xd0);
        command(vdp, 0x3f80, 1);
        for (unsigned i = 0; i < 9; ++i)
        {
            vdp.writeData(static_cast<std::uint8_t>(16 + i * 16));
            vdp.writeData(0);
        }
        vdp.setSpriteUnlimited(false);
        vdp.readStatus();
        vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
        pixel(vdp, 144, 0, 0, 0, 0);
        check((vdp.readStatus() & 0x40) != 0, "Ninth sprite must set overflow with hardware limit");
        vdp.setSpriteUnlimited(true);
        vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
        pixel(vdp, 144, 0, 255, 0, 0);
        check((vdp.readStatus() & 0x40) != 0, "Unlimited sprites must preserve overflow");
        // Shift à esquerda, clip horizontal e tabela terminada por D0.
        write(vdp, 0x3f00, 1, {0xff, 0xd0, 0xff});
        write(vdp, 0x3f80, 1, {4, 0, 100, 0, 120, 0});
        reg(vdp, 0, 0x0c);
        vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
        pixel(vdp, 0, 0, 255, 0, 0);
        pixel(vdp, 4, 0, 0, 0, 0);
        pixel(vdp, 112, 0, 0, 0, 0);
        // 8x16 usa índice par, inclusive quando o índice programado é ímpar.
        reg(vdp, 0, 4);
        reg(vdp, 1, 0x42);
        write(vdp, 0x3f80, 1, {16, 1});
        vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
        pixel(vdp, 16, 0, 255, 0, 0);
        pixel(vdp, 16, 8, 0, 255, 0);
    }

    void spriteStatusEdges(bool deferred)
    {
        constexpr unsigned lineTicks = SegaVDP::DotsPerLine * 2;
        const auto setup = [deferred](SegaVDP &vdp, unsigned y, unsigned x, unsigned count)
        {
            vdp.deferComposition(deferred);
            normalTables(vdp);
            reg(vdp, 0, 4);
            command(vdp, 0x2000, 1);
            for (unsigned row = 0; row < 8; ++row)
                for (auto value : {0xff, 0, 0, 0})
                    vdp.writeData(static_cast<std::uint8_t>(value));
            command(vdp, 0x3f00, 1);
            for (unsigned i = 0; i < count; ++i)
                vdp.writeData(static_cast<std::uint8_t>(y));
            vdp.writeData(0xd0);
            command(vdp, 0x3f80, 1);
            for (unsigned i = 0; i < count; ++i)
            {
                vdp.writeData(static_cast<std::uint8_t>(x));
                vdp.writeData(0);
            }
        };

        // BLK inibe colisões, mas não a seleção de sprites nem o overflow.
        for (bool unlimited : {false, true})
        {
            auto instance = std::make_unique<SegaVDP>();
            auto &vdp = *instance;
            setup(vdp, 0, 16, 9);
            vdp.setSpriteUnlimited(unlimited);
            vdp.runMasterTicks(2 * lineTicks);
            check((vdp.readStatus() & 0x60) == 0x40, "Blanked display must report overflow, but no collision");
            vdp.runMasterTicks(lineTicks);
            check((vdp.readStatus() & 0x60) == 0x40, "Overflow must recur on the next line while blanked");
            vdp.setRenderSprites(false);
            reg(vdp, 1, 0x40);
            vdp.runMasterTicks(lineTicks);
            check((vdp.readStatus() & 0x60) == 0x60, "Display enable restores collisions even when sprites are hidden");
        }

        // A máscara da coluna esquerda também inibe colisões nos pixels 0–7.
        {
            auto instance = std::make_unique<SegaVDP>();
            auto &vdp = *instance;
            setup(vdp, 0xff, 0, 2);
            reg(vdp, 0, 0x24);
            reg(vdp, 1, 0x40);
            vdp.setRenderSprites(false);
            vdp.runMasterTicks(lineTicks);
            check(!(vdp.readStatus() & 0x20), "Overlaps wholly inside the masked column must not collide");
            write(vdp, 0x3f80, 1, {1});
            vdp.runMasterTicks(64);
            write(vdp, 0x3f82, 1, {1});
            vdp.runMasterTicks(lineTicks - 64);
            check(!(vdp.readStatus() & 0x20), "Already fetched X must survive changes to the SAT");
            vdp.runMasterTicks(8 * 2);
            check(!(vdp.readStatus() & 0x20), "Masked pixels must not set collision");
            vdp.runMasterTicks(10 * 2);
            check(!(vdp.readStatus() & 0x20), "Collision must wait for the sprite processing delay");
            vdp.runMasterTicks(2);
            check(vdp.readStatus() & 0x20, "Collision must be detected after the first unmasked pixel");
            reg(vdp, 0, 4);
            vdp.runMasterTicks(lineTicks - 19 * 2);
            vdp.runMasterTicks(24);
            check(vdp.readStatus() & 0x20, "Unmasking the left column restores collisions there");
        }

        // A colisão do último pixel ativo amadurece durante a borda direita.
        {
            auto instance = std::make_unique<SegaVDP>();
            auto &vdp = *instance;
            setup(vdp, 0xff, 255, 2);
            reg(vdp, 1, 0x40);
            vdp.runMasterTicks(265 * 2);
            check(!(vdp.readStatus() & 0x20), "Rightmost collision must not latch early");
            auto saved = std::make_unique<SegaVDP::Snapshot>();
            vdp.snapshot(*saved);
            vdp.runMasterTicks(2);
            check(vdp.readStatus() & 0x20, "Rightmost active pixel must collide in the right border");
            vdp.restore(*saved);
            vdp.runMasterTicks(2);
            check(vdp.readStatus() & 0x20, "Restoring before a delayed collision must preserve its timing");
        }

        // Testes posteriores em hardware contestam a colisão apenas fora da área ativa.
        for (unsigned y : {191u, 240u})
        {
            auto instance = std::make_unique<SegaVDP>();
            auto &vdp = *instance;
            setup(vdp, y, 16, 2);
            reg(vdp, 1, 0x40);
            vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
            check(!(vdp.readStatus() & 0x20), "Sprites wholly outside the active area must not collide");
        }
        {
            auto instance = std::make_unique<SegaVDP>();
            auto &vdp = *instance;
            setup(vdp, 190, 16, 2);
            reg(vdp, 1, 0x40);
            vdp.runMasterTicks(SegaVDP::Height * lineTicks);
            check(vdp.readStatus() & 0x20, "Sprites overlapping on the last active line must collide");
        }
    }

    void lightPhaserSnapshot()
    {
        auto vdp = std::make_unique<SegaVDP>();
        auto saved = std::make_unique<SegaVDP::Snapshot>();
        reg(*vdp, 0, 4);
        write(*vdp, 0x10, 3, {0x3f});
        vdp->setLightPhaserPosition(0, 0);
        vdp->runMasterTicks(2);
        vdp->snapshot(*saved);
        std::uint8_t first = 0, replay = 0;
        check(vdp->takeLightPhaserLatch(first), "Expected pending sensor edge");
        vdp->setLightPhaserPosition(-1, -1);
        vdp->runMasterTicks(128);
        vdp->restore(*saved);
        check(vdp->takeLightPhaserLatch(replay) && first == replay && !vdp->takeLightPhaserLatch(replay),
              "Snapshot must deliver a pending latch exactly once");
        vdp->runMasterTicks(127);
        check(vdp->lightPhaserLight(), "Moving aim must preserve the pulse in flight");
        vdp->runMasterTicks(1);
        check(!vdp->lightPhaserLight(), "Snapshot must not restore old aim");
        saved->phaserPulse = 65;
        bool rejected = false;
        try
        {
            vdp->restore(*saved);
        }
        catch (const std::invalid_argument &)
        {
            rejected = true;
        }
        check(rejected && !vdp->lightPhaserLight(), "Invalid pulse length must be rejected");
    }

    void sms1DisplayResume()
    {
        constexpr unsigned ticks = SegaVDP::DotsPerLine * 2;
        // SAT deslocada, sem sprites selecionáveis. Apenas uma fileira
        // opaca no plano 3 do tile 5, no banco superior.
        const auto setup = [](SegaVDP &vdp, unsigned y)
        {
            normalTables(vdp);
            reg(vdp, 5, 0x7d);
            reg(vdp, 0, 4);
            reg(vdp, 1, 0x40);
            write(vdp, 0x3e00, 1, {0xd0});
            write(vdp, 0x3e84, 1, {static_cast<std::uint8_t>(y)});
            write(vdp, 0x3e89, 1, {5});
            write(vdp, 0x2000 + 5 * 32 + 3 * 4 + 3, 1, {0x01});
            vdp.runMasterTicks(32 * ticks + 100);
            reg(vdp, 1, 0);
            vdp.runMasterTicks(24 * ticks - 104);
        };
        auto sms = std::make_unique<SegaVDP>();
        setup(*sms, 40);
        auto saved = std::make_unique<SegaVDP::Snapshot>();
        sms->snapshot(*saved);
        for (int pass = 0; pass < 2; ++pass)
        {
            auto pending = std::make_unique<SegaVDP::Snapshot>();
            reg(*sms, 1, 0x40);
            sms->runMasterTicks(ticks + 3);
            check(!(sms->readStatus() & 0x60), "Resume must not set collision early or overflow");
            sms->snapshot(*pending);
            for (int replay = 0; replay < 2; ++replay)
            {
                sms->runMasterTicks(1);
                check((sms->readStatus() & 0x60) == 0x20, "Resume collision missing");
                sms->runMasterTicks(10 * ticks);
                check(!(sms->readStatus() & 0x60), "Resume collision must be one-shot");
                sms->restore(*pending);
            }
            sms->restore(*saved);
        }
        for (unsigned y : {24u, 32u, 39u, 40u, 48u, 56u})
        {
            auto vdp = std::make_unique<SegaVDP>();
            setup(*vdp, y);
            reg(*vdp, 1, 0x40);
            vdp->runMasterTicks(2 * ticks);
            const bool expected = y == 32 || y == 40 || y == 48;
            check(bool(vdp->readStatus() & 0x20) == expected, "Wrong refresh interval or pattern row");
        }
        for (auto model : {SegaVDP::Model::MasterSystem, SegaVDP::Model::GameGear})
        {
            auto vdp = std::make_unique<SegaVDP>(model);
            setup(*vdp, 40);
            if (model == SegaVDP::Model::MasterSystem)
                vdp->runMasterTicks(32); // Reativação depois de começar o desenho.
            reg(*vdp, 1, 0x40);
            vdp->runMasterTicks(2 * ticks);
            check(!(vdp->readStatus() & 0x20), "Unexpected collision on late resume or Game Gear");
        }
        write(*sms, 0x3e89, 1, {6});
        reg(*sms, 1, 0x40);
        sms->runMasterTicks(2 * ticks);
        check(!(sms->readStatus() & 0x20), "Transparent pattern must not trigger resume collision");
    }

    void midTileWrites()
    {
        for (auto model : {SegaVDP::Model::MasterSystem, SegaVDP::Model::GameGear})
        {
            auto instance = std::make_unique<SegaVDP>(model);
            auto &vdp = *instance;
            const bool gg = model == SegaVDP::Model::GameGear;
            const unsigned start = gg ? (24 * SegaVDP::DotsPerLine + 48) * 2 : 0;
            const unsigned name = gg ? 0x38cc : 0x3800;
            normalTables(vdp);
            vdp.setRenderSprites(false);
            reg(vdp, 0, 4);
            reg(vdp, 1, 0x40);
            if (gg)
                write(vdp, 2, 3, {15, 0, 240, 0, 0, 15});
            else
                write(vdp, 1, 3, {3, 12, 48});
            write(vdp, name, 1, {1, 0});
            write(vdp, 32, 1, {0xff, 0});
            write(vdp, 64, 1, {0x0c, 0xf3});
            vdp.runMasterTicks(start + 3);
            // Escrita entre os dois ticks do segundo pixel do mesmo tile.
            write(vdp, 33, 1, {0xff});
            vdp.runMasterTicks(2);
            write(vdp, name, 1, {2});
            vdp.runMasterTicks(2);
            write(vdp, name + 1, 1, {2}); // Espelha horizontalmente.
            vdp.runMasterTicks(2);
            auto saved = std::make_unique<SegaVDP::Snapshot>();
            vdp.snapshot(*saved);
            write(vdp, 64, 1, {0xff, 0});
            vdp.runMasterTicks(2);
            vdp.restore(*saved);
            vdp.runMasterTicks(2);
            write(vdp, name + 1, 1, {0});
            vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame - start - 11);
            // As escritas disputam a mesma janela. A célula já capturada não muda.
            for (unsigned x = 0; x < 8; ++x)
                pixel(vdp, x, 0, 255, 0, 0);
            check(vdp.state().vram[33] == 0 && vdp.state().vram[name] == 1,
                  "Superseded VRAM requests must not rewrite earlier addresses");
        }
    }

    void midLinePaletteAndMasks(bool deferred)
    {
        auto saved = std::make_unique<SegaVDP::Snapshot>();
        {
            auto sms = std::make_unique<SegaVDP>();
            auto &vdp = *sms;
            vdp.deferComposition(deferred);
            normalTables(vdp);
            reg(vdp, 0, 4);
            reg(vdp, 1, 0x40);
            reg(vdp, 8, 8);
            write(vdp, 0x383e, 1, {0, 1}); // Com scroll, x=0 começa no tile 256.
            write(vdp, 0x3800, 1, {1, 0});
            write(vdp, 0x2000, 1, {0xff, 0, 0xff, 0});
            write(vdp, 32, 1, {0, 0xff, 0, 0});
            write(vdp, 1, 3, {0x03, 0x3f, 0, 0x0c, 0x3f});
            vdp.runMasterTicks(2);
            reg(vdp, 3, 0x7f);
            vdp.runMasterTicks(2);
            reg(vdp, 3, 0xff);
            reg(vdp, 4, 3);
            vdp.runMasterTicks(2);
            write(vdp, 5, 3, {0x30});
            vdp.snapshot(*saved);
            reg(vdp, 2, 0);
            reg(vdp, 4, 7);
            write(vdp, 5, 3, {0});
            vdp.restore(*saved);
            vdp.runMasterTicks(2);
            reg(vdp, 0, 0x44); // Trava o scroll horizontal nas primeiras 16 linhas.
            vdp.runMasterTicks(2);
            reg(vdp, 2, 0);
            vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame - 10);
            pixel(vdp, 0, 0, 255, 255, 255);
            pixel(vdp, 1, 0, 255, 255, 255);
            pixel(vdp, 2, 0, 255, 255, 255);
            for (unsigned x = 3; x < 8; ++x)
                pixel(vdp, x, 0, 0, 0, 255); // CRAM continua viva durante o tile.
            pixel(vdp, 8, 0, 255, 255, 255);
            pixel(vdp, 16, 0, 0, 0, 0);
        }
        {
            auto gg = std::make_unique<SegaVDP>(SegaVDP::Model::GameGear);
            write(*gg, 0x20, 3, {0x0f, 0});
            gg->runMasterTicks((24 * SegaVDP::DotsPerLine + 48) * 2);
            write(*gg, 0x20, 3, {0xf0});
            gg->snapshot(*saved);
            write(*gg, 0x20, 3, {0, 15});
            gg->restore(*saved);
            gg->runMasterTicks(2);
            gg->writeData(0); // Só a gravação ímpar efetiva o verde.
            gg->runMasterTicks(SegaVDP::MasterTicksPerFrame);
            pixel(*gg, 0, 0, 255, 0, 0);
            pixel(*gg, 1, 0, 0, 255, 0);
        }
    }

    void sms2TableAddresses()
    {
        auto instance = std::make_unique<SegaVDP>(SegaVDP::Model::MasterSystem2, true);
        auto &vdp = *instance;
        check(vdp.linesPerFrame() == SegaVDP::PalLinesPerFrame, "SMS2 must preserve PAL timing");
        reg(vdp, 0, 4);
        reg(vdp, 1, 0x40);
        reg(vdp, 2, 0x0e);
        reg(vdp, 3, 0);
        reg(vdp, 4, 0);
        write(vdp, 0x3c00, 1, {0, 1});
        write(vdp, 0x2000, 1, {0x80, 0, 0x80, 0});
        write(vdp, 5, 3, {0x3f});
        vdp.runMasterTicks(vdp.linesPerFrame() * SegaVDP::DotsPerLine * 2);
        pixel(vdp, 0, 128, 255, 255, 255);

        // A tabela estendida começa em $3700. A última linha usa a linha 27 do mapa.
        vdp.deferComposition(true);
        reg(vdp, 0, 0x06); // Mantém a primeira coluna visível para verificar o pixel x=0.
        reg(vdp, 1, 0x30); // Desliga a imagem durante a carga direta da VRAM.
        write(vdp, 0x3700, 1, {0, 1});
        write(vdp, 0x3dc0, 1, {0, 1});
        write(vdp, 0x201c, 1, {0x80, 0, 0x80, 0});
        constexpr unsigned ticks = SegaVDP::DotsPerLine * 2;
        reg(vdp, 1, 0x70);
        vdp.runMasterTicks(258 * ticks);
        check(vdp.verticalCounter() == 2, "PAL 224-line counter must wrap through 02");
        vdp.runMasterTicks(ticks);
        check(vdp.verticalCounter() == 0xca, "PAL 224-line counter must jump to CA");
        check(vdp.frame().height == 224 && !vdp.completedRaster(), "SMS2 must present all 224 lines on CPU");
        pixel(vdp, 0, 0, 255, 255, 255);
        pixel(vdp, 0, 223, 255, 255, 255);
    }

    void sms1TableMasks()
    {
        // R2 bit 0 controla o espelhamento das linhas 16–27 do mapa.
        {
            auto instance = std::make_unique<SegaVDP>();
            auto &vdp = *instance;
            normalTables(vdp);
            reg(vdp, 0, 4);
            reg(vdp, 1, 0x40);
            for (unsigned tile = 1; tile <= 2; ++tile)
            {
                command(vdp, tile * 32, 1);
                for (unsigned row = 0; row < 8; ++row)
                    for (unsigned plane = 0; plane < 4; ++plane)
                        vdp.writeData(plane == tile - 1 ? 0xff : 0);
            }
            write(vdp, 0x3800, 1, {1, 0});
            write(vdp, 0x3c00, 1, {2, 0});
            write(vdp, 1, 3, {0x03, 0x0c});
            vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
            pixel(vdp, 0, 128, 0, 255, 0);
            reg(vdp, 2, 0x0e);
            vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
            pixel(vdp, 0, 128, 255, 0, 0);
        }
        // R3 e R4 afetam os dois pares de bitplanes de forma independente.
        {
            auto instance = std::make_unique<SegaVDP>();
            auto &vdp = *instance;
            normalTables(vdp);
            reg(vdp, 0, 4);
            reg(vdp, 1, 0x40);
            write(vdp, 0x3800, 1, {0, 1});
            write(vdp, 0x2000, 1, {0x80, 0, 0x80, 0});
            write(vdp, 1, 3, {0x03, 0, 0, 0x0c, 0x3f});
            vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
            pixel(vdp, 0, 0, 255, 255, 255);
            reg(vdp, 3, 0x7f);
            vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
            pixel(vdp, 0, 0, 0, 255, 0);
            reg(vdp, 3, 0xff);
            reg(vdp, 4, 3);
            vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
            pixel(vdp, 0, 0, 255, 0, 0);

            // R4 redireciona o plano 3 para 0x0003. Alterar o endereço original
            // não afeta o pixel até a máscara de R4 mudar.
            write(vdp, 9, 3, {0x30});
            write(vdp, 0x0003, 1, {0x80});
            vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame * 2);
            pixel(vdp, 0, 0, 0, 0, 255);
            write(vdp, 0x0003, 1, {0});
            vdp.runMasterTicks(64);
            write(vdp, 0x2003, 1, {0x80});
            vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame * 2 - 64);
            pixel(vdp, 0, 0, 255, 0, 0);
        }
        // R5 bit 0 seleciona a metade da SAT usada para X e índice de padrão.
        {
            auto instance = std::make_unique<SegaVDP>();
            auto &vdp = *instance;
            normalTables(vdp);
            reg(vdp, 0, 4);
            reg(vdp, 1, 0x40);
            vdp.setRenderTiles(false);
            write(vdp, 0x3f00, 1, {16, 0xd0});
            write(vdp, 0x3f80, 1, {32, 1});
            write(vdp, 0x3a00, 1, {0x80, 0, 0, 0});
            write(vdp, 0x2020, 1, {0, 0x80, 0, 0});
            write(vdp, 17, 3, {0x03, 0x0c});
            vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
            pixel(vdp, 32, 17, 0, 255, 0);
            reg(vdp, 5, 0x7e);
            vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
            pixel(vdp, 16, 17, 255, 0, 0);
            pixel(vdp, 32, 17, 0, 0, 0);
        }
        // Os bits 1 e 0 de R6 mascaram A12 e A11 do padrão de sprite.
        {
            auto instance = std::make_unique<SegaVDP>();
            auto &vdp = *instance;
            normalTables(vdp);
            reg(vdp, 0, 4);
            reg(vdp, 1, 0x40);
            vdp.setRenderTiles(false);
            write(vdp, 0x3f00, 1, {0xff, 0xd0});
            write(vdp, 0x3f80, 1, {16, 0xc0});
            for (unsigned i = 0; i < 4; ++i)
            {
                command(vdp, 0x2000 + i * 0x0800, 1);
                for (unsigned plane = 0; plane < 4; ++plane)
                    vdp.writeData(((i + 1) & (1u << plane)) ? 0x80 : 0);
            }
            write(vdp, 17, 3, {0x03, 0x0c, 0x30, 0x3f});
            for (unsigned i = 0; i < 4; ++i)
            {
                reg(vdp, 6, 4 + i);
                // R6 no dot zero já não altera o sprite preparado no HBlank anterior.
                vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame * 2);
                const unsigned colors[4][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 255}};
                pixel(vdp, 16, 0, colors[i][0], colors[i][1], colors[i][2]);
            }
        }
    }

    void spriteSelectionPipeline()
    {
        auto instance = std::make_unique<SegaVDP>();
        auto &vdp = *instance;
        normalTables(vdp);
        reg(vdp, 0, 4);
        reg(vdp, 1, 0x40);
        vdp.setRenderTiles(false);
        write(vdp, 0x3f00, 1, {0, 0xd0});
        write(vdp, 0x3f80, 1, {16, 0});
        write(vdp, 0x2000, 1, {0xff, 0, 0, 0});
        write(vdp, 17, 3, {0x03, 0x0c});

        // X já foi capturado no dot 256. As novas escritas chegam por slots distintos.
        constexpr unsigned selectedTicks = (SegaVDP::Width + 1) * 2;
        vdp.runMasterTicks(selectedTicks);
        write(vdp, 0x3f00, 1, {0xd0});
        vdp.runMasterTicks(50);
        write(vdp, 0x3f80, 1, {32});
        vdp.runMasterTicks(64);
        write(vdp, 0x2000, 1, {0});
        vdp.runMasterTicks(64);
        write(vdp, 0x2001, 1, {0xff});
        vdp.runMasterTicks(SegaVDP::Height * SegaVDP::DotsPerLine * 2 - selectedTicks - 178);
        pixel(vdp, 16, 1, 255, 0, 0);
        pixel(vdp, 32, 1, 0, 0, 0);
        pixel(vdp, 32, 2, 0, 0, 0);

        // A última linha do quadro prepara a primeira linha ativa do seguinte.
        write(vdp, 0x3f00, 1, {0xff, 0xd0});
        vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
        pixel(vdp, 32, 0, 0, 255, 0);
    }

    void spriteFetchReplay()
    {
        for (bool unlimited : {false, true})
        {
            auto instance = std::make_unique<SegaVDP>();
            auto &vdp = *instance;
            normalTables(vdp);
            vdp.setSpriteUnlimited(unlimited);
            reg(vdp, 0, 4);
            write(vdp, 0x3f00, 1, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0xd0});
            write(vdp, 0x3f80, 1, {8, 0, 16, 0, 24, 0, 32, 0, 40, 0, 48, 0, 56, 0, 64, 0, 64, 0});
            write(vdp, 0x2000, 1, {0x80, 0, 0x40, 0});
            reg(vdp, 1, 0x40);
            vdp.runMasterTicks(2);
            write(vdp, 0x3f08, 1, {0xd0}); // Y do nono sprite já foi capturado.
            vdp.runMasterTicks(260 * 2);
            auto saved = std::make_unique<SegaVDP::Snapshot>();
            vdp.snapshot(*saved);
            check(saved->chip.fetchedSprites[0].planes[0] == 0x80 &&
                      saved->chip.fetchedSprites[0].planes[2] == 0,
                  "Sprite planes must use separate slots");
            for (int pass = 0; pass < 2; ++pass)
            {
                if (pass)
                    vdp.restore(*saved);
                // O slot 280 fica entre as buscas dos primeiros e últimos quatro sprites.
                write(vdp, 0x3f8e, 1, {8});
                vdp.runMasterTicks((342 - 261 + 20) * 2);
                check((vdp.readStatus() & 0x60) == 0x60, "Eighth sprite must use the new X, ninth must overflow");
                check(vdp.state().fetchedSprites[0].planes[2] == 0x40, "High planes lost on replay");
            }
        }
    }

    void spriteOverflowTiming()
    {
        auto instance = std::make_unique<SegaVDP>();
        auto &vdp = *instance;
        normalTables(vdp);
        reg(vdp, 0, 4);
        reg(vdp, 1, 0x40);
        command(vdp, 0x3f00, 1);
        for (unsigned i = 0; i < 9; ++i)
            vdp.writeData(0);
        vdp.writeData(0xd0);
        // A leitura antes do evento não deve observar overflow; a seguinte deve.
        vdp.runMasterTicks(317 * 2);
        check(!(vdp.readStatus() & 0x40), "Overflow must not be signalled while the next line is still being prepared");
        vdp.runMasterTicks(2);
        check(vdp.readStatus() & 0x40, "Overflow is signalled in HBlank for the selected next line");
        vdp.runMasterTicks(2);
        check(!(vdp.readStatus() & 0x40), "Reading status clears overflow until the next event");
    }

    void gameGearInitialLineInterrupt()
    {
        auto gg = std::make_unique<SegaVDP>(SegaVDP::Model::GameGear);
        constexpr unsigned lineTicks = SegaVDP::DotsPerLine * 2;
        gg->runMasterTicks(SegaVDP::MasterTicksPerFrame + 100 * lineTicks);
        gg->readStatus();
        reg(*gg, 0, 0x36);
        gg->runMasterTicks(4 * lineTicks);
        check(!gg->interrupt(), "Game Gear must not trigger H-INT before the first R10 write");
        reg(*gg, 10, 0);
        gg->runMasterTicks(SegaVDP::MasterTicksPerFrame - 104 * lineTicks);
        check(gg->interrupt(), "Game Gear must honor R10 after the next VBlank reload");
    }

    void lineInterrupts()
    {
        auto instance = std::make_unique<SegaVDP>();
        auto &vdp = *instance;
        constexpr unsigned lineTicks = SegaVDP::DotsPerLine * 2;
        constexpr unsigned hblankTicks = 319 * 2 + 2;
        reg(vdp, 10, 3);
        // O contador é carregado durante VBlank, mesmo com a interrupção desabilitada.
        vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
        vdp.readStatus();
        check(vdp.state().lineCounter == 2 && !vdp.interrupt(), "The first active-line count occurs during the preceding HBlank");
        vdp.runMasterTicks(2 * lineTicks + hblankTicks - 1);
        check(!vdp.state().lineInterruptPending && vdp.state().lineCounter == 0, "Line IRQ must not trigger early");
        vdp.runMasterTicks(1);
        check(vdp.state().lineInterruptPending && vdp.state().lineCounter == 3 && !vdp.interrupt(),
              "Line counter underflow latches while disabled and reloads R10");
        reg(vdp, 0, 0x10);
        check(vdp.interrupt(), "Enabling a pending line interrupt must assert IRQ");
        reg(vdp, 0, 0);
        check(!vdp.interrupt() && vdp.state().lineInterruptPending, "Disabling IRQ preserves pending line interrupt");
        reg(vdp, 0, 0x10);
        check(!(vdp.readStatus() & 0x80) && !vdp.interrupt(), "Status acknowledges line interrupt without VBlank flag");
        // Uma escrita após a IRQ aguarda a próxima captura de R8.
        reg(vdp, 8, 8);
        vdp.runMasterTicks(lineTicks);
        check(vdp.state().horizontalScroll == 8, "A line IRQ handler must update scroll for the next scanline");
        reg(vdp, 10, 1);
        vdp.runMasterTicks(2 * lineTicks);
        check(!vdp.state().lineInterruptPending && vdp.state().lineCounter == 0, "R10 write must not immediately change counter");
        vdp.runMasterTicks(lineTicks);
        check(vdp.state().lineInterruptPending && vdp.state().lineCounter == 1, "Underflow reloads the new R10 value");
        vdp.readStatus();
        vdp.runMasterTicks(lineTicks);
        check(!vdp.interrupt(), "Reload value one waits for two scanlines");
        vdp.runMasterTicks(lineTicks);
        check(vdp.interrupt(), "Reloaded line interrupt must recur");
        vdp.runMasterTicks((SegaVDP::Height - 8) * lineTicks + 4);
        check((vdp.state().status & 0x80) && vdp.state().lineInterruptPending, "Frame and line interrupts can both be pending");
        check((vdp.readStatus() & 0x80) && !vdp.interrupt(), "Status read acknowledges both interrupt sources");
    }

    void horizontalTiming()
    {
        auto instance = std::make_unique<SegaVDP>();
        auto &vdp = *instance;
        reg(vdp, 0, 0x10);
        reg(vdp, 10, 0);
        vdp.runMasterTicks(316 * 2);
        reg(vdp, 8, 8);
        check(!vdp.interrupt() && vdp.verticalCounter() == 0, "HBlank events must not happen early");
        vdp.runMasterTicks(2);
        check(vdp.verticalCounter() == 1 && !vdp.interrupt(), "V counter advances before the line interrupt");
        vdp.runMasterTicks(4);
        check(vdp.state().horizontalScroll == 8 && !vdp.interrupt(), "R8 must be latched before HINT");
        reg(vdp, 8, 16);
        vdp.runMasterTicks(2);
        check(vdp.interrupt() && vdp.state().horizontalScroll == 8 && vdp.verticalCounter() == 1,
              "HINT must occur after R8 latch");
        vdp.readStatus();
        vdp.runMasterTicks(SegaVDP::DotsPerLine * 2);
        check(vdp.state().horizontalScroll == 16, "R8 writes after the latch apply on the following line");
        vdp.runMasterTicks(260 * SegaVDP::DotsPerLine * 2 - 8);
        check(vdp.verticalCounter() == 0xff, "Final V counter value before frame wrap");
        vdp.runMasterTicks(2);
        check(vdp.verticalCounter() == 0, "V counter wraps during the last horizontal blank");
    }

    void horizontalCounterSequence()
    {
        SegaVDP vdp;
        // The counter advances every two dots and skips 94–E8 during retrace.
        vdp.runMasterTicks(2 * 293);
        check(vdp.horizontalCounter() == 0x93, "H counter before retrace");
        vdp.runMasterTicks(4);
        check(vdp.horizontalCounter() == 0xe9, "H counter jumps from 93 to E9");
        vdp.runMasterTicks(2 * 44);
        check(vdp.horizontalCounter() == 0xff, "H counter reaches FF before wrap");
        vdp.runMasterTicks(4);
        check(vdp.horizontalCounter() == 0, "H counter wraps to zero");
    }

    void verticalCounter()
    {
        auto instance = std::make_unique<SegaVDP>();
        auto &vdp = *instance;
        for (unsigned line = 0; line < SegaVDP::LinesPerFrame; ++line)
        {
            const unsigned expected = line <= 0xda ? line : line - 6;
            check(vdp.verticalCounter() == expected, "NTSC vertical counter sequence");
            vdp.runMasterTicks(SegaVDP::DotsPerLine * 2);
        }
        check(vdp.verticalCounter() == 0, "Vertical counter returns to zero at next frame");
    }

    std::vector<std::uint8_t> videoState(const SegaVDP &vdp)
    {
        auto snapshot = std::make_unique<SegaVDP::Snapshot>();
        vdp.snapshot(*snapshot);
        std::vector<std::uint8_t> bytes;
        R2SEGA8::Core::StateArchive archive(bytes);
        snapshot->stateArchive(archive);
        archive(snapshot->gameGearCram, snapshot->gameGearCramLatch);
        return bytes;
    }

    void thinSkyDithering(bool deferred)
    {
        auto sms = std::make_unique<SegaVDP>();
        sms->deferComposition(deferred);
        normalTables(*sms);
        reg(*sms, 0, 4);
        write(*sms, 0x3f00, 1, {0xd0});
        write(*sms, 0, 3, {0, 0x10}); // Black and dark blue.
        // Two isolated bands: four alternating dots, then a full tile.
        write(*sms, 4, 1, {0xa0});
        write(*sms, 8, 1, {0x50});
        write(*sms, 16, 1, {0xaa});
        write(*sms, 20, 1, {0x55});
        write(*sms, 28, 1, {0xaa}); // A single line must retain its detail.
        sms->setVideoFilters(true, false);
        reg(*sms, 1, 0x40);
        sms->runMasterTicks(SegaVDP::MasterTicksPerFrame);
        for (unsigned x = 0; x < 8; ++x)
        {
            for (unsigned y : {1u, 2u})
                pixel(*sms, x, y, 0, 0, x < 4 ? 42 : 0);
            pixel(*sms, x, 3, 0, 0, 0);
            for (unsigned y : {4u, 5u})
                pixel(*sms, x, y, 0, 0, 42);
            pixel(*sms, x, 7, 0, 0, x % 2 ? 0 : 85);
        }
    }

    void mode4Filters(bool deferred)
    {
        for (auto model : {SegaVDP::Model::MasterSystem, SegaVDP::Model::GameGear})
            for (unsigned pattern : {0xaau, 0xccu})
            {
                auto instance = std::make_unique<SegaVDP>(model);
                auto &vdp = *instance;
                vdp.deferComposition(deferred);
                const bool gg = model == SegaVDP::Model::GameGear;
                const unsigned x = gg ? 0 : 48, y = gg ? 0 : 24;
                normalTables(vdp);
                reg(vdp, 0, 4);
                if (gg)
                {
                    write(vdp, 0, 3, {15, 0, 0, 15});
                    write(vdp, 34, 3, {240, 0});
                }
                else
                {
                    write(vdp, 0, 3, {3, 48});
                    write(vdp, 17, 3, {12});
                }
                for (unsigned row = 0; row < 8; ++row)
                {
                    const auto mask = static_cast<std::uint8_t>(row & 1 ? ~pattern : pattern);
                    write(vdp, row * 4, 1, {mask});
                    write(vdp, 32 + row * 4, 1, {0xaa}); // Stripes, not a checkerboard.
                    write(vdp, 0x2000 + row * 4, 1, {mask});
                    write(vdp, 0x2020 + row * 4, 1, {0xff});
                }
                write(vdp, 0x3800 + 3 * 64 + 8 * 2, 1, {0, 0x10, 1, 0});
                // Third sprite: a minimal 4x2 or 6x2 mesh and an isolated row.
                const unsigned span = pattern == 0xaa ? 4 : 6;
                const unsigned bits = 0xffu << (8 - span);
                write(vdp, 0x2040, 1, {static_cast<std::uint8_t>(pattern & bits)});
                write(vdp, 0x2044, 1, {static_cast<std::uint8_t>(~pattern & bits)});
                write(vdp, 0x2050, 1, {static_cast<std::uint8_t>(pattern)});
                write(vdp, 0x3f00, 1, {23, 23, 23, 0xd0});
                write(vdp, 0x3f80, 1, {48, 0, 64, 1, 80, 2});
                reg(vdp, 1, 0x40);
                auto initial = std::make_unique<SegaVDP::Snapshot>();
                vdp.snapshot(*initial);
                vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
                const auto reference = videoState(vdp);
                const unsigned gap = pattern == 0xaa ? 1 : 2;
                pixel(vdp, x, y, 0, 255, 0);
                pixel(vdp, x + gap, y, 255, 0, 0);
                vdp.restore(*initial);
                vdp.setVideoFilters(true, false);
                vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
                pixel(vdp, x + 8, y, 127, 0, 127);
                pixel(vdp, x, y, 0, 255, 0);
                pixel(vdp, x + 24, y + 3, 0, 0, 255);
                vdp.setVideoFilters(false, true);
                pixel(vdp, x + 8, y, 0, 0, 255);
                pixel(vdp, x, y, 0, 127, 127);
                pixel(vdp, x + gap, y, 127, 127, 0);
                pixel(vdp, x + 16, y, 0, 127, 127);
                pixel(vdp, x + 16 + gap, y, 0, 127, 127);
                for (unsigned row = 0; row < 2; ++row)
                    for (unsigned col = 0; col < span; ++col)
                    {
                        const bool blue = bool(pattern & (0x80u >> col)) != bool(row);
                        pixel(vdp, x + 32 + col, y + row, blue ? 0 : 127, 127, blue ? 127 : 0);
                    }
                pixel(vdp, x + 32, y + 4, 0, 255, 0);
                pixel(vdp, x + 32 + gap, y + 4, 255, 0, 0);
                vdp.setVideoFilters(true, true);
                pixel(vdp, x, y, 63, 127, 63);
                pixel(vdp, x + gap, y, 63, 127, 63);
                check(videoState(vdp) == reference, "Presentation filters changed the emulated state");
                vdp.snapshot(*initial, true);
                vdp.restore(*initial);
                pixel(vdp, x, y, 63, 127, 63);
                vdp.runMasterTicks(SegaVDP::MasterTicksPerFrame);
                vdp.setVideoFilters(false, false);
                pixel(vdp, x, y, 0, 255, 0);
                pixel(vdp, x + gap, y, 255, 0, 0);
            }
    }

    void mode4Slots()
    {
        for (auto model : {SegaVDP::Model::MasterSystem, SegaVDP::Model::GameGear})
        {
            auto instance = std::make_unique<SegaVDP>(model);
            auto &vdp = *instance;
            normalTables(vdp);
            reg(vdp, 0, 4);
            write(vdp, 0x3fff, 1, {0xa5, 0x5a});
            write(vdp, 0x3808, 1, {1, 0});
            write(vdp, 32, 1, {0xff, 0, 0, 0});
            reg(vdp, 1, 0x40);
            vdp.runMasterTicks(2);
            command(vdp, 0x3fff, 0);
            vdp.runMasterTicks(51);
            check(vdp.state().accessPending && vdp.state().readBuffer == 0 && !vdp.state().address,
                  "Prefetch must wait for dot 26 and wrap the pointer");
            auto saved = std::make_unique<SegaVDP::Snapshot>();
            vdp.snapshot(*saved);
            for (int pass = 0; pass < 2; ++pass)
            {
                if (pass)
                    vdp.restore(*saved);
                vdp.runMasterTicks(1);
                check(!vdp.state().accessPending && vdp.readData() == 0xa5, "Timed prefetch mismatch");
                vdp.runMasterTicks(63);
                check(vdp.state().accessPending && vdp.state().readBuffer == 0xa5, "Read buffer changed early");
                vdp.runMasterTicks(1);
                check(!vdp.state().accessPending && vdp.state().readBuffer == 0x5a, "Dot 58 must complete read");
            }
            vdp.restore(*saved);
            // Mapa da coluna 4 no dot 24, escrita no 26 e planos baixos no 28.
            write(vdp, 32, 1, {0x80});
            check(vdp.state().vram[32] == 0xff, "VRAM write bypassed the slot");
            vdp.snapshot(*saved);
            vdp.runMasterTicks(5);
            check(vdp.state().vram[32] == 0x80 && vdp.state().tiles[0].pixels == 0x10000000,
                  "Pattern fetch did not see the intervening write");
            const auto reference = videoState(vdp);
            vdp.restore(*saved);
            vdp.runMasterTicks(5);
            check(videoState(vdp) == reference, "Mid-fetch snapshot did not replay");
        }
    }

    // Os dois grupos de buscas de sprites e a leitura da SAT ocupam a VRAM.
    // Um T-state pode atravessar o primeiro dot livre ou terminar logo antes.
    void checkHBlankAccess(bool deferred)
    {
        auto vdp = std::make_unique<SegaVDP>();
        normalTables(*vdp);
        reg(*vdp, 0, 0x14);
        reg(*vdp, 1, 0x60);
        vdp->deferComposition(deferred);
        unsigned elapsed = 0;
        for (const unsigned slot : {280u, 314u, 336u})
        {
            const unsigned start = slot == 280 ? 267 : slot == 314 ? 291
                                                                   : 321;
            vdp->runMasterTicks(start * 2 - elapsed);
            elapsed = start * 2;
            const auto value = static_cast<std::uint8_t>(slot);
            write(*vdp, slot, 1, {value});
            for (; elapsed < (slot + 1) * 2; elapsed += 3)
            {
                check(vdp->state().accessPending && vdp->state().vram[slot] == 0, "Early HBlank write");
                vdp->runMasterTicks(3);
            }
            check(!vdp->state().accessPending && vdp->state().vram[slot] == value, "Missed HBlank write");
        }
    }

    void checkMasterClock(bool pal, bool gameGear, bool deferred = false)
    {
        auto create = [&]
        {
            auto vdp = gameGear ? std::make_unique<SegaVDP>(SegaVDP::Model::GameGear)
                                : std::make_unique<SegaVDP>(pal);
            normalTables(*vdp);
            reg(*vdp, 0, 0x14);
            reg(*vdp, 1, 0x60);
            reg(*vdp, 10, 5);
            command(*vdp, 0, 1);
            for (unsigned i = 0; i < 0x4000; ++i)
                vdp->writeData(static_cast<std::uint8_t>(i * 37 + i / 256));
            command(*vdp, 0, 3);
            for (unsigned i = 0; i < 64; ++i)
                vdp->writeData(0xff);
            if (!gameGear && !deferred)
                vdp->setLightPhaserPosition(60, 10);
            return vdp;
        };
        auto single = create(), grouped = create();
        grouped->deferComposition(deferred);
        constexpr unsigned lineTicks = SegaVDP::DotsPerLine * 2;
        unsigned elapsed = 0;
        auto advance = [&](unsigned ticks)
        {
            for (unsigned i = 0; i < ticks; ++i)
                single->runMasterTicks(1);
            grouped->runMasterTicks(ticks);
            elapsed += ticks;
            const auto &s = single->state(), &g = grouped->state();
            check(g.masterPhase == (elapsed & 1) && g.dot == elapsed / 2 % SegaVDP::DotsPerLine &&
                      g.line == elapsed / lineTicks % grouped->linesPerFrame(),
                  "Master clock drift");
            check(g.status == s.status && grouped->interrupt() == single->interrupt() &&
                      grouped->lightPhaserLight() == single->lightPhaserLight(),
                  "VDP signal mismatch");
        };
        advance(0);
        advance(1);
        advance(0);
        advance(2);
        // Três ticks por T-state, alternando entre um e dois dots.
        for (unsigned i = 0; i < lineTicks * single->linesPerFrame() / 3; ++i)
        {
            advance(3);
            if (i % 997 == 0)
            {
                check(grouped->readStatus() == single->readStatus(), "VDP status mismatch");
                reg(*grouped, 8, i);
                reg(*single, 8, i);
            }
        }
        check(videoState(*grouped) == videoState(*single), "T-state video snapshot mismatch");
        advance(lineTicks - 4);
        advance(1);
        advance(lineTicks * single->linesPerFrame() + 1);
        check(videoState(*grouped) == videoState(*single), "Multi-line video snapshot mismatch");
    }
}

int main()
{
    try
    {
        gameGear224Lines(false);
        gameGear224Lines(true);
        checkHBlankAccess(false);
        checkHBlankAccess(true);
        checkMasterClock(false, false);
        checkMasterClock(true, false);
        checkMasterClock(false, true);
        checkMasterClock(false, false, true);
        checkMasterClock(true, false, true);
        checkMasterClock(false, true, true);
        auto instance = std::make_unique<SegaVDP>();
        auto &vdp = *instance;
        command(vdp, 0x3fff, 1);
        vdp.writeData(0xa5);
        vdp.writeData(0x5a);
        check(vdp.state().vram[0x3fff] == 0xa5 && vdp.state().vram[0] == 0x5a && vdp.state().address == 1,
              "VRAM writes and address wrap");
        command(vdp, 0x3fff, 0);
        check(vdp.state().address == 0 && vdp.readData() == 0xa5 && vdp.readData() == 0x5a,
              "VRAM prefetch and buffered reads");
        command(vdp, 0x12ff, 1);
        vdp.writeControl(0x34);
        vdp.writeData(0x77);
        check(vdp.state().vram[0x1234] == 0x77 && !vdp.state().secondControlByte,
              "First control byte changes address; data cancels latch");
        vdp.writeControl(0x88);
        vdp.readStatus();
        command(vdp, 0x0004, 2);
        // Register commands use the low byte as data and bits 11..8 as the index.
        vdp.writeControl(0x6b);
        vdp.writeControl(0x8a);
        check(vdp.state().registers[10] == 0x6b && !vdp.state().secondControlByte, "Register write and latch reset");
        command(vdp, 0x003f, 3);
        vdp.writeData(0xff);
        vdp.writeData(0x12);
        check(vdp.state().cram[31] == 0x3f && vdp.state().cram[0] == 0x12 && vdp.state().address == 0x41,
              "SMS 6-bit CRAM and 32-byte mirror");
        command(vdp, 0x003f, 3);
        vdp.readData();
        check(vdp.state().readBuffer == vdp.state().vram[0x003f], "CRAM mode data reads use VRAM");
        {
            auto gg = std::make_unique<SegaVDP>(SegaVDP::Model::GameGear);
            // Uma escrita par apenas prepara o latch, sem modificar a cor anterior.
            write(*gg, 0x20, 3, {0x21, 0x03});
            write(*gg, 0x20, 3, {0xfe});
            gg->runMasterTicks(SegaVDP::MasterTicksPerFrame);
            const auto first = gg->frame();
            check(first.width == 160 && first.height == 144 && first.pitch == 256 * 4,
                  "Game Gear must expose the central 160x144 image with the original pitch");
            pixel(*gg, 0, 0, 17, 34, 51);
            // A escrita �mpar usa o latch anterior mesmo em outro endere�o ou espelho.
            write(*gg, 0x61, 3, {0x04});
            gg->runMasterTicks(SegaVDP::MasterTicksPerFrame);
            pixel(*gg, 0, 0, 238, 255, 68);
            pixel(*gg, 159, 143, 238, 255, 68);
        }
        {
            auto gg = std::make_unique<SegaVDP>(SegaVDP::Model::GameGear);
            write(*gg, 0x20, 3, {0x00, 0x0f, 0x0f, 0x00});
            gg->runMasterTicks((24 * SegaVDP::DotsPerLine + 48) * 2);
            reg(*gg, 7, 1);
            gg->runMasterTicks(2);
            reg(*gg, 7, 0);
            gg->runMasterTicks(SegaVDP::MasterTicksPerFrame);
            pixel(*gg, 0, 0, 255, 0, 0);
            pixel(*gg, 1, 0, 0, 0, 255);
        }
        rasterUpload();
        deferredMasterSystem();
        graphicsIBackground();
        graphicsISprites();
        graphicsIIBackground();
        rasterAndBackground();
        scrolling(false);
        scrolling(true);
        fineScrollEdge(false);
        fineScrollEdge(true);
        sprites(false);
        sprites(true);
        spriteStatusEdges(false);
        spriteStatusEdges(true);
        sms1DisplayResume();
        lightPhaserSnapshot();
        midTileWrites();
        for (bool deferred : {false, true})
        {
            thinSkyDithering(deferred);
            mode4Filters(deferred);
        }
        mode4Slots();
        midLinePaletteAndMasks(false);
        midLinePaletteAndMasks(true);
        sms1TableMasks();
        sms2TableAddresses();
        spriteSelectionPipeline();
        spriteOverflowTiming();
        spriteFetchReplay();
        gameGearInitialLineInterrupt();
        lineInterrupts();
        horizontalTiming();
        horizontalCounterSequence();
        verticalCounter();
        {
            auto pal = std::make_unique<SegaVDP>(true);
            const unsigned lineTicks = SegaVDP::DotsPerLine * 2;
            pal->runMasterTicks(242 * lineTicks);
            check(pal->verticalCounter() == 0xf2, "PAL counter before wrap");
            pal->runMasterTicks(lineTicks);
            check(pal->verticalCounter() == 0xba, "PAL counter wrap at F2");
            pal->runMasterTicks(70 * lineTicks);
            check(pal->state().line == 0 && pal->verticalCounter() == 0, "PAL frame has 313 lines");
        }
        std::cout << "Sega VDP ports and memory passed.\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}