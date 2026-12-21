#pragma once

#include "Common/AudioSettings.h"
#include "Systems/KeyboardMapping.h"
#include "Core/CPU/Z80/Z80.h"
#include "Core/VDP/TMS9918/TMS9918.h"
#include "Common/ExecutionSettings.h"
#include "Common/SystemType.h"
#include "Core/Cartridge/Cartridge.h"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <utility>

union SDL_Event;

namespace R2SEGA8::Window
{
    // Consulta somente de leitura; o proprietário mantém os bytes válidos durante a apresentação.
    struct ByteView
    {
        const std::uint8_t *data = nullptr;
        std::size_t size = 0;
    };

    struct MemoryView
    {
        ByteView rom;
        ByteView ram;
    };

    // Quadro de apresentação com bytes R, G, B, A; não identifica o chip ou a máquina de origem.
    struct FrameView
    {
        const std::uint8_t *rgba = nullptr;
        unsigned width = 0, height = 0;
        std::size_t pitch = 0;
    };

    struct DebugView
    {
        bool available = false, paused = false;
        Core::Z80::State cpu{};
    };

    // Contrato da interface: ações e consultas são atendidas pelo chamador.
    struct Callbacks
    {
        using FileSelection = std::function<void(Core::Cartridge, Common::SystemType)>;

        // Entrega a imagem já lida com o sistema da extensão; falhas mantêm o diálogo aberto.
        std::function<void(Core::Cartridge, Common::SystemType, const Common::ExecutionSettings &)> openRom;
        std::filesystem::path profileDirectory;

        // Consulta a presença de uma ROM para habilitar as ações de execução.
        std::function<bool()> hasRom;

        // Verifica se pode salvar o estado
        std::function<bool()> canSaveState;

        // Salva o estado
        std::function<void(unsigned)> saveState;

        // Lê o estado
        std::function<void(unsigned)> loadState;

        // Retorna o slot restaurado ou zero quando a abertura deve seguir normalmente.
        std::function<unsigned()> autoLoadLastState;

        // Solicita a reinicialização completa da máquina com a ROM atual.
        std::function<void()> reset;

        // Solicita alternância da pausa manual pelo atalho Pause/Break.
        std::function<void()> togglePause;

        // Informa pausa temporária por menus/diálogos; não altera a pausa manual da aplicação.
        std::function<void(bool)> menuPause;

        // Descarta prazos e áudio acumulados durante uma troca de modo de vídeo.
        std::function<void()> displayTransitionCompleted;

        // Solicita a liberação da máquina ativa, mantendo a janela aberta.
        std::function<void()> unload;

        // Consulta os bytes para apresentação, antes de emitir ações que possam invalidá-los.
        std::function<MemoryView()> memory;

        // Consulta o quadro para copiar à textura antes de emitir ações que possam invalidar seus bytes.
        std::function<FrameView()> frame;
        std::function<const Core::TMS9918::Raster *(bool)> raster;

        // Geometria nativa para escala e proporção da janela.
        std::function<std::pair<unsigned, unsigned>()> presentationSize;

        // Consulta quadros emulados por segundo real; não depende da cadência de apresentação da janela.
        std::function<double()> fps;

        // Consulta os ajustes de áudio mantidos pela aplicação, sem conhecer o mixer ou a placa.
        std::function<Common::AudioSettings()> audioSettings;

        // Publica ativação e volumes escolhidos no menu Audio.
        std::function<void(const Common::AudioSettings &)> setAudioSettings;

        // Consulta as preferências de sincronização e disponibilidade do avanço rápido.
        std::function<Common::ExecutionSettings()> executionSettings;

        // Disponibilidade da escolha de perfil no console carregado.
        std::function<bool()> consoleProfileAvailable;

        // Publica as escolhas dos menus Display e Hacks; a aplicação define o ritmo de execução.
        std::function<void(const Common::ExecutionSettings &)> setExecutionSettings;

        // Aplica à entrada o mapeamento carregado ou confirmado no diálogo.
        std::function<void(const R2Keyboard::Mapping &)> setKeyboardMapping;

        // Consulta e altera a fonte de entrada de cada jogador.
        std::function<bool(unsigned)> playerUsesJoystick;
        std::function<void(unsigned, bool)> setPlayerJoystick;

        // Encaminha eventos do host e informa se a interface permite entrada de jogo neste instante.
        std::function<void(const SDL_Event &, bool)> inputEvent;

        // Notifica foco/captura/diálogos, inclusive quando não há eventos ou um menu abre durante render.
        std::function<void(bool)> inputAvailability;

        // Posição no quadro nativo (-1 fora da imagem) e gatilho do mouse.
        std::function<void(int, int, bool)> lightPhaser;

        std::function<DebugView()> debugView;
        std::function<std::uint8_t(std::uint16_t)> debugRead;
        std::function<bool(std::uint16_t)> debugHasBreakpoint;
        std::function<void(std::uint16_t)> debugBreakpoint;
        std::function<void()> debugClearBreakpoints, debugStep, debugOpen, debugClose;
        std::function<void(bool)> debugPause;

        // Notifica o pedido de encerramento pelo menu, pela janela ou pelo sistema operacional.
        std::function<void()> exit;
    };
}