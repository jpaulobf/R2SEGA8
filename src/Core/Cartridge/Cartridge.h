#pragma once

#include "Common/SystemType.h"
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace R2SEGA8::Core
{
    // Perfis físicos conhecidos; Automatic identifica imagens catalogadas pelo conteúdo.
    enum class CartridgeProfile
    {
        Automatic,
        PlainROM,
        CastleRAM,
        Codemasters,
        GameGearSMS,
        Eeprom93C46
    };

    // Campos do cabeçalho Sega encontrados na imagem, sem certificação de validade.
    struct SegaHeader
    {
        std::size_t offset;
        std::uint8_t region;
        std::uint8_t sizeCode;
    };

    // Mantém a imagem original e as sugestões de identificação do cartucho.
    // As janelas de acesso da CPU e a seleção de bancos pertencem aos mapeadores.
    class Cartridge
    {
    public:
        // Usa uma imagem já lida e validada, evitando reler um ZIP entre a seleção e a carga.
        Cartridge(const std::filesystem::path &path, std::vector<std::uint8_t> rom, std::string romName,
                  CartridgeProfile profile = CartridgeProfile::Automatic);

        // Retorna o perfil resolvido; Automatic nunca permanece após o carregamento.
        CartridgeProfile profile() const { return profile_; }
        bool needsInitialVBlank() const { return needsInitialVBlank_; }
        bool prefersSms2() const { return prefersSms2_; }
        bool hasEeprom() const { return profile_ == CartridgeProfile::Eeprom93C46; }
        static constexpr std::size_t EepromSize = 128;

        // Expõe a RAM do cartucho para inspeção, separada da RAM interna da placa.
        const std::vector<std::uint8_t> &ram() const { return ram_; }

        // Permite ao mapeador da placa atualizar a memória física do cartucho.
        std::vector<std::uint8_t> &ram() { return ram_; }

        // Só escritas do mapeador sinalizam alterações, não a restauração de snapshots.
        bool sramDirty() const { return sramDirty_; }
        void setSramDirty(bool dirty) { sramDirty_ = dirty; }

        // Retorna o caminho absoluto normalizado do arquivo de origem.
        const std::filesystem::path &path() const { return path_; }

        // Expõe os bytes originais da ROM para leitura, sem cópia ou recorte.
        const std::vector<std::uint8_t> &rom() const { return rom_; }

        // Retorna os campos do cabeçalho Sega, quando uma assinatura foi encontrada.
        const std::optional<SegaHeader> &header() const { return header_; }

        // Retorna a sugestão de sistema; um cabeçalho reconhecido prevalece sobre a extensão.
        Common::SystemType suggestedSystem() const { return suggested_; }

        // Informa se a extensão e o cabeçalho reconhecido sugerem sistemas diferentes.
        bool conflictingHints() const { return conflicting_; }

    private:
        void initialize(const std::string &romName, CartridgeProfile profile);
        std::filesystem::path path_;
        std::vector<std::uint8_t> rom_;
        std::vector<std::uint8_t> ram_;
        bool sramDirty_ = false;
        CartridgeProfile profile_ = CartridgeProfile::PlainROM;
        std::optional<SegaHeader> header_;
        Common::SystemType suggested_ = Common::SystemType::Unknown;
        bool conflicting_ = false;
        bool prefersSms2_ = false;
        bool needsInitialVBlank_ = false;
    };
}