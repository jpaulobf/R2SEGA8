#pragma once
#include <cstdint>

namespace R2SEGA8::Systems
{
    // Escolhe apenas entre os processadores disponíveis à thread.
    struct ProcessorClasses
    {
        std::uint64_t available = 0, fastest = 0;
        unsigned highest = 0;

        void add(unsigned performance, std::uint64_t mask)
        {
            if (!mask)
                return;
            available |= mask;
            if (performance > highest)
            {
                highest = performance;
                fastest = 0;
            }
            if (performance == highest)
                fastest |= mask;
        }

        // Em máquinas homogêneas preserve a escolha do sistema operacional.
        std::uint64_t preferred() const { return fastest == available ? 0 : fastest; }
    };

    // Criar, ativar e destruir na mesma thread.
    class FastForwardProcessor
    {
    public:
        FastForwardProcessor() = default;
        FastForwardProcessor(const FastForwardProcessor &) = delete;
        FastForwardProcessor &operator=(const FastForwardProcessor &) = delete;
        ~FastForwardProcessor() { setActive(false); }
        void setActive(bool active) noexcept;

    private:
#ifdef _WIN32
        unsigned short group_ = 0;
        unsigned char previous_ = 0;
        bool changed_ = false;
#endif
    };
}