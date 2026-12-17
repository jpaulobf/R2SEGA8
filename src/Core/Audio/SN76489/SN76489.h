#pragma once
#include "Common/AudioSettings.h"
#include <array>
#include <cstdint>
#include <vector>

namespace R2SEGA8::Core
{
    // PSG TI do SG-1000 ou variante integrada Sega: três tons e um canal de ruído.
    class SN76489
    {
    public:
        enum class Variant
        {
            TI,
            Sega
        };
        static constexpr unsigned DefaultClock = 3579545;
        static constexpr unsigned DefaultSampleRate = 48000;

        struct State
        {
            std::array<std::uint16_t, 3> tone{};
            std::array<std::uint8_t, 4> attenuation{};
            std::array<unsigned, 4> counter{};
            std::array<bool, 4> output{};
            // Os dois bits inferiores modelam o atraso da saída do LFSR de 15 bits do modelo AN.
            std::uint32_t noiseShift = 0x10000;
            std::uint8_t noise = 0, latch = 0;
            unsigned divider = 0, busyClocks = 0;
            std::uint64_t clocks = 0;
        };

        // Estado do chip e da integração PCM; a fila de saída e as preferências do usuário não pertencem à máquina.
        struct Snapshot
        {
            // A ordem integra o formato de save state da placa e deve permanecer estável.
            template <class Archive>
            void stateArchive(Archive &ar)
            {
                ar(state.tone, state.attenuation, state.counter, state.output, state.noiseShift, state.noise, state.latch,
                   state.divider, state.busyClocks, state.clocks, clockFrequency, sampleRate, samplePhase,
                   sampleArea, previousInput, previousOutput);
            }

            // A extensão estéreo é serializada somente pelo formato do Game Gear.
            template <class Archive>
            void stateArchiveGameGear(Archive &ar)
            {
                stateArchive(ar);
                ar(stereoRouting, stereoArea, stereoPreviousInput, stereoPreviousOutput);
            }

            State state;
            unsigned clockFrequency = 0, sampleRate = 0, samplePhase = 0;
            double sampleArea = 0, previousInput = 0, previousOutput = 0;
            std::uint8_t stereoRouting = 0xff;
            std::array<double, 2> stereoArea{}, stereoPreviousInput{}, stereoPreviousOutput{};
        };

        // Configura os clocks de entrada e a taxa PCM; exige 0 < sampleRate <= clockFrequency.
        explicit SN76489(unsigned clockFrequency = DefaultClock, unsigned sampleRate = DefaultSampleRate,
                         Variant variant = Variant::TI, bool initiallyMuted = false, bool stereo = false);

        // Reinicia chip e amostrador; o estado inicial do AN é configurável pela placa.
        void reset();

        // Aplica latch/data imediatamente e baixa READY por 32 clocks; o chamador respeita READY/WAIT.
        void write(std::uint8_t value);

        // Avança um clock de entrada, incluindo divisor interno, READY e integração da saída PCM.
        void tick()
        {
            // Integra o nível anterior à borda do divisor. Um clock cruza no máximo
            // uma janela PCM, inclusive quando a taxa da saída coincide com o clock.
            if (stereo_)
            {
                stereoArea_[0] += stereoPerClock_[0];
                stereoArea_[1] += stereoPerClock_[1];
            }
            else
                sampleArea_ += levelPerClock_;

            const auto phase = static_cast<std::uint64_t>(samplePhase_) + sampleRate_;
            if (phase >= clockFrequency_)
                finishSample(static_cast<unsigned>(phase - clockFrequency_));
            else
                samplePhase_ = static_cast<unsigned>(phase);

            ++state_.clocks;
            if (state_.busyClocks)
                --state_.busyClocks;
            if (++state_.divider == 16)
            {
                state_.divider = 0;
                clockDivided();
            }
        }

        // Avança uma quantidade exata de clocks, sem depender de quadros de vídeo.
        void runClocks(std::uint64_t clocks);

        // Consulta registradores e contadores sem alterar o chip; não é um formato de save state.
        const State &state() const { return state_; }

        // Captura o estado do PSG e dos amostradores para restauração.
        Snapshot snapshot() const;
        // Valida antes de alterar o chip; descarta PCM já gerado e mantém as preferências atuais.
        void validateSnapshot(const Snapshot &snapshot) const;
        void restore(const Snapshot &snapshot);

        // Retorna o nível lógico de READY para ligação ao barramento da máquina.
        bool ready() const { return state_.busyClocks == 0; }

        // Consulta a mistura unipolar com ganhos por canal, antes da integração, remoção de DC e Master.
        float level() const { return level_; }

        // Transfere PCM float (mono ou estéreo intercalado L/R); mantém a fase do amostrador.
        void takeSamples(std::vector<float> &destination);

        // Game Gear: bits 0–3 ativam canais à direita; bits 4–7, à esquerda.
        void setStereoRouting(std::uint8_t routing);

        // Ajusta somente a mistura de apresentação; preserva registradores, contadores e LFSR.
        void setAudioSettings(const Common::AudioSettings &settings);

    private:
        // Retorna o período de meia onda; zero equivale a 1024 no chip Texas Instruments.
        unsigned tonePeriod(unsigned channel) const;

        // Retorna o intervalo entre deslocamentos do ruído no domínio interno dividido por 16.
        unsigned noisePeriod() const;

        // Avança os contadores de tom e o LFSR no clock interno.
        void clockDivided();

        // Recalcula a mistura dos quatro canais sem modificar contadores ou fases.
        void updateLevel();

        // Filtra a amostra completa e transfere a área excedente para a próxima janela.
        void finishSample(unsigned overflow);

        State state_;
        Variant variant_;
        bool initiallyMuted_, stereo_;
        std::uint8_t stereoRouting_ = 0xff;
        std::array<float, 2> stereoLevel_{};
        std::array<double, 2> stereoPerClock_{};
        std::array<double, 2> stereoArea_{}, stereoPreviousInput_{}, stereoPreviousOutput_{};
        Common::AudioSettings audioSettings_;
        unsigned clockFrequency_, sampleRate_, samplePhase_ = 0;
        float level_ = 0, masterGain_ = 1;
        double levelPerClock_ = 0;
        std::array<float, 4> channelGains_{1, 1, 1, 1};
        double sampleArea_ = 0, previousInput_ = 0, previousOutput_ = 0, highPass_ = 0;
        std::array<float, 16> volume_{};
        std::vector<float> samples_;
    };
}