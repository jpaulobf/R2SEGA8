#pragma once
#include "SystemType.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>
#include <string>

namespace R2SEGA8::Common
{
    // Limite de alocação para imagens brutas; não representa um limite do hardware.
    inline constexpr std::size_t MaxRomFileSize = 16 * 1024 * 1024;

    inline constexpr std::size_t MaxZipFileSize = 128u * 1024 * 1024;
    // Em ZIP, seleciona a primeira ROM do sistema solicitado ou de qualquer console se Unknown.
    std::vector<std::uint8_t> readRomFile(const std::filesystem::path &path, std::string *romName = nullptr,
                                          SystemType zipSystem = SystemType::Unknown);
    bool extractRomFromZip(const std::vector<std::uint8_t> &zip, std::vector<std::uint8_t> &rom, std::string &romName,
                           SystemType zipSystem = SystemType::Unknown);
}