#include "Window/ProfileStore.h"
#include "Systems/EmulationWorker.h"
#include "Core/Systems/MasterSystem/MasterSystem.h"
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
        check(!saved.renderWithGPU, "GPU composition must be opt-in");
        Window::RendererSelection backend;
        backend.active = 2;
        backend.requestGPU(true);
        check(!backend.renderWithGPU && !backend.pending, "Unsupported GPU should stay on CPU");
        backend.gpuAvailable = true;
        backend.requestGPU(true);
        check(backend.pending == Window::RendererSelection::DirectGPU, "GPU transition not queued");
        backend.fallbackToCPU();
        check(!backend.renderWithGPU && backend.gpuFailed && backend.pending == 2 && !backend.persist,
              "GPU fallback lost the previous renderer");
        saved.renderWithGPU = true;
        saved.renderer = 2;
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
                  loaded->renderWithGPU && loaded->renderer == 2 && loaded->scale == 5 && loaded->resolution == 3 && loaded->shader == saved.shader &&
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
        for (int version : {1, 2, 3})
        {
            std::ofstream(path) << "version=" << version << "\n";
            check(!store.restore(path), "Obsolete profile accepted");
        }
        store.save(path, {});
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

    template <class Advance>
    void chooseRenderer(Window::Window &window, const char *label, Systems::EmulationWorker &worker, Advance advance)
    {
        const auto present = [&](auto start)
        { window.render(start); };
        const auto *main = ImGui::FindWindowByName("R2SEGA8");
        const auto bar = ImHashStr("##MenuBar", 0, main->ID);
        ImGui::ActivateItemByID(ImHashStr("Display", 0, bar));
        check(!worker.duringPresentation(advance, present), "Menu did not suspend the worker");
        const auto *menu = ImGui::FindWindowByName("###Menu_00");
        check(menu && menu->Active, "Display menu unavailable");
        ImGui::ActivateItemByID(ImHashStr("Render", 0, menu->ID));
        window.render();
        const auto *sub = ImGui::FindWindowByName("###Menu_01");
        check(sub && sub->Active, "Render submenu unavailable");
        ImGui::ActivateItemByID(ImHashStr(label, 0, sub->ID));
        window.render();
    }

    SDL_Window *mainWindow()
    {
        int count = 0;
        auto windows = SDL_GetWindows(&count);
        check(windows && count == 1, "Missing or duplicate test window");
        auto *native = windows[0];
        SDL_free(windows);
        return native;
    }

    // Exercita o menu real com a placa parada em um ponto conhecido entre quadros.
    void gpuSwitches(const fs::path &directory)
    {
        fs::create_directories("resources");
        std::ofstream("resources/renderer.ini") << "software\n";
        std::ofstream("video.sms", std::ios::binary) << std::string(32768, '\0');
        std::unique_ptr<Core::MasterSystem> board;
        Window::Profile active;
        Window::Callbacks callbacks;
        callbacks.profileDirectory = directory;
        callbacks.executionSettings = [&]
        { return active.execution; };
        callbacks.setExecutionSettings = [&](const auto &s)
        { active.execution = s; };
        callbacks.audioSettings = [&]
        { return active.audio; };
        callbacks.setAudioSettings = [&](const auto &s)
        { active.audio = s; };
        callbacks.playerUsesJoystick = [](unsigned)
        { return false; };
        callbacks.setPlayerJoystick = [](unsigned, bool) {};
        callbacks.setKeyboardMapping = [](const auto &) {};
        callbacks.hasRom = [&]
        { return board != nullptr; };
        callbacks.consoleProfileAvailable = []
        { return true; };
        callbacks.openRom = [&](Core::Cartridge cart, Common::SystemType, const auto &)
        {
            board = std::make_unique<Core::MasterSystem>(std::move(cart));
        };
        callbacks.frame = [&]() -> Window::FrameView
        {
            if (!board)
                return {};
            const auto frame = board->videoFrame();
            return {frame.rgba, frame.width, frame.height, frame.pitch};
        };
        callbacks.raster = [&](bool enabled) -> const Core::VideoRaster *
        {
            if (!board)
                return nullptr;
            board->deferComposition(enabled);
            return board->completedRaster();
        };
        Window::Window window(std::move(callbacks), {256, 192});
        window.open();
        const auto refresh = [&]
        {
            check(window.processEvents(), "Window closed during GPU switch");
            window.render();
            window.render();
        };
        window.requestOpen(fs::absolute("video.sms"));
        refresh();
        refresh();
        check(board && !board->deferred(), "Opening a game must default to CPU");
        board->runCycles(board->cyclesPerFrame());
        const auto toggle = [&]
        {
            const auto before = board->saveState();
            const auto *main = ImGui::FindWindowByName("R2SEGA8");
            const auto bar = ImHashStr("##MenuBar", 0, main->ID);
            ImGui::ActivateItemByID(ImHashStr("Display", 0, bar));
            window.render();
            const auto *menu = ImGui::FindWindowByName("###Menu_00");
            check(menu && menu->Active, "Display menu unavailable");
            ImGui::ActivateItemByID(ImHashStr("Render with GPU", 0, menu->ID));
            window.render();
            refresh();
            check(board->saveState() == before, "GPU switch changed machine state");
        };
        const auto checkRenderMenu = [&](bool enabled)
        {
            const auto *main = ImGui::FindWindowByName("R2SEGA8");
            ImGui::ActivateItemByID(ImHashStr("Display", 0, ImHashStr("##MenuBar", 0, main->ID)));
            window.render();
            const auto *menu = ImGui::FindWindowByName("###Menu_00");
            check(menu && menu->Active, "Display menu unavailable");
            ImGui::ActivateItemByID(ImHashStr("Render", 0, menu->ID));
            window.render();
            const auto *render = ImGui::FindWindowByName("###Menu_01");
            check(bool(render && render->Active) == enabled, "Render must open only outside GPU mode");
            ImGui::ClosePopupToLevel(0, true);
            window.render();
        };
        toggle();
        check(board->deferred(), "GPU did not start");
        checkRenderMenu(false);
        board->runCycles(board->cyclesPerFrame());
        refresh();
        check(board->completedRaster(), "No GPU frame");
        option(window, false, "Save Profile");
        option(window, true, "Save Game Profile");
        toggle();
        check(!board->deferred() && std::string(SDL_GetRendererName(SDL_GetRenderer(mainWindow()))) == "software",
              "Previous renderer not restored");
        checkRenderMenu(true);
        for (bool game : {false, true})
        {
            option(window, game, game ? "Restore Game Profile" : "Restore Profile");
            refresh();
            check(board->deferred(), "Profile lost GPU setting");
            active.execution.scanlinesEnabled = true;
            refresh();
            check(board->deferred(), "Scanlines left GPU rendering");
            active.execution.cropLeftEnabled = true;
            active.execution.smoothDithering = active.execution.enableTransparency = true;
            board->setVideoFilters(true, true);
            board->runCycles(board->cyclesPerFrame());
            refresh();
            check(board->completedRaster(), "Combined filters need a GPU frame");
            if (!game)
            {
                for (auto *label : {"Gauss Scanlines", "HQ2", "CRT", "CRT 3D", "ScaleFX", "None"})
                {
                    auto *main = ImGui::FindWindowByName("R2SEGA8");
                    ImGui::ActivateItemByID(ImHashStr("Display", 0, ImHashStr("##MenuBar", 0, main->ID)));
                    refresh();
                    auto *menu = ImGui::FindWindowByName("###Menu_00");
                    check(menu && menu->Active, "Display menu unavailable");
                    ImGui::ActivateItemByID(menu->GetID("Shaders"));
                    refresh();
                    auto *submenu = ImGui::FindWindowByName("###Menu_01");
                    check(submenu && submenu->Active, "Shaders submenu unavailable");
                    ImGui::ActivateItemByID(submenu->GetID(label));
                    refresh();
                    check(board->deferred() && board->completedRaster(), "Shader disabled GPU composition");
                    bool scaled = false;
                    for (auto *list : ImGui::GetDrawData()->CmdLists)
                        for (const auto &cmd : list->CmdBuffer)
                            if (!cmd.UserCallback && cmd.GetTexID() != ImTextureID_Invalid)
                            {
                                auto *tex = reinterpret_cast<SDL_Texture *>(cmd.GetTexID());
                                if (tex->w > 256 && tex->h > 192 && tex->format == SDL_PIXELFORMAT_RGBA32)
                                    scaled = true;
                            }
                    check(scaled == (std::string(label) != "None"), "Unexpected shader texture");
                }
            }
            active.execution.smoothDithering = active.execution.enableTransparency = false;
            board->setVideoFilters(false, false);
            active.execution.scanlinesEnabled = active.execution.cropLeftEnabled = false;
            refresh();
            check(board->deferred(), "GPU did not resume");
            toggle();
            check(!board->deferred(), "CPU did not resume");
        }
        toggle();
        option(window, false, "Restore Factory Defaults");
        refresh();
        check(!board->deferred(), "Factory reset left GPU enabled");
        std::string renderer;
        std::ifstream("resources/renderer.ini") >> renderer;
        check(renderer == "software", "GPU switch changed the saved driver");
    }

    // Opt-in hardware test. Run profile_tests --render-switches with a desktop.
    void renderSwitches()
    {
        fs::create_directories("resources");
        std::ofstream("resources/renderer.ini") << "software\n";
        std::array<std::uint8_t, 256 * 192 * 4> pixels{};
        Window::Callbacks callbacks;
        callbacks.frame = [&]() -> Window::FrameView
        { return {pixels.data(), 256, 192, 1024}; };
        Window::Window window(std::move(callbacks), {256, 192});
        window.open();
        Systems::EmulationWorker worker;
        const auto advance = [&]
        {
            pixels.fill(pixels.front() + 1);
            for (std::size_t i = 3; i < pixels.size(); i += 4)
                pixels[i] = 255;
        };
        const auto present = [&](auto start)
        { window.render(start); };
        window.processEvents();
        window.render();
        window.render();
        unsigned failures = 0;
        for (int pass = 0; pass < 3; ++pass)
        {
            if (pass == 2)
            {
                check(SDL_MaximizeWindow(mainWindow()) && SDL_SyncWindow(mainWindow()), "Maximize failed");
                window.processEvents();
                window.render();
            }
            for (int index : {2, 3, 0, 1, 0, 2, 0, 3, 0})
            {
                const auto &target = Window::renderBackends[index];
                std::cout << "Selecting " << target.label << std::endl;
                chooseRenderer(window, target.label, worker, advance);
                check(window.processEvents() && window.setVSync(pass != 0), "Transition failed");
                const std::string actual = SDL_GetRendererName(SDL_GetRenderer(mainWindow()));
                std::cout << "Active " << actual << std::endl;
                failures += actual != target.driver;
                for (int i = 0; i < 5; ++i)
                {
                    const auto expected = pixels.front();
                    check(window.processEvents() && worker.duringPresentation(advance, present), "Frame stalled");
                    if (actual == "software")
                    {
                        auto *surface = SDL_GetWindowSurface(mainWindow());
                        Uint8 red = 0;
                        check(surface && SDL_ReadSurfacePixel(surface, surface->w / 2, surface->h / 2, &red, nullptr, nullptr, nullptr) && red == expected, "Software frame did not update");
                    }
                }
                if (pass == 2)
                    check(SDL_GetWindowFlags(mainWindow()) & SDL_WINDOW_MAXIMIZED, "Maximized state lost");
            }
        }
        check(!failures, "Not all requested drivers were active");
    }

    void rendererAndWorker()
    {
        fs::create_directories("resources");
        std::ofstream("resources/renderer.ini") << "opengl\n";
        std::array<std::uint8_t, 8 * 8 * 4> pixels{};
        Window::Callbacks callbacks;
        callbacks.frame = [&]() -> Window::FrameView
        { return {pixels.data(), 8, 8, 32}; };
        Window::Window window(std::move(callbacks), {256, 192});
        window.open();
        window.processEvents();
        window.render();
        const auto preference = []
        {
            std::string name;
            std::ifstream("resources/renderer.ini") >> name;
            return name;
        };
        check(preference() == "software", "Dummy driver must recover from unavailable OpenGL");
        std::ofstream("resources/renderer.ini") << "invalid\n";
        Systems::EmulationWorker worker;
        std::thread::id thread;
        const auto advance = [&]
        { thread = std::this_thread::get_id(); pixels[0]++; };
        const auto present = [&](auto start)
        { window.render(start); };
        check(worker.duringPresentation(advance, present) && pixels[0] == 1 &&
                  thread != std::this_thread::get_id(),
              "Frame did not run on the worker");
        chooseRenderer(window, "Software", worker, advance);
        check(window.processEvents() && preference() == "software", "Manual renderer selection lost");
        window.render();
        try
        {
            worker.duringPresentation([]
                                      { throw std::logic_error("worker"); }, present);
            check(false, "Missing worker failure");
        }
        catch (const std::logic_error &)
        {
        }
        try
        {
            worker.duringPresentation(advance, [](auto start)
                                      { start(); throw std::logic_error("present"); });
        }
        catch (const std::logic_error &)
        {
        }
        check(pixels[0] == 2 && worker.duringPresentation(advance, present) && pixels[0] == 3,
              "Presentation failure left a pending job");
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
            auto *native = mainWindow();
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
            check(full && full->renderer == 0 && full->fullscreen == Window::FullscreenMode::Aspect, "Fullscreen profile save failed");
            shortcut(SDLK_ESCAPE, 0);
            option(window, false, "Restore Profile");
            check(SDL_GetWindowFlags(native) & SDL_WINDOW_FULLSCREEN, "Fullscreen restore failed");
            shortcut(SDLK_ESCAPE, 0);
            const auto priorWindow = SDL_GetWindowID(native);
            full->renderer = 2;
            full->fullscreen = Window::FullscreenMode::None;
            full->execution.smoothDithering = full->execution.enableTransparency = true;
            store.save(store.emulatorPath(), *full);
            option(window, false, "Restore Profile");
            check(window.processEvents() && window.setVSync(true), "Renderer switch broke VSync");
            window.render();
            native = mainWindow();
            check(SDL_GetWindowID(native) != priorWindow, "Fallback reused the previous native window");
            check(active.execution.smoothDithering && active.execution.enableTransparency &&
                      std::string(SDL_GetRendererName(SDL_GetRenderer(native))) == "software",
                  "Software fallback lost display filters");
            active.execution.smoothDithering = active.execution.enableTransparency = false;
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

int main(int argc, char **argv)
{
    try
    {
        Fixture fixture;
        if (argc == 2 && std::string(argv[1]) == "--gpu-switches")
        {
            gpuSwitches(fixture.dir / "profiles");
            return 0;
        }
        if (argc == 2 && std::string(argv[1]) == "--render-switches")
        {
            renderSwitches();
            return 0;
        }
        rendererAndWorker();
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