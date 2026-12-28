#include "SegaVDP.h"
#include <algorithm>
#include <cstring>

namespace R2SEGA8::Core
{
    namespace
    {
        // Média independente por byte, inclusive o alfa opaco.
        std::uint32_t average(std::uint32_t a, std::uint32_t b)
        {
            return (a & b) + (((a ^ b) & 0xfefefefeu) >> 1);
        }
    }

    void SegaVDP::setVideoFilters(bool dithering, bool transparency)
    {
        if (!dithering && !transparency)
        {
            filters_.reset();
            return;
        }
        if (!filters_)
            filters_ = std::make_unique<Filters>();
        filters_->dithering = dithering;
        filters_->transparency = transparency;
        filters_->cached = false;
    }

    const SegaVDP::Image &SegaVDP::presentedImage(const Image *source) const
    {
        const auto index = state_.drawingImage ^ 1;
        if (!filters_)
            return images_[index];
        auto &filter = *filters_;
        if (filter.cached)
            return filter.output;

        const auto &frame = filter.frames[index];
        const auto &samples = frame.samples;
        filter.output = source ? *source : images_[index];
        const auto paint = [&](unsigned pos, std::uint32_t color)
        {
            std::memcpy(&filter.output[pos * 4], &color, 4);
        };

        // Confirma linhas em fases opostas. Aceita ABAB, AABBAA e
        // pares cortados pela borda. A leitura nunca usa pixels já filtrados.
        const auto scan = [&](bool spritePlane, bool mesh, auto colorAt, auto blend)
        {
            constexpr unsigned rows = 2;
            for (unsigned y = 0; y + rows <= outputHeight(); ++y)
            {
                for (unsigned x = 0; x + 4 <= Width;)
                {
                    const unsigned pos = y * Width + x;
                    const auto a = colorAt(samples[pos]);
                    const auto next = colorAt(samples[pos + 1]);
                    const auto third = colorAt(samples[pos + 2]);
                    const auto b = a == next ? third : next;
                    if (a == b || (mesh && a && b))
                    {
                        ++x;
                        continue;
                    }
                    const unsigned step = a == next || next == third ? 2 : 1;
                    const unsigned phase = step == 2 && a != next ? 1 : 0;
                    const unsigned minimum = step == 2 ? 6 : 4;
                    std::array<unsigned, rows> start;
                    unsigned limit = Width - x;
                    for (unsigned row = 0; row < rows; ++row)
                    {
                        // O scroll desloca o fundo, mas não os sprites.
                        const unsigned left = spritePlane ? x : (x + frame.scroll[y + row] - frame.scroll[y]) % Width;
                        start[row] = (y + row) * Width + left;
                        limit = std::min(limit, Width - left);
                    }
                    // Verificar as linhas juntas evita percorrer repetidamente uma
                    // faixa listrada quando só a primeira linha alterna as cores.
                    unsigned count = 0;
                    while (count < limit)
                    {
                        const bool alternate = ((count + phase) & step) != 0;
                        unsigned row = 0;
                        for (; row < rows; ++row)
                        {
                            const auto expected = alternate == bool(row & 1) ? a : b;
                            const auto &sample = samples[start[row] + count];
                            if (!sample.background || colorAt(sample) != expected)
                                break;
                        }
                        if (row != rows)
                            break;
                        ++count;
                    }
                    if (count < minimum)
                    {
                        ++x;
                        continue;
                    }
                    const auto color = mesh ? (a ? a : b) : average(a, b);
                    for (unsigned row = 0; row < rows; ++row)
                        for (unsigned i = 0; i < count; ++i)
                            blend(start[row] + i, color);
                    x += count;
                }
            }
        };

        if (filter.dithering)
        {
            filter.smoothed.fill(0);
            scan(false, false, [](const Sample &s)
                 { return s.background; }, [&](unsigned pos, std::uint32_t color)
                 {
                     filter.smoothed[pos] = color;
                     if (!samples[pos].sprite || samples[pos].priority)
                         paint(pos, color); });
        }
        if (filter.transparency)
        {
            // A malha de um sprite revela o fundo real de cada dot, inclusive
            // quando a cor do fundo varia dentro do próprio sprite.
            scan(true, true, [](const Sample &s)
                 { return s.sprite; }, [&](unsigned pos, std::uint32_t color)
                 {
                     const auto &s = samples[pos];
                     if (!s.priority)
                     {
                         const auto bg = filter.dithering && filter.smoothed[pos] ? filter.smoothed[pos] : s.background;
                         paint(pos, average(color, bg));
                     } });
            // Um tile prioritário pode cobrir um sprite. Sem sprite atrás,
            // não há um segundo plano para reconstruir.
            scan(false, true, [](const Sample &s)
                 { return s.priority ? s.background : 0u; }, [&](unsigned pos, std::uint32_t color)
                 {
                     if (samples[pos].sprite)
                         paint(pos, average(color, samples[pos].sprite)); });
        }
        filter.cached = true;
        return filter.output;
    }
}