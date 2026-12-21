#include "SaveStateStore.h"
#include "Common/Hash.h"
#include "Core/Cartridge/SegaMapper.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace R2SEGA8::Systems
{
    namespace
    {
        // Cria sem seguir um arquivo temporário preexistente. Uma colisão apenas
        // solicita outro nome ao chamador; outras falhas são propagadas.
        bool writeExclusive(const std::filesystem::path &file, const std::vector<std::uint8_t> &data)
        {
#ifdef _WIN32
            HANDLE handle = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                        FILE_ATTRIBUTE_NORMAL, nullptr);
            if (handle == INVALID_HANDLE_VALUE)
            {
                const auto error = GetLastError();
                if (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS)
                    return false;
                throw std::system_error(static_cast<int>(error), std::system_category(), "Unable to create save temporary file");
            }
            std::size_t offset = 0;
            while (offset < data.size())
            {
                const DWORD count = static_cast<DWORD>(std::min<std::size_t>(data.size() - offset, 0x7fffffffu));
                DWORD written = 0;
                const BOOL complete = WriteFile(handle, data.data() + offset, count, &written, nullptr);
                if (!complete || written == 0)
                {
                    const auto error = complete ? ERROR_WRITE_FAULT : GetLastError();
                    CloseHandle(handle);
                    std::error_code ignored;
                    std::filesystem::remove(file, ignored);
                    throw std::system_error(static_cast<int>(error), std::system_category(), "Unable to write save file");
                }
                offset += written;
            }
            if (!CloseHandle(handle))
            {
                const auto error = GetLastError();
                std::error_code ignored;
                std::filesystem::remove(file, ignored);
                throw std::system_error(static_cast<int>(error), std::system_category(), "Unable to close save file");
            }
#else
            int flags = O_WRONLY | O_CREAT | O_EXCL;
#ifdef O_CLOEXEC
            flags |= O_CLOEXEC;
#endif
#ifdef O_NOFOLLOW
            flags |= O_NOFOLLOW;
#endif
            const int descriptor = open(file.c_str(), flags, 0600);
            if (descriptor < 0)
            {
                if (errno == EEXIST)
                    return false;
                throw std::system_error(errno, std::generic_category(), "Unable to create save temporary file");
            }
            std::size_t offset = 0;
            while (offset < data.size())
            {
                const auto written = write(descriptor, data.data() + offset, data.size() - offset);
                if (written < 0 && errno == EINTR)
                    continue;
                if (written <= 0)
                {
                    const int error = written == 0 ? EIO : errno;
                    close(descriptor);
                    std::error_code ignored;
                    std::filesystem::remove(file, ignored);
                    throw std::system_error(error, std::generic_category(), "Unable to write save file");
                }
                offset += static_cast<std::size_t>(written);
            }
            if (close(descriptor) != 0)
            {
                const int error = errno;
                std::error_code ignored;
                std::filesystem::remove(file, ignored);
                throw std::system_error(error, std::generic_category(), "Unable to close save file");
            }
#endif
            return true;
        }
    }

    static std::string saveName(const Core::Cartridge &cartridge, Common::SystemType type)
    {
        std::ostringstream name;
        name << static_cast<unsigned>(type) << '-' << std::hex << std::setw(16) << std::setfill('0')
             << Common::fnv1a64(cartridge.rom());
        return name.str();
    }

    SaveStateStore::SaveStateStore(std::filesystem::path directory) : directory_(std::move(directory)) {}

    std::filesystem::path SaveStateStore::path(const Core::Board &board, unsigned slot) const
    {
        if (!board.supportsSaveState() || slot < 1 || slot > 3)
            throw std::runtime_error("Save state unavailable or invalid slot.");
        return directory_ / (saveName(board.cartridge(), board.type()) + ".slot" + std::to_string(slot) + ".state");
    }

    static void writeAtomic(const std::filesystem::path &destination, const std::vector<std::uint8_t> &data)
    {
        std::filesystem::create_directories(destination.parent_path());
        std::random_device random;
        for (unsigned attempt = 0; attempt < 10; ++attempt)
        {
            const std::uint64_t suffix = (static_cast<std::uint64_t>(random()) << 32) | random();
            std::ostringstream name;
            name << '.' << std::hex << std::setw(16) << std::setfill('0') << suffix << ".tmp";
            auto temporary = destination;
            temporary += name.str();
            if (!writeExclusive(temporary, data))
                continue;
            if (SDL_RenamePath(temporary.u8string().c_str(), destination.u8string().c_str()))
                return;
            const std::string error = SDL_GetError();
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            throw std::runtime_error("Unable to replace save file: " + error);
        }
        throw std::runtime_error("Unable to create a unique save temporary file.");
    }

    void SaveStateStore::save(const Core::Board &board, unsigned slot) const
    {
        const auto destination = path(board, slot);
        writeAtomic(destination, board.saveState());
    }

    unsigned SaveStateStore::latestSlot(const Core::Board &board) const
    {
        unsigned latest = 0;
        std::filesystem::file_time_type newest{};
        for (unsigned slot = 1; slot <= 3; ++slot)
        {
            const auto file = path(board, slot);
            if (!std::filesystem::is_regular_file(file))
                continue;
            const auto modified = std::filesystem::last_write_time(file);
            if (!latest || modified > newest)
            {
                latest = slot;
                newest = modified;
            }
        }
        return latest;
    }

    void SaveStateStore::loadSram(Core::Cartridge &cartridge, Common::SystemType type) const
    {
        if (cartridge.profile() == Core::CartridgeProfile::Codemasters ||
            (type != Common::SystemType::MasterSystem && type != Common::SystemType::GameGear))
            return;
        // A EEPROM tem formato próprio. Preserve os .sav de versões que detectavam SRAM.
        const auto size = cartridge.hasEeprom() ? Core::Cartridge::EepromSize : Core::SegaMapper::SramSize;
        const auto source = directory_ / (saveName(cartridge, type) + (cartridge.hasEeprom() ? ".eep" : ".sav"));
        if (!std::filesystem::exists(source))
            return;
        if (!std::filesystem::is_regular_file(source) || std::filesystem::file_size(source) != size)
            throw std::runtime_error("Invalid cartridge save size: " + source.u8string());
        std::ifstream file(source, std::ios::binary);
        std::vector<std::uint8_t> data(size);
        if (!file.read(reinterpret_cast<char *>(data.data()), data.size()) || file.peek() != std::char_traits<char>::eof())
            throw std::runtime_error("Unable to read cartridge save: " + source.u8string());
        cartridge.ram() = std::move(data);
        cartridge.setSramDirty(false);
    }

    void SaveStateStore::flushSram(Core::Board &board) const
    {
        const auto &cart = board.cartridge();
        if (!cart.sramDirty())
            return;
        if (cart.ram().size() != (cart.hasEeprom() ? Core::Cartridge::EepromSize : Core::SegaMapper::SramSize))
            throw std::runtime_error("Invalid cartridge save size.");
        writeAtomic(directory_ / (saveName(cart, board.type()) + (cart.hasEeprom() ? ".eep" : ".sav")), cart.ram());
        board.markSramSaved();
    }

    std::vector<std::uint8_t> SaveStateStore::load(const Core::Board &board, unsigned slot) const
    {
        std::ifstream file(path(board, slot), std::ios::binary | std::ios::ate);
        if (!file)
            throw std::runtime_error("No readable save state in this slot.");
        const auto length = file.tellg();
        if (length <= 0 || length > 1024 * 1024)
            throw std::runtime_error("Invalid save state size.");
        std::vector<std::uint8_t> data(static_cast<std::size_t>(length));
        file.seekg(0);
        if (!file.read(reinterpret_cast<char *>(data.data()), length))
            throw std::runtime_error("Unable to read save state.");
        return data;
    }
}