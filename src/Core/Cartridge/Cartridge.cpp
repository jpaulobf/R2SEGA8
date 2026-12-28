#include "Cartridge.h"
#include "Common/RomFile.h"
#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>

namespace R2SEGA8::Core
{
    namespace
    {
        // CRC-32/ISO-HDLC usado pelo catálogo de ROMs; não depende do caminho ou nome do jogo.
        std::uint32_t crc32(const std::vector<std::uint8_t> &bytes)
        {
            std::uint32_t crc = 0xffffffffu;
            for (const auto byte : bytes)
            {
                crc ^= byte;
                for (unsigned bit = 0; bit < 8; ++bit)
                    crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
            }
            return ~crc;
        }
        // https://www.smspower.org/Development/CodemastersHeader
        bool hasCodemastersHeader(const std::vector<std::uint8_t> &rom)
        {
            if (rom.size() < 0x8000 || rom[0x7fe0] * 0x4000u != rom.size())
                return false;
            const auto checksum = rom[0x7fe6] | (rom[0x7fe7] << 8);
            const auto complement = rom[0x7fe8] | (rom[0x7fe9] << 8);
            return checksum + complement == 0x10000 &&
                   std::all_of(rom.begin() + 0x7fea, rom.begin() + 0x7ff0, [](auto byte)
                               { return byte == 0; });
        }
    } // namespace

    Cartridge::Cartridge(const std::filesystem::path &path, std::vector<std::uint8_t> rom, std::string romName,
                         CartridgeProfile profile)
        : path_(std::filesystem::absolute(path).lexically_normal()), rom_(std::move(rom))
    {
        if (rom_.empty() || rom_.size() > Common::MaxRomFileSize)
            throw std::runtime_error("Invalid ROM image size.");
        initialize(romName, profile);
    }

    void Cartridge::initialize(const std::string &romName, CartridgeProfile profile)
    {
        using Common::SystemType;
        suggested_ = Common::systemFromExtension(std::filesystem::u8path(romName).extension().u8string());

        profile_ = profile;
        if (profile_ == CartridgeProfile::Automatic)
        {
            // Calcula o CRC apenas uma vez para os tamanhos presentes no catálogo.
            const auto size = rom_.size();
            const auto crc = (size == 0x8000 || size == 0x20000 || size == 0x40000 || size == 0x80000)
                                 ? crc32(rom_)
                                 : 0u;
            // Sonic's Edusoft (Proto) mede o intervalo entre dois VBlanks antes de programar o VDP.
            needsInitialVBlank_ = size == 0x40000 && crc == 0xd9096263u;
            // Excellent Dizzy Collection (Proto) e Fantastic Dizzy (Europa e EUA/Europa)
            // programam as tabelas do modo 4 sem as máscaras de endereço do SMS1.
            prefersSms2_ = size == 0x40000 && (crc == 0x8813514bu || crc == 0xb9664ae1u || crc == 0xc888222bu);
            // MAME hash/sg1000.xml: The Castle (Japan), MPR-10159, 32 KiB + 8 KiB de RAM.
            if (size == 0x8000 && crc == 0x092f29d6u)
                profile_ = CartridgeProfile::CastleRAM;
            // MAME hash/gamegear.xml, chasehq (USA). O pino de modo SMS não consta no cabeçalho Sega.
            else if (size == 0x20000 && crc == 0xc8381defu)
                profile_ = CartridgeProfile::GameGearSMS;
            // Street Hero (USA, Proto 1) troca bancos em $4000/$8000 sem cabeçalho Codemasters.
            else if (size == 0x80000 && crc == 0x9fa727a0u)
                profile_ = CartridgeProfile::Codemasters;
            else if ((size == 0x40000 && (crc == 0x36ebcd6du ||   // The Majors - Pro Baseball (USA)
                                          crc == 0x3d8d0dd6u ||   // World Series Baseball (USA)
                                          crc == 0xbb38cfd7u)) || // World Series Baseball (USA, Rev 1)
                     (size == 0x80000 && crc == 0x578a8a38u))     // World Series Baseball '95 (USA)
                profile_ = CartridgeProfile::Eeprom93C46;
            else
                profile_ = hasCodemastersHeader(rom_) ? CartridgeProfile::Codemasters : CartridgeProfile::PlainROM;
        }
        if (hasEeprom())
            ram_.resize(EepromSize, 0xff);
        if (profile_ == CartridgeProfile::CastleRAM)
        {
            if (rom_.size() != 0x8000)
                throw std::runtime_error("The Castle cartridge profile requires a 32 KiB ROM.");
            ram_.resize(0x2000);
        }

        // Prioriza a posição convencional do cabeçalho para 32 KiB e depois as alternativas menores.
        // Os campos são sugestões, não provas de validade ou de identificação do mapeador.
        const std::string signature = "TMR SEGA";
        for (const std::size_t offset : {0x7ff0u, 0x3ff0u, 0x1ff0u})
        {
            if (rom_.size() < offset + 16 || !std::equal(signature.begin(), signature.end(), rom_.begin() + offset))
                continue;
            const auto region = static_cast<std::uint8_t>(rom_[offset + 15] >> 4);
            header_ = SegaHeader{offset, region, static_cast<std::uint8_t>(rom_[offset + 15] & 0x0f)};
            SystemType headerSystem = SystemType::Unknown;
            if (region == 3 || region == 4)
                headerSystem = SystemType::MasterSystem;
            else if (region >= 5 && region <= 7)
                headerSystem = SystemType::GameGear;
            conflicting_ = headerSystem != SystemType::Unknown && suggested_ != SystemType::Unknown && headerSystem != suggested_;
            if (headerSystem != SystemType::Unknown)
                suggested_ = headerSystem;
            break;
        }
    }
}