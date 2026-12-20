#include "Window/ProfileStore.h"
#include "Common/Hash.h"
#include "Window/Window.h"
#include <chrono>
#include <fstream>
#include <imgui_internal.h>
#include <iostream>
#include <stdexcept>

namespace
{
    using namespace R2SEGA8;
    namespace fs = std::filesystem;

    void check(bool result, const char *reason)
    {
        if (!result)
            throw std::runtime_error(reason);
    }

    struct Fixture
    {
        fs::path original = fs::current_path();
        fs::path dir = fs::temp_directory_path() /
                       ("r2sega8-profiles-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        Fixture()
        {
            check(fs::create_directory(dir), "Unable to isolate profile tests");
            fs::current_path(dir);
        }
        ~Fixture()
        {
            std::error_code ec;
            fs::current_path(original, ec);
            fs::remove_all(dir, ec);
        }
    };

    void option(Window::Window &window, bool game, const char *label)
    {
        const auto *main = ImGui::FindWindowByName("R2SEGA8");
        const auto bar = ImHashStr("##MenuBar", 0, main->ID);
        ImGui::ActivateItemByID(ImHashStr("Profiles", 0, bar));
        window.render();
        const auto *menu = ImGui::FindWindowByName("###Menu_00");
        check(menu && menu->Active, "Profiles menu unavailable");
        ImGui::ActivateItemByID(ImHashStr(game ? "Game Profile" : "Emulator Profile", 0, menu->ID));
        window.render();
        const auto *sub = ImGui::FindWindowByName("###Menu_01");
        check(sub && sub->Active, "Profile submenu unavailable");
        ImGui::ActivateItemByID(ImHashStr(label, 0, sub->ID));
        window.render();
        window.render();
    }

    void toggleAutoLoad(Window::Window &window, bool game, bool enabled = true)
    {
        const auto *main = ImGui::FindWindowByName("R2SEGA8");
        const auto bar = ImHashStr("##MenuBar", 0, main->ID);
        ImGui::ActivateItemByID(ImHashStr("File", 0, bar));
        window.render();
        const auto *menu = ImGui::FindWindowByName("###Menu_00");
        check(menu && menu->Active, "File menu unavailable");
        const auto label = game ? "Auto-load Last Save-State (Current Game)" : "Auto-load Last Save-State (Global)";
        ImGui::ActivateItemByID(ImHashStr(label, 0, menu->ID));
        window.render();
        check(ImGui::GetCurrentContext()->OpenPopupStack.empty() == enabled, "Unexpected auto-load menu availability");
        if (!enabled)
            ImGui::ClosePopupToLevel(0, true);
        window.render();
    }

    void exerciseStore(Window::ProfileStore &store)
    {
        const auto path = store.emulatorPath();
        check(!store.preferences().emulator && !store.preferences().game && !store.restore(path), "Unexpected defaults");
        Window::Profile saved;
        saved.execution.consoleProfile = Common::ConsoleProfile::PAL;
        saved.execution.scanlineLevel = 25;
        saved.execution.smoothDithering = saved.execution.enableTransparency = true;
        saved.execution.cpuMultiplier = 1.37f;
        saved.execution.rewindLevel = Common::RewindLevel::Precise;
        saved.audio.channels[3] = {false, 67};
        saved.keys[1][9] = SDLK_Q;
        saved.joystick[1] = true;
        saved.scale = 5;
        saved.resolution = 3;
        saved.shader = Window::DisplayShader::ScaleFX;
        saved.fullscreen = Window::FullscreenMode::Stretched;
        store.save(path, saved);
        auto loaded = store.restore(path);
        check(loaded && loaded->execution.consoleProfile == Common::ConsoleProfile::PAL &&
                  loaded->execution.smoothDithering && loaded->execution.enableTransparency &&
                  loaded->execution.cpuMultiplier == 1.37f && loaded->execution.scanlineLevel == 25 &&
                  loaded->execution.rewindLevel == Common::RewindLevel::Precise &&
                  loaded->keys == saved.keys && loaded->joystick == saved.joystick &&
                  !loaded->audio.channels[3].enabled && loaded->audio.channels[3].volume == 67 &&
                  loaded->scale == 5 && loaded->resolution == 3 && loaded->shader == saved.shader &&
                  loaded->fullscreen == saved.fullscreen,
              "Incomplete profile round trip");
        saved.execution.scanlineLevel = 23;
        bool rejected = false;
        try
        {
            store.save(path, saved);
        }
        catch (const std::exception &)
        {
            rejected = true;
        }
        check(rejected && store.restore(path).has_value(), "Invalid save replaced previous profile");
        // The previous format omitted the two filters.
        std::ifstream input(path, std::ios::binary);
        std::string legacy, line;
        while (std::getline(input, line) && line.find("checksum=") != 0)
            if (line.find("smoothDithering=") != 0 && line.find("enableTransparency=") != 0)
                legacy += (line == "version=2" ? "version=1" : line) + "\n";
        input.close();
        const auto hash = Common::fnv1a64(reinterpret_cast<const std::uint8_t *>(legacy.data()), legacy.size());
        std::ofstream(path, std::ios::binary) << legacy << "checksum=" << hash << "\n";
        loaded = store.restore(path);
        check(loaded && !loaded->execution.smoothDithering && !loaded->execution.enableTransparency &&
                  loaded->execution.scanlineLevel == 25,
              "Legacy profile should load with both filters off");
        std::ofstream(path, std::ios::app) << "extra";
        check(!store.restore(path), "Checksum failed to reject corruption");
        std::ofstream(path) << "version=99\n";
        check(!store.restore(path), "Incompatible version accepted");
        store.save(path, {});
        check(store.restore(path).has_value(), "Explicit save must repair a broken file");
        Window::ProfilePreferences prefs;
        prefs.autoLoad = true;
        store.setPreferences(prefs);
        store.erase(path);
        check(!store.preferences().autoLoad, "Delete must clear global auto-load even with Auto-Restore off");
    }

    enum class Session
    {
        Initial,
        Restart,
        AfterDelete
    };

    void session(const fs::path &directory, Session stage)
    {
        Window::Profile active;
        Window::Callbacks callbacks;
        bool loaded = false;
        unsigned autoLoads = 0;
        int volumeAtLoad = 0;
        auto initialRegion = Common::ConsoleProfile::Auto;
        callbacks.profileDirectory = directory;
        callbacks.executionSettings = [&]
        { return active.execution; };
        callbacks.setExecutionSettings = [&](const auto &s)
        { active.execution = s; };
        callbacks.audioSettings = [&]
        { return active.audio; };
        callbacks.setAudioSettings = [&](const auto &s)
        { active.audio = s; };
        callbacks.setKeyboardMapping = [&](const auto &m)
        { active.keys = m; };
        callbacks.playerUsesJoystick = [&](unsigned i)
        { return active.joystick[i]; };
        callbacks.setPlayerJoystick = [&](unsigned i, bool value)
        { active.joystick[i] = value; };
        callbacks.autoLoadLastState = [&]
        {
            ++autoLoads;
            volumeAtLoad = active.audio.master.volume;
            return 2u;
        };
        callbacks.hasRom = [&]
        { return loaded; };
        callbacks.consoleProfileAvailable = [&]
        { return true; };
        callbacks.openRom = [&](Core::Cartridge, Common::SystemType, const auto &s)
        {
            initialRegion = s.consoleProfile;
            active.execution = s;
            loaded = true;
        };
        Window::Window window(std::move(callbacks), {256, 192});
        window.open();
        window.processEvents();
        window.render();
        window.render();
        Window::ProfileStore store(directory);
        const auto open = [&](const char *name)
        {
            loaded = false;
            window.requestOpen(fs::absolute(name));
            window.render();
            window.render();
            check(loaded, "ROM did not open");
        };
        if (stage == Session::AfterDelete)
        {
            check(active.audio.master.volume == 100 && !active.execution.cpuOverclockEnabled &&
                      active.execution.consoleProfile == Common::ConsoleProfile::Auto && !active.joystick[0],
                  "Restart after deletion must use startup defaults");
            return;
        }
        if (stage == Session::Initial)
        {
            exerciseStore(store);
            toggleAutoLoad(window, true, false);
            toggleAutoLoad(window, false);
            check(Window::ProfileStore(directory).preferences().autoLoad, "Global auto-load must work without a ROM");
            toggleAutoLoad(window, false);
            int count = 0;
            auto windows = SDL_GetWindows(&count);
            check(windows && count == 1, "Missing test window");
            auto *native = windows[0];
            SDL_free(windows);
            const auto shortcut = [&](SDL_Keycode key, SDL_Keymod mod)
            {
                SDL_Event event{};
                event.type = SDL_EVENT_KEY_DOWN;
                event.key.windowID = SDL_GetWindowID(native);
                event.key.key = key;
                event.key.mod = mod;
                SDL_PushEvent(&event);
                window.processEvents();
                window.render();
            };
            shortcut(SDLK_F, SDL_KMOD_CTRL);
            shortcut(SDLK_E, SDL_KMOD_CTRL | SDL_KMOD_SHIFT);
            auto full = store.restore(store.emulatorPath());
            check(full && full->fullscreen == Window::FullscreenMode::Aspect, "Fullscreen profile save failed");
            shortcut(SDLK_ESCAPE, 0);
            option(window, false, "Restore Profile");
            check(SDL_GetWindowFlags(native) & SDL_WINDOW_FULLSCREEN, "Fullscreen restore failed");
            shortcut(SDLK_ESCAPE, 0);
            active.audio.master.volume = 61;
            active.joystick[0] = true;
            option(window, false, "Save Profile");
            option(window, false, "Auto-Restore Emulator Profile");
            option(window, true, "Auto-Restore Game Profile");
            option(window, false, "Restore Factory Defaults");
            check(active.audio.master.volume == 100 && !active.joystick[0], "Factory reset failed");
            option(window, false, "Restore Profile");
            check(active.audio.master.volume == 61 && active.joystick[0], "Manual restore unavailable with auto on");
            open("one.sms");
            check(!autoLoads, "Auto-load must be disabled initially");
            toggleAutoLoad(window, true);
            check(!autoLoads, "Toggling should only affect future opens");
            active.execution.cpuOverclockEnabled = true;
            active.execution.enableTransparency = true;
            active.execution.consoleProfile = Common::ConsoleProfile::PAL;
            active.audio.master.volume = 32;
            option(window, true, "Save Game Profile");
            open("other.sms");
            check(active.execution.cpuOverclockEnabled && active.audio.master.volume == 32, "Missing profile changed settings");
            active.audio.master.volume = 45;
            open("one.gg");
            check(active.audio.master.volume == 45 && !autoLoads, "Identical ROMs shared preferences across systems");
            toggleAutoLoad(window, false);
            open("other.sms");
            check(autoLoads == 1, "A new game must inherit global auto-load");
            toggleAutoLoad(window, true, false);
            open("one.sms");
            check(autoLoads == 2, "Enabling both options must load only once");
            toggleAutoLoad(window, true, false);
            open("other.sms");
            check(autoLoads == 3, "Local disable must not block global auto-load");
            toggleAutoLoad(window, false);
            open("other.sms");
            check(autoLoads == 3, "Both auto-load options are disabled");
            open("one.sms");
            check(autoLoads == 4, "Global disable must preserve individual auto-load");
            open("other.sms");
            option(window, true, "Save Game Profile");
            const auto other = store.gamePath(Common::SystemType::MasterSystem,
                                              Core::Cartridge(fs::absolute("other.sms"), {'o', 't', 'h', 'e', 'r'}, "other.sms"));
            std::ofstream(other) << "version=1\nregion=0\n";
            active.audio.master.volume = 56;
            open("other.sms");
            check(active.audio.master.volume == 56 && active.execution.consoleProfile == Common::ConsoleProfile::PAL,
                  "A damaged profile changed the active settings");
            option(window, true, "Save Game Profile");
            check(store.restore(other).has_value(), "Save did not replace damaged profile");
            option(window, true, "Delete Game Profile");
            return;
        }

        check(active.audio.master.volume == 61 && active.joystick[0] && !active.execution.cpuOverclockEnabled,
              "Global auto-restore failed");
        open("renamed.sms");
        check(autoLoads == 1 && volumeAtLoad == 32, "Auto-load must follow the game profile and survive restart");
        check(active.execution.enableTransparency && !active.execution.smoothDithering, "Independent game filters lost");
        check(initialRegion == Common::ConsoleProfile::PAL && active.audio.master.volume == 32 &&
                  active.execution.cpuOverclockEnabled,
              "Game settings must be available before board creation");
        active.audio.master.volume = 99;
        option(window, true, "Restore Game Profile");
        check(active.audio.master.volume == 32, "Manual game restore unavailable");
        option(window, true, "Auto-Restore Game Profile");
        active.audio.master.volume = 41;
        open("one.sms");
        check(active.audio.master.volume == 41 && autoLoads == 2, "Game profile and state must be independent");
        option(window, true, "Auto-Restore Game Profile");
        option(window, true, "Delete Game Profile");
        check(active.audio.master.volume == 41 && fs::is_empty(directory / "games"), "Delete changed session or left file");
        toggleAutoLoad(window, false);
        check(Window::ProfileStore(directory).preferences().autoLoad, "Global auto-load should be on before deletion");
        option(window, false, "Delete Profile");
        const auto prefs = Window::ProfileStore(directory).preferences();
        check(!prefs.emulator && !prefs.autoLoad && prefs.game && !fs::exists(store.emulatorPath()) &&
                  active.audio.master.volume == 41 && active.execution.cpuOverclockEnabled && active.joystick[0] &&
                  active.execution.consoleProfile == Common::ConsoleProfile::PAL,
              "Global delete changed the session or left the profile");
        open("other.sms");
        check(autoLoads == 2, "Global auto-load remained active after deletion");
        open("one.sms");
        check(autoLoads == 3, "Global deletion removed the game preference");
    }
}

int main()
{
    try
    {
        Fixture fixture;
        for (auto file : {"one.sms", "renamed.sms", "one.gg"})
            std::ofstream(file) << "one";
        std::ofstream("other.sms") << "other";
        session(fixture.dir / "profiles", Session::Initial);
        session(fixture.dir / "profiles", Session::Restart);
        session(fixture.dir / "profiles", Session::AfterDelete);
        check(!std::filesystem::exists("resources/keyboard.ini"), "Profile restore wrote keyboard.ini");
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}