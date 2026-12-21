#pragma once

#include "DisplayMenu.h"
#include <array>
#include <filesystem>
#include <optional>

namespace R2SEGA8::Window
{
    struct Profile
    {
        Common::ExecutionSettings execution;
        Common::AudioSettings audio;
        R2Keyboard::Mapping keys = R2Keyboard::defaults();
        std::array<bool, 2> joystick{};
        unsigned scale = 3;
        DisplayShader shader = DisplayShader::None;
        FullscreenMode fullscreen = FullscreenMode::None;
        int resolution = -1;
        int renderer = -1;
        bool renderWithGPU = false;
    };

    struct ProfilePreferences
    {
        bool emulator = false;
        bool game = false;
        bool autoLoad = false;
    };

    class ProfileStore
    {
    public:
        explicit ProfileStore(std::filesystem::path directory);
        std::filesystem::path gamePath(Common::SystemType type, const Core::Cartridge &cart) const;
        std::filesystem::path emulatorPath() const { return directory_ / "emulator.ini"; }
        const ProfilePreferences &preferences() const { return preferences_; }
        void setPreferences(ProfilePreferences preferences);
        void save(const std::filesystem::path &path, Profile profile) const;
        std::optional<Profile> restore(const std::filesystem::path &path) const;
        bool gameAutoLoad(const std::filesystem::path &gamePath) const;
        void setGameAutoLoad(const std::filesystem::path &gamePath, bool enabled) const;
        void erase(const std::filesystem::path &path);

    private:
        std::filesystem::path directory_;
        ProfilePreferences preferences_;
    };
}