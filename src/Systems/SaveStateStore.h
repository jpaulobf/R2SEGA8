#pragma once

#include "Core/Board.h"
#include <filesystem>
#include <vector>

namespace R2SEGA8::Systems
{
    // Persiste os slots de uma máquina; não altera a placa ativa durante a leitura.
    class SaveStateStore
    {
    public:
        // Define o diretório que conterá os arquivos de estado.
        explicit SaveStateStore(std::filesystem::path directory);

        // Serializa a placa e grava o slot da ROM no diretório configurado.
        void save(const Core::Board &board, unsigned slot) const;

        // Lê os bytes do slot da ROM para posterior validação pela placa.
        std::vector<std::uint8_t> load(const Core::Board &board, unsigned slot) const;

        // Zero indica que nenhum dos três slots existe para esta ROM.
        unsigned latestSlot(const Core::Board &board) const;

        // SRAM sem cabeçalho, independente dos slots e do caminho da ROM.
        void loadSram(Core::Cartridge &cartridge, Common::SystemType type) const;
        void flushSram(Core::Board &board) const;

    private:
        // Resolve o nome do arquivo a partir do sistema, da ROM e do slot.
        std::filesystem::path path(const Core::Board &board, unsigned slot) const;
        std::filesystem::path directory_;
    };
}