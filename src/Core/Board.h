#pragma once

#include "Common/Buttons.h"
#include "Common/AudioSettings.h"
#include "Common/ConsoleProfile.h"
#include "Core/CPU/Z80/Z80.h"
#include "Core/Cartridge/Cartridge.h"
#include "Core/VDP/VideoFrame.h"
#include "Core/VDP/VideoRaster.h"
#include <vector>
#include <stdexcept>
#include <optional>

namespace R2SEGA8::Core
{
    // Representa a placa da máquina, reunindo CPU, cartucho, RAM e o contrato do barramento.
    // Cada sistema concreto determina seu mapeamento e suas particularidades.
    class Board : public Z80Bus
    {
    public:
        // Permite destruir a máquina concreta por um ponteiro para a classe base.
        virtual ~Board() = default;

        // Impede copiar a CPU e sua referência ao barramento desta máquina.
        Board(const Board &) = delete;

        // Impede substituir uma máquina com uma CPU conectada a outro barramento.
        Board &operator=(const Board &) = delete;

        // Expõe a CPU para execução controlada, interrupções e depuração.
        Z80 &cpu() { return cpu_; }

        // Expõe o estado da CPU sem permitir modificações.
        const Z80 &cpu() const { return cpu_; }

        // Executa exatamente o orçamento de T-states; exige mapa de memória implementado.
        std::uint64_t runCycles(std::uint64_t budget);

        // Converte ciclos da placa em T-states, inclusive ao executar com breakpoints.
        std::uint64_t cpuCyclesFor(std::uint64_t budget) const;
        void setCPUOverclock(bool enabled, float multiplier);

        // Retorna zero enquanto a máquina não oferecer um perfil de execução.
        virtual unsigned clockFrequency() const { return 0; }

        // Retorna a quantidade de T-states por quadro completo; zero indica ausência de temporização de vídeo.
        virtual unsigned cyclesPerFrame() const { return 0; }

        // Perfil efetivo, quando a placa permite selecionar NTSC ou PAL.
        virtual std::optional<Common::ConsoleProfile> consoleProfile() const { return std::nullopt; }

        // Consulta o último quadro completo; placas sem vídeo implementado retornam uma consulta vazia.
        virtual VideoFrame videoFrame() const { return {}; }

        virtual void deferComposition(bool) {}
        virtual bool deferred() const { return false; }
        virtual const VideoRaster *completedRaster() const { return nullptr; }
        virtual void skipNextRaster() {}

        // Transfere PCM mono float a 48 kHz; placas sem áudio limpam o destino.
        // Informa o número de canais das amostras produzidas pela placa.
        virtual unsigned audioChannels() const { return 1; }
        virtual void takeAudio(std::vector<float> &samples) { samples.clear(); }

        // Recebe ajustes de apresentação; placas sem mixer implementado ignoram a atualização.
        virtual void setAudioSettings(const Common::AudioSettings &) {}

        // Define o limite de sprites nos sistemas que oferecem esta opção.
        virtual void setSpriteUnlimited(bool) {}

        // Controla somente a apresentação das camadas, sem alterar o hardware emulado.
        virtual void setRenderLayers(bool, bool) {}
        virtual void setVideoFilters(bool, bool) {}
        virtual std::vector<std::uint8_t> saveRewindState() const { return saveState(); }

        // Recebe intenções lógicas do jogador; placas sem controles implementados ignoram a atualização.
        virtual void setButtons(unsigned, Common::ButtonMask) {}

        // Publica o estado dos dois jogadores na mesma atualização de entrada.
        virtual void setInput(const Common::InputState &buttons)
        {
            for (unsigned player = 0; player < buttons.size(); ++player)
                setButtons(player, buttons[player]);
        }

        // Retorna FF provisoriamente enquanto os periféricos não estiverem conectados.
        std::uint8_t input(std::uint16_t port) override;

        // Ignora provisoriamente saídas enquanto os periféricos não estiverem conectados.
        void output(std::uint16_t port, std::uint8_t value) override;

        // Retorna o tipo da máquina instanciada.
        Common::SystemType type() const { return type_; }

        // Expõe o cartucho da máquina para consulta, sem transferir sua posse.
        const Cartridge &cartridge() const { return cartridge_; }

        // Indica se o cartucho possui SRAM e se ela foi modificada desde a última gravação.
        void markSramSaved() { cartridge_.setSramDirty(false); }

        // Expõe os bytes físicos da RAM interna, sem aplicar espelhamento de endereços.
        const std::vector<std::uint8_t> &ram() const { return ram_; }

        // Indica se o perfil atual implementa acessos ao espaço de memória da CPU.
        virtual bool hasMemoryMap() const { return false; }

        // Cada sistema define seu próprio formato e número mágico.
        virtual bool supportsSaveState() const { return false; }
        virtual std::vector<std::uint8_t> saveState() const { throw std::runtime_error("Save states are unavailable for this system."); }
        virtual void loadState(const std::vector<std::uint8_t> &) { throw std::runtime_error("Save states are unavailable for this system."); }

        // Lê um byte pelo endereço da CPU. A implementação base lança uma exceção
        // porque ainda não possui um mapa de memória.
        std::uint8_t readMemory(std::uint16_t address) const override;

        // Escreve um byte pelo endereço da CPU. A implementação base lança uma
        // exceção porque ainda não possui um mapa de memória.
        void writeMemory(std::uint16_t address, std::uint8_t value) override;

    protected:
        bool peripheralClockDue()
        {
            if (cpuMultiplierPercent_ == 100)
                return true;
            const auto cycle = cpu_.state().cycles;
            if (cpuMultiplierPercent_ == 200)
                return (cycle & 1) == 0;
            // A Z80 incrementa cycles antes do clock do barramento. Recalcula a
            // fase após restore, reset ou uma chamada fora da sequência normal.
            if (cycle == phaseCycle_ + 1 && cycle != 0)
            {
                phase_ += 100;
                if (phase_ >= cpuMultiplierPercent_)
                    phase_ -= cpuMultiplierPercent_;
            }
            else
                phase_ = clockPhase();
            phaseCycle_ = cycle;
            return phase_ < 100;
        }
        // Recebe o cartucho e aloca ramSize bytes de RAM interna, inicialmente zerados.
        Board(Common::SystemType type, Cartridge cartridge, std::size_t ramSize);
        Cartridge cartridge_;
        std::vector<std::uint8_t> ram_;

    private:
        Common::SystemType type_;
        Z80 cpu_;
        unsigned cpuMultiplierPercent_ = 100;
        // Cache derivado do contador da CPU, sem campos adicionais no save state.
        std::uint64_t phaseCycle_ = 0;
        unsigned phase_ = 0;
        unsigned clockPhase() const;
    };
}