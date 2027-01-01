#include "Window.h"
#include "FullscreenController.h"
#include "DisplayMenu.h"
#include "ProfileMenu.h"
#include "Systems/AtomicFile.h"
#include <fstream>
#include <iostream>
#include "VideoLayout.h"
#include "VideoPresenter.h"
#include "FileManager.h"
#include "KeyboardDialog.h"
#include "KeyboardConfig.h"
#include "DebugWindow.h"
#include "NtscShaderPipeline.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// commctrl depende dos tipos Win32; este bloco deve permanecer depois de windows.h.
#include <commctrl.h>
#endif
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace R2SEGA8::Window
{
    static constexpr char emuName[] = "R2SEGA8 v." R2_APP_VERSION;

    static void drawSystemMenu(const Callbacks &callbacks)
    {
        if (!ImGui::BeginMenu("System"))
            return;
        const bool available = callbacks.executionSettings && callbacks.setExecutionSettings &&
                               (!callbacks.consoleProfileAvailable || callbacks.consoleProfileAvailable());
        if (ImGui::BeginMenu("Console Region", available))
        {
            auto settings = callbacks.executionSettings();
            for (const auto &option : {std::pair<const char *, Common::ConsoleProfile>{"Auto", Common::ConsoleProfile::Auto},
                                       {"NTSC", Common::ConsoleProfile::NTSC},
                                       {"PAL", Common::ConsoleProfile::PAL}})
                if (ImGui::MenuItem(option.first, nullptr, settings.consoleProfile == option.second))
                {
                    settings.consoleProfile = option.second;
                    callbacks.setExecutionSettings(settings);
                }
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
    }

    // Mantém o estado da interface e a posse dos recursos SDL3 e ImGui.
    struct Window::Impl
    {
        Callbacks callbacks;
        FileManager files;
        std::optional<ProfileStore> profiles;
        std::filesystem::path gameProfile;
        bool gameAutoLoad = false;
        KeyboardConfig keyboardConfig;
        R2Keyboard::KeyboardDialog keyboardDialog;
        std::unique_ptr<DebugWindow> debugger;
        SDL_Window *window = nullptr;
        SDL_Renderer *renderer = nullptr;
        RendererSelection backend;
        static constexpr int DirectGPU = RendererSelection::DirectGPU;
        using Shader = DisplayShader;
        Shader shader = Shader::None;
        VideoPresenter videoPresenter;
        DisplaySize nativeSize;
        unsigned displayScale = 3, pendingDisplayScale = 0;
        using Fullscreen = FullscreenMode;
        Fullscreen fullscreen = Fullscreen::None, pendingFullscreen = Fullscreen::None;
        FullscreenController fullscreenController;
        unsigned stateSlot = 1;
        SDL_DisplayID centerDisplay = 0;
        int fixedWidth = 0, fixedHeight = 0;
        float menuHeight = 0;
        bool maximized = false;
        bool vsync = false;
        std::chrono::nanoseconds refreshPeriod{};
        bool reportedMenuPause = false;
        std::string romName;
        std::string title;

        void updateRefreshPeriod()
        {
            const auto *mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
            const double rate = mode ? mode->refresh_rate : 0;
            refreshPeriod = std::isfinite(rate) && rate >= 1
                                ? std::chrono::nanoseconds(static_cast<std::int64_t>(SDL_NS_PER_SECOND / rate))
                                : std::chrono::nanoseconds{};
        }

        unsigned displayWidth() const
        {
            const bool crop = callbacks.executionSettings && callbacks.executionSettings().cropLeftEnabled;
            return crop && nativeSize.width > 8 ? nativeSize.width - 8 : nativeSize.width;
        }

#ifdef _WIN32
        HWND nativeWindow = nullptr;
        bool resizeHook = false;
        // Preserva os comandos de maximização e bloqueia somente bordas e o comando nativo de redimensionar.
        static LRESULT CALLBACK fixedWindowProc(HWND handle, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR, DWORD_PTR)
        {
            if (message == WM_SYSCOMMAND && (wparam & 0xfff0) == SC_SIZE)
                return 0;
            const auto result = DefSubclassProc(handle, message, wparam, lparam);
            if (message == WM_NCHITTEST && result >= HTLEFT && result <= HTBOTTOMRIGHT)
                return HTBORDER;
            return result;
        }
#endif
        // Aplica a escala à área de vídeo, acrescenta o menu e centraliza no monitor atual, inclusive após restaurar.
        void resizeDisplay(unsigned scale)
        {
            displayScale = scale;
            if (!centerDisplay)
            {
                centerDisplay = SDL_GetDisplayForWindow(window);
                if (!centerDisplay)
                    throw std::runtime_error(SDL_GetError());
            }
            if (SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED)
            {
                if (!SDL_RestoreWindow(window))
                    throw std::runtime_error(SDL_GetError());
                return; // A restauração pode ser assíncrona; o evento RESTORED conclui o tamanho solicitado.
            }
            maximized = false;
            const float density = std::max(1.0f, SDL_GetWindowPixelDensity(window));
            fixedWidth = static_cast<int>(std::lround(displayWidth() * displayScale / density));
            fixedHeight = static_cast<int>(std::lround(nativeSize.height * displayScale / density + menuHeight));
            if (!SDL_SetWindowSize(window, fixedWidth, fixedHeight))
                throw std::runtime_error(SDL_GetError());
            const auto centered = SDL_WINDOWPOS_CENTERED_DISPLAY(centerDisplay);
            if (!SDL_SetWindowPosition(window, centered, centered))
                throw std::runtime_error(SDL_GetError());
            centerDisplay = 0;
        }
        // Corrige tamanhos arbitrários sem impor limites que impeçam a maximização do gerenciador de janelas.
        void enforceDisplaySize()
        {
            if (fullscreen != Fullscreen::None || maximized || (SDL_GetWindowFlags(window) & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED)))
                return;
            int width = 0, height = 0;
            if (!SDL_GetWindowSize(window, &width, &height))
                throw std::runtime_error(SDL_GetError());
            if (width != fixedWidth || height != fixedHeight)
                if (!SDL_SetWindowSize(window, fixedWidth, fixedHeight))
                    throw std::runtime_error(SDL_GetError());
        }
        void setFullscreen(Fullscreen mode)
        {
            const bool ok = mode == Fullscreen::None ? fullscreenController.leave(window) : fullscreenController.enter(window);
            if (!ok)
                throw std::runtime_error(SDL_GetError());
            fullscreen = mode;
            updateRefreshPeriod();
            if (callbacks.displayTransitionCompleted)
                callbacks.displayTransitionCompleted();
            if (mode == Fullscreen::None)
            {
                resizeDisplay(displayScale);
            }
        }
        bool sdlReady = false;
        bool contextReady = false;
        bool platformReady = false;
        bool rendererReady = false;
        bool running = true, focused = false, minimized = false;
        // Consulta somente estado da interface; não conhece mapeamentos ou periféricos emulados.
        bool acceptsPointer() const
        {
            if (!contextReady || !running || !focused || minimized || files.isOpen() || keyboardDialog.active())
                return false;
            if (fullscreen != Fullscreen::None)
                return true;
            return !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
        }
        bool acceptsInput() const
        {
            if (!acceptsPointer())
                return false;
            if (fullscreen != Fullscreen::None)
                return true;
            const auto &io = ImGui::GetIO();
            return !io.WantCaptureKeyboard && !io.WantTextInput;
        }
        // Publica pausa de menus e disponibilidade de entrada também nos quadros sem eventos SDL.
        void notifyInput()
        {
            const bool menuPaused = fullscreen == Fullscreen::None && (files.isOpen() || keyboardDialog.active() ||
                                                                       (contextReady && ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)));
            if (menuPaused != reportedMenuPause)
            {
                reportedMenuPause = menuPaused;
                if (callbacks.menuPause)
                    callbacks.menuPause(menuPaused);
            }
            if (callbacks.inputAvailability)
                callbacks.inputAvailability(acceptsInput());
            if (callbacks.lightPhaser && !acceptsPointer())
                callbacks.lightPhaser(-1, -1, false);
        }
        // Compõe FPS antes do nome da ROM e evita atualizar o título nativo quando o texto não mudou.
        void updateTitle()
        {
            const double measured = callbacks.fps ? callbacks.fps() : 0;
            const double fps = std::isfinite(measured) && measured >= 0 ? measured : 0;
            char prefix[96];
            std::snprintf(prefix, sizeof(prefix), "%s | FPS : %.2f", emuName, fps);
            auto next = std::string(prefix);
            if (!romName.empty())
                next += " | " + romName;
            if (callbacks.executionSettings && callbacks.executionSettings().cpuOverclockEnabled)
                next += " | CPU OVERCLOCK enabled... Games can crash!!";
            if (next != title)
            {
                SDL_SetWindowTitle(window, next.c_str());
                title = std::move(next);
            }
        }
        Profile captureProfile() const
        {
            Profile profile;
            profile.execution = callbacks.executionSettings();
            profile.audio = callbacks.audioSettings();
            profile.keys = keyboardDialog.mapping();
            for (unsigned i = 0; i < profile.joystick.size(); ++i)
                profile.joystick[i] = callbacks.playerUsesJoystick(i);
            profile.scale = displayScale;
            profile.shader = shader;
            profile.renderer = backend.cpuRenderer();
            profile.renderWithGPU = backend.renderWithGPU;
            profile.fullscreen = fullscreen;
            profile.resolution = fullscreenController.selected();
            return profile;
        }

        bool confirmRestart(const Profile &profile) const
        {
            if (gameProfile.empty() || !callbacks.consoleProfileAvailable() ||
                callbacks.executionSettings().consoleProfile == profile.execution.consoleProfile)
                return true;
            const SDL_MessageBoxButtonData buttons[] = {
                {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Cancel"}, {0, 1, "Restart"}};
            const SDL_MessageBoxData dialog{SDL_MESSAGEBOX_WARNING, window, "Console Region",
                                            "Changing the region restarts the game. Unsaved progress will be lost.", 2, buttons, nullptr};
            int choice = -1;
            return SDL_ShowMessageBox(&dialog, &choice) && choice == 1;
        }

        void applyProfile(const Profile &profile)
        {
            callbacks.setExecutionSettings(profile.execution);
            callbacks.setAudioSettings(profile.audio);
            keyboardDialog.setMapping(profile.keys);
            callbacks.setKeyboardMapping(profile.keys);
            for (unsigned i = 0; i < profile.joystick.size(); ++i)
                callbacks.setPlayerJoystick(i, profile.joystick[i]);
            shader = profile.shader;
            backend.requestGPU(profile.renderWithGPU, profile.renderer);
            if (profile.resolution < 0)
                fullscreenController.selectDesktop();
            else
                fullscreenController.select(window, profile.resolution);
            pendingDisplayScale = profile.scale;
            pendingFullscreen = profile.fullscreen;
            std::cout << "Profile applied\n";
        }

        void perform(ProfileCommand command)
        {
            if (!profiles || command.action == ProfileAction::None)
                return;
            try
            {
                const auto path = command.game ? gameProfile : profiles->emulatorPath();
                if (command.action == ProfileAction::ToggleAuto)
                {
                    auto prefs = profiles->preferences();
                    auto &flag = command.game ? prefs.game : prefs.emulator;
                    flag = !flag;
                    profiles->setPreferences(prefs);
                    return;
                }
                if (path.empty())
                    return;
                if (command.action == ProfileAction::ToggleState)
                {
                    if (command.game)
                    {
                        profiles->setGameAutoLoad(path, !gameAutoLoad);
                        gameAutoLoad = !gameAutoLoad;
                    }
                    else
                    {
                        auto prefs = profiles->preferences();
                        prefs.autoLoad = !prefs.autoLoad;
                        profiles->setPreferences(prefs);
                    }
                }
                else if (command.action == ProfileAction::Save)
                    profiles->save(path, captureProfile());
                else if (command.action == ProfileAction::Restore)
                {
                    if (const auto profile = profiles->restore(path); profile && confirmRestart(*profile))
                        applyProfile(*profile);
                }
                else if (command.action == ProfileAction::Delete)
                    profiles->erase(path);
                else if (command.action == ProfileAction::Defaults)
                {
                    const Profile defaults;
                    if (confirmRestart(defaults))
                    {
                        applyProfile(defaults);
                        backend.pending = -1; // Seleção automática da SDL para esta sessão.
                        backend.persist = false;
                    }
                }
            }
            catch (const std::exception &error)
            {
                std::cerr << "Profiles: " << error.what() << '\n';
            }
        }

        // Encaminha ações e consultas ao seletor, sem inicializar recursos nativos.
        explicit Impl(Callbacks handlers, DisplaySize size)
            : callbacks(std::move(handlers)),
              files([this](Core::Cartridge cartridge, Common::SystemType type)
                    {
                        if (!callbacks.openRom)
                            throw std::runtime_error("ROM loading callback is not configured.");
                        const auto name = cartridge.path().filename().u8string();
                        std::filesystem::path path;
                        std::optional<Profile> profile;
                        if (profiles)
                        {
                            path = profiles->gamePath(type, cartridge);
                            if (profiles->preferences().game)
                                profile = profiles->restore(path);
                        }
                        // A Engine precisa da região antes de construir a placa. Só publica as
                        // demais preferências depois que a nova ROM tiver sido aceita.
                        const auto settings = profile ? profile->execution :
                            (callbacks.executionSettings ? callbacks.executionSettings() : Common::ExecutionSettings{});
                        callbacks.openRom(std::move(cartridge), type, settings);
                        gameProfile = std::move(path);
                        if (profile)
                            applyProfile(*profile);
                        if (profiles)
                        {
                            gameAutoLoad = profiles->gameAutoLoad(gameProfile);
                            if ((profiles->preferences().autoLoad || gameAutoLoad) && callbacks.autoLoadLastState)
                            {
                                if (const auto slot = callbacks.autoLoadLastState())
                                    stateSlot = slot;
                            }
                        }
                        // Atualiza somente após a aplicação confirmar o carregamento sem lançar exceção.
                        romName = name;
                        updateTitle(); }),
              nativeSize(size)
        {
            const auto limit = static_cast<unsigned>(std::numeric_limits<int>::max() / 10);
            if (!size.width || !size.height || size.width > limit || size.height > limit)
                throw std::invalid_argument("Invalid native presentation size.");
        }
        // Notifica o encerramento uma única vez, mesmo com múltiplos eventos na fila.
        void requestExit()
        {
            if (!running)
                return;
            running = false;
            if (callbacks.exit)
                callbacks.exit();
        }

        // Solicita reinicialização somente quando a aplicação informa uma ROM ativa.
        void requestReset()
        {
            if (callbacks.reset && callbacks.hasRom && callbacks.hasRom())
                callbacks.reset();
        }

        // Descarrega pela aplicação e restaura o título após a conclusão da ação.
        void requestUnload()
        {
            if (callbacks.unload && callbacks.hasRom && callbacks.hasRom())
            {
                callbacks.unload();
                if (callbacks.hasRom())
                    return;
                gameProfile.clear();
                gameAutoLoad = false;
                romName.clear();
                updateTitle();
            }
        }
        static int rendererIndex(std::string_view name)
        {
            for (int i = 0; i < static_cast<int>(renderBackends.size()); ++i)
                if (name == renderBackends[i].driver)
                    return i;
            return -1;
        }

        void detachResizeHook()
        {
#ifdef _WIN32
            if (resizeHook)
                RemoveWindowSubclass(nativeWindow, fixedWindowProc, 1);
            resizeHook = false;
#endif
        }

        void attachResizeHook()
        {
#ifdef _WIN32
            nativeWindow = static_cast<HWND>(SDL_GetPointerProperty(
                SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
            if (nativeWindow)
            {
                if (!SetWindowSubclass(nativeWindow, fixedWindowProc, 1, 0))
                    throw std::runtime_error("Unable to install window sizing policy.");
                resizeHook = true;
            }
#endif
        }

        void replaceRenderWindow()
        {
            // O formato de pixel do OpenGL e as superfícies de apresentação podem
            // permanecer associados à janela nativa mesmo após SDL_DestroyRenderer.
            const auto flags = SDL_GetWindowFlags(window);
            const auto mode = fullscreen;
            if (mode != Fullscreen::None)
                setFullscreen(Fullscreen::None);
            if (flags & SDL_WINDOW_MAXIMIZED)
            {
                SDL_RestoreWindow(window);
                SDL_SyncWindow(window);
            }
            int width = fixedWidth, height = fixedHeight, x = 0, y = 0;
            SDL_GetWindowSize(window, &width, &height);
            const bool positioned = SDL_GetWindowPosition(window, &x, &y);
            auto *replacement = SDL_CreateWindow(SDL_GetWindowTitle(window), width, height,
                                                 SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
            if (!replacement)
                throw std::runtime_error(SDL_GetError());
            if (positioned)
                SDL_SetWindowPosition(replacement, x, y);
            SDL_DestroyWindow(window);
            window = replacement;
            SDL_ShowWindow(window);
            if (flags & SDL_WINDOW_MAXIMIZED)
                SDL_MaximizeWindow(window);
            if (mode != Fullscreen::None)
                setFullscreen(mode);
            if (flags & SDL_WINDOW_MINIMIZED)
                SDL_MinimizeWindow(window);
            if (debugger)
                debugger->setParent(window);
        }

        void destroyRenderer()
        {
            detachResizeHook();
            if (rendererReady)
                ImGui_ImplSDLRenderer3_Shutdown();
            if (platformReady)
                ImGui_ImplSDL3_Shutdown();
            rendererReady = platformReady = false;
            videoPresenter.release();
            if (renderer)
                SDL_DestroyRenderer(renderer);
            renderer = nullptr;
            vsync = false;
            backend.active = -1;
        }

        bool createRenderer(const char *driver)
        {
            if (driver && std::string_view(driver) == SDL_GPU_RENDERER)
            {
                const auto props = SDL_CreateProperties();
                if (!props)
                    return false;
                SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER, window);
                SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING, SDL_GPU_RENDERER);
                SDL_SetStringProperty(props, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "direct3d12");
                renderer = SDL_CreateRendererWithProperties(props);
                SDL_DestroyProperties(props);
            }
            else
                renderer = SDL_CreateRenderer(window, driver);
            if (!renderer)
                return false;
            const auto *selected = SDL_GetRendererName(renderer);
            const std::string_view name = selected ? selected : "";
            if (!SDL_SetRenderVSync(renderer, 0))
                return false;
            platformReady = ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
            if (!platformReady)
                return SDL_SetError("Unable to initialize the ImGui SDL3 backend.");
            rendererReady = ImGui_ImplSDLRenderer3_Init(renderer);
            if (!rendererReady)
                return SDL_SetError("Unable to initialize the ImGui renderer backend.");
            backend.active = name == SDL_GPU_RENDERER ? DirectGPU : rendererIndex(name);
            attachResizeHook();
            focused = (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0;
            minimized = (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0;
            updateRefreshPeriod();
            return true;
        }

        static constexpr auto rendererPath = "resources/renderer.ini";

        void saveRenderer() const
        {
            if (backend.active < 0)
                return;
            try
            {
                const auto line = std::string(renderBackends[backend.active].driver) + '\n';
                Systems::writeAtomicFile(rendererPath, {line.begin(), line.end()});
            }
            catch (const std::exception &error)
            {
                std::cerr << "Renderer preference: " << error.what() << '\n';
            }
        }

        void selectRenderer(int requested, bool persist)
        {
            backend.fallback = false;
            if (!renderer || requested != backend.active)
            {
                if (renderer)
                {
                    destroyRenderer();
                    replaceRenderWindow();
                }
                const char *driver = requested == DirectGPU ? SDL_GPU_RENDERER : requested < 0 ? nullptr
                                                                                               : renderBackends[requested].driver;
                if (!createRenderer(driver))
                {
                    const std::string error = SDL_GetError();
                    destroyRenderer();
                    if (requested == DirectGPU)
                    {
                        std::cerr << "VDPGPU unavailable (" << error << "). Restoring previous renderer.\n";
                        backend.fallbackToCPU();
                        backend.pending.reset();
                        replaceRenderWindow();
                        selectRenderer(backend.previous, false);
                        return;
                    }
                    if (requested == 0)
                        throw std::runtime_error(error);
                    // Uma tentativa parcial também pode deixar a janela incompatível.
                    replaceRenderWindow();
                    if (!createRenderer("software"))
                        throw std::runtime_error(SDL_GetError());
                    backend.fallback = true;
                    std::cerr << "Renderer unavailable (" << error << "). Using Software.\n";
                }
                if (debugger)
                    debugger->snapToParent();
                if (debugger && callbacks.displayTransitionCompleted)
                    callbacks.displayTransitionCompleted();
            }
            if (persist)
                saveRenderer();
        }

        void initializeRenderer()
        {
            for (int i = 0; i < SDL_GetNumRenderDrivers(); ++i)
                if (const auto *name = SDL_GetRenderDriver(i))
                {
                    if (const int index = rendererIndex(name); index >= 0)
                        backend.available[index] = true;
#ifdef _WIN32
                    if (callbacks.raster && std::string_view(name) == SDL_GPU_RENDERER)
                        backend.gpuAvailable = true;
#endif
                }
            std::ifstream config(rendererPath);
            std::string saved;
            std::getline(config, saved);
            config.close();
            if (!saved.empty() && saved.back() == '\r')
                saved.pop_back();
            const auto *hint = SDL_GetHint(SDL_HINT_RENDER_DRIVER);
            const int preferred = hint && *hint ? -1 : rendererIndex(saved);
            selectRenderer(preferred, false);
            if (backend.fallback && preferred >= 0)
                saveRenderer();
        }

        ~Impl()
        {
            debugger.reset();
            destroyRenderer();
            if (contextReady)
                ImGui::DestroyContext();
            if (window)
                SDL_DestroyWindow(window);
            if (sdlReady)
                SDL_Quit();
        }
    };

    Window::Window(Callbacks callbacks, DisplaySize nativeSize) : impl_(std::make_unique<Impl>(std::move(callbacks), nativeSize)) {}
    Window::~Window() = default;

    void Window::open()
    {
        auto &state = *impl_;
        if (state.sdlReady)
            throw std::logic_error("Window session has already been initialized.");
        if (!SDL_Init(SDL_INIT_VIDEO))
            throw std::runtime_error(SDL_GetError());
        state.sdlReady = true;
        const float scale = std::max(1.0f, SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay()));
        state.window =
            SDL_CreateWindow(emuName, static_cast<int>(state.nativeSize.width * state.displayScale), static_cast<int>(state.nativeSize.height * state.displayScale),
                             SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
        if (!state.window)
            throw std::runtime_error(SDL_GetError());
        state.updateRefreshPeriod();
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        state.contextReady = true;
        auto &io = ImGui::GetIO();
        state.keyboardDialog.setMapping(state.keyboardConfig.load());
        if (state.callbacks.setKeyboardMapping)
            state.callbacks.setKeyboardMapping(state.keyboardDialog.mapping());
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        // Navegação ociosa não captura as setas do jogo; popups e campos ativos continuam bloqueando entrada.
        io.ConfigNavCaptureKeyboard = false;
        io.IniFilename = nullptr;
        ImGui::StyleColorsDark();
        ImGui::GetStyle().ScaleAllSizes(scale);
        ImGui::GetStyle().FontScaleDpi = scale;
        state.initializeRenderer();
        // Mede a fonte real antes de definir o tamanho inicial, incluindo o menu sem reduzir a área de vídeo.
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        state.menuHeight = ImGui::GetFrameHeight();
        ImGui::EndFrame();
        if (!state.callbacks.profileDirectory.empty())
        {
            state.profiles.emplace(state.callbacks.profileDirectory);
            if (state.profiles->preferences().emulator)
                state.perform({ProfileAction::Restore, false});
        }
        if (const auto *hint = SDL_GetHint(SDL_HINT_RENDER_DRIVER); hint && *hint)
        {
            state.backend.pending.reset();
            state.backend.renderWithGPU = false;
        }
        state.resizeDisplay(state.pendingDisplayScale ? std::exchange(state.pendingDisplayScale, 0u) : state.displayScale);
        if (state.pendingFullscreen != Impl::Fullscreen::None)
            state.setFullscreen(std::exchange(state.pendingFullscreen, Impl::Fullscreen::None));
        state.updateTitle();
        state.debugger = std::make_unique<DebugWindow>(state.callbacks, state.window);
    }

    void Window::requestOpen(const std::filesystem::path &path)
    {
        impl_->files.requestOpen(path);
    }

    bool Window::setVSync(bool enabled)
    {
        auto &state = *impl_;
        if (!state.rendererReady)
            throw std::logic_error("Open the window before configuring VSync.");
        if (state.vsync == enabled)
            return true;
        if (!SDL_SetRenderVSync(state.renderer, enabled ? 1 : 0))
            return false;
        state.vsync = enabled;
        return true;
    }

    std::chrono::nanoseconds Window::refreshPeriod() const
    {
        return impl_->refreshPeriod;
    }

    bool Window::isMinimized() const
    {
        const auto &state = *impl_;
        return !state.window || state.minimized || (SDL_GetWindowFlags(state.window) & SDL_WINDOW_MINIMIZED) != 0;
    }

    bool Window::processEvents()
    {
        auto &state = *impl_;
        if (!state.rendererReady)
            throw std::logic_error("Open the window before processing events.");
        SDL_Event event;
        while (SDL_PollEvent(&event))
        {
            if (state.debugger && state.debugger->processEvent(event))
                continue;
            // A captura do diálogo tem prioridade sobre os atalhos e a entrada de jogo.
            if (state.keyboardDialog.processEvent(event, SDL_GetWindowID(state.window)))
                continue;
            ImGui_ImplSDL3_ProcessEvent(&event);
            const auto ownID = SDL_GetWindowID(state.window);
            const bool windowEvent = event.type >= SDL_EVENT_WINDOW_FIRST && event.type <= SDL_EVENT_WINDOW_LAST;
            const bool keyEvent = event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP;
            const bool ownEvent =
                (!windowEvent || event.window.windowID == ownID) && (!keyEvent || event.key.windowID == 0 || event.key.windowID == ownID);
            if (event.type == SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED || (ownEvent && event.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED))
                state.updateRefreshPeriod();
            if (ownEvent)
            {
                if (event.type == SDL_EVENT_WINDOW_FOCUS_GAINED)
                    state.focused = true;
                if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST)
                    state.focused = false;
                if (event.type == SDL_EVENT_WINDOW_MINIMIZED)
                    state.minimized = true;
                if (event.type == SDL_EVENT_WINDOW_MAXIMIZED)
                {
                    state.maximized = true;
                    state.minimized = false;
                }
                if (event.type == SDL_EVENT_WINDOW_RESTORED)
                {
                    state.minimized = false;
                    state.maximized = false;
                    if (state.fullscreen == Impl::Fullscreen::None)
                        state.resizeDisplay(state.displayScale);
                }
                if (event.type == SDL_EVENT_WINDOW_RESIZED)
                    state.enforceDisplaySize();
                if (state.debugger && (event.type == SDL_EVENT_WINDOW_MOVED || event.type == SDL_EVENT_WINDOW_RESIZED ||
                                       event.type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED))
                    state.debugger->snapToParent();
                if (event.type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED && !state.maximized && state.fullscreen == Impl::Fullscreen::None)
                    state.resizeDisplay(state.displayScale);
            }
            if (event.type == SDL_EVENT_QUIT ||
                (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == SDL_GetWindowID(state.window)))
                state.requestExit();
            if (ownEvent && event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.key == SDLK_F12 &&
                !(event.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_SHIFT | SDL_KMOD_GUI)) && !state.files.isOpen())
                state.requestReset();
            if (ownEvent && state.focused && !state.minimized && !state.files.isOpen() && event.type == SDL_EVENT_KEY_DOWN &&
                !event.key.repeat && !(event.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_SHIFT | SDL_KMOD_GUI)) &&
                state.callbacks.canSaveState && state.callbacks.canSaveState())
            {
                if (event.key.key == SDLK_F5 && state.callbacks.saveState)
                    state.callbacks.saveState(state.stateSlot);
                if (event.key.key == SDLK_F6 && state.callbacks.loadState)
                    state.callbacks.loadState(state.stateSlot);
            }
            // Pause/Break é uma ação da aplicação: continua disponível quando o jogo está pausado ou um menu captura o teclado.
            if (ownEvent && state.focused && !state.minimized && event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat &&
                event.key.key == SDLK_PAUSE && !(event.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_SHIFT | SDL_KMOD_GUI)) &&
                state.callbacks.togglePause && state.callbacks.hasRom && state.callbacks.hasRom())
                state.callbacks.togglePause();
            if (ownEvent && event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && state.profiles &&
                (event.key.mod & SDL_KMOD_CTRL) && (event.key.mod & SDL_KMOD_SHIFT) &&
                !(event.key.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI)) && !state.files.isOpen() &&
                (event.key.key == SDLK_E || event.key.key == SDLK_G))
            {
                state.perform({ProfileAction::Save, event.key.key == SDLK_G});
                continue;
            }
            if (ownEvent && state.fullscreen != Impl::Fullscreen::None && event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat &&
                event.key.key == SDLK_ESCAPE)
            {
                state.setFullscreen(Impl::Fullscreen::None);
                continue;
            }
            if (ownEvent && state.focused && !state.minimized && !state.files.isOpen() && event.type == SDL_EVENT_KEY_DOWN &&
                !event.key.repeat &&
                ((event.key.key == SDLK_F && (event.key.mod & SDL_KMOD_CTRL) && !(event.key.mod & (SDL_KMOD_ALT | SDL_KMOD_SHIFT | SDL_KMOD_GUI))) ||
                 (event.key.key == SDLK_RETURN && (event.key.mod & SDL_KMOD_ALT) && !(event.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_SHIFT | SDL_KMOD_GUI)))))
            {
                state.setFullscreen(state.fullscreen == Impl::Fullscreen::None ? Impl::Fullscreen::Aspect : Impl::Fullscreen::None);
                continue;
            }
            if (ownEvent && state.fullscreen == Impl::Fullscreen::None && event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && (event.key.mod & SDL_KMOD_CTRL) &&
                !(event.key.mod & (SDL_KMOD_ALT | SDL_KMOD_GUI)) && event.key.key >= SDLK_1 && event.key.key <= SDLK_5)
                state.resizeDisplay(static_cast<unsigned>(event.key.key - SDLK_1 + 1));
            if (ownEvent && state.fullscreen == Impl::Fullscreen::None && event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.key == SDLK_O &&
                (event.key.mod & SDL_KMOD_CTRL))
                state.files.requestOpen();
            if (state.fullscreen == Impl::Fullscreen::None && event.type == SDL_EVENT_DROP_FILE && event.drop.data)
                state.files.requestOpen(std::filesystem::u8path(event.drop.data));
            if (ownEvent && state.callbacks.inputEvent)
                state.callbacks.inputEvent(event, state.acceptsInput());
        }
        if (state.running && state.backend.pending)
        {
            const int requested = *state.backend.pending;
            state.backend.pending.reset();
            state.selectRenderer(requested, std::exchange(state.backend.persist, false));
        }
        state.notifyInput();
        return state.running;
    }

    void Window::render(const std::function<void()> &afterUpload)
    {
        auto &state = *impl_;
        if (!state.rendererReady)
            throw std::logic_error("Open the window before rendering.");
        // A geometria acompanha o console carregado e preserva a escala escolhida.
        if (state.callbacks.presentationSize)
        {
            const auto size = state.callbacks.presentationSize();
            if (size.first && size.second && (size.first != state.nativeSize.width || size.second != state.nativeSize.height))
            {
                state.nativeSize = {size.first, size.second};
                if (state.fullscreen == Impl::Fullscreen::None && !state.maximized &&
                    !(SDL_GetWindowFlags(state.window) & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED)))
                    state.resizeDisplay(state.displayScale);
            }
        }
        state.updateTitle();
        if (SDL_GetWindowFlags(state.window) & SDL_WINDOW_MINIMIZED)
        {
            state.minimized = true;
            state.notifyInput();
            if (state.debugger)
                state.debugger->render();
            return;
        }
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        const auto *viewport = ImGui::GetMainViewport();
        const bool fullscreen = state.fullscreen != Impl::Fullscreen::None;
        bool openAbout = false;
        ImGui::SetNextWindowPos(fullscreen ? viewport->Pos : viewport->WorkPos);
        ImGui::SetNextWindowSize(fullscreen ? viewport->Size : viewport->WorkSize);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        const bool visible = ImGui::Begin("R2SEGA8", nullptr,
                                          ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                              (fullscreen ? 0 : ImGuiWindowFlags_MenuBar) | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PopStyleVar(2);
        if (visible)
        {
            if (!fullscreen && ImGui::BeginMenuBar())
            {
                if (ImGui::BeginMenu("File"))
                {
                    if (ImGui::MenuItem("Open...", "Ctrl+O"))
                        state.files.requestOpen();
                    const bool loaded = state.callbacks.hasRom && state.callbacks.hasRom();
                    if (ImGui::MenuItem("Reset", "F12", false, loaded && static_cast<bool>(state.callbacks.reset)))
                        state.requestReset();
                    if (ImGui::MenuItem("Unload", nullptr, false, loaded && static_cast<bool>(state.callbacks.unload)))
                        state.requestUnload();
                    ImGui::Separator();
                    const bool canState = state.callbacks.canSaveState && state.callbacks.canSaveState();
                    if (ImGui::MenuItem("Save State", "F5", false, canState && static_cast<bool>(state.callbacks.saveState)))
                        state.callbacks.saveState(state.stateSlot);
                    if (ImGui::MenuItem("Load State", "F6", false, canState && static_cast<bool>(state.callbacks.loadState)))
                        state.callbacks.loadState(state.stateSlot);
                    if (ImGui::BeginMenu("Save State Slot", canState))
                    {
                        for (unsigned slot = 1; slot <= 3; ++slot)
                        {
                            const auto label = std::string("Slot ") + std::to_string(slot);
                            if (ImGui::MenuItem(label.c_str(), nullptr, state.stateSlot == slot))
                                state.stateSlot = slot;
                        }
                        ImGui::EndMenu();
                    }
                    ImGui::Separator();
                    if (state.profiles)
                    {
                        const bool global = state.profiles->preferences().autoLoad;
                        if (ImGui::MenuItem("Auto-load Last Save-State (Global)", nullptr, global))
                            state.perform({ProfileAction::ToggleState, false});
                        if (ImGui::MenuItem("Auto-load Last Save-State (Current Game)", nullptr, state.gameAutoLoad,
                                            loaded && !global && !state.gameProfile.empty()))
                            state.perform({ProfileAction::ToggleState, true});
                        ImGui::Separator();
                    }
                    if (ImGui::BeginMenu("Recent Files", !state.files.recentFiles().empty()))
                    {
                        const auto &recent = state.files.recentFiles();
                        for (std::size_t i = 0; i < recent.size(); ++i)
                        {
                            ImGui::PushID(static_cast<int>(i));
                            const auto name = recent[i].filename().u8string();
                            if (ImGui::MenuItem(name.c_str()))
                                state.files.requestOpen(recent[i]);
                            ImGui::PopID();
                        }
                        ImGui::EndMenu();
                    }
                    ImGui::Separator();
                    if (ImGui::MenuItem("Exit"))
                        state.requestExit();
                    ImGui::EndMenu();
                }

                if (ImGui::BeginMenu("Options"))
                {
                    drawSystemMenu(state.callbacks);
                    ImGui::Separator();
                    drawDisplayMenu({state.callbacks, state.fullscreenController, state.window, state.displayScale,
                                     state.pendingDisplayScale, state.pendingFullscreen, state.shader, state.backend});

                    ImGui::Separator();
                    if (ImGui::BeginMenu("Audio", state.callbacks.audioSettings && state.callbacks.setAudioSettings))
                    {
                        auto settings = state.callbacks.audioSettings();
                        const char *labels[] = {"Master Sound", "Tone 1", "Tone 2", "Tone 3", "Noise"};
                        bool changed = false;
                        // Mantém o menu aberto para ajustar vários canais, como no mixer do R2BOY.
                        ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
                        for (unsigned index = 0; index < 5; ++index)
                        {
                            if (index)
                                ImGui::Separator();
                            ImGui::PushID(static_cast<int>(index));
                            auto &control = index ? settings.channels[index - 1] : settings.master;
                            changed |= ImGui::MenuItem(labels[index], nullptr, &control.enabled);
                            ImGui::SetNextItemWidth(160.0f);
                            changed |= ImGui::SliderInt("Volume", &control.volume, 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp);
                            ImGui::PopID();
                        }
                        ImGui::PopItemFlag();
                        if (changed)
                            state.callbacks.setAudioSettings(settings);
                        ImGui::EndMenu();
                    }
                    ImGui::Separator();
                    if (ImGui::BeginMenu("Input", state.callbacks.executionSettings && state.callbacks.setExecutionSettings))
                    {
                        auto settings = state.callbacks.executionSettings();
                        if (ImGui::MenuItem("Enable Light Phaser", nullptr, &settings.lightPhaserEnabled))
                            state.callbacks.setExecutionSettings(settings);
                        ImGui::Separator();
                        if (ImGui::BeginMenu("Player Controller", state.callbacks.playerUsesJoystick && state.callbacks.setPlayerJoystick))
                        {
                            for (unsigned player = 0; player < 2; ++player)
                            {
                                if (ImGui::BeginMenu(player == 0 ? "Player 1" : "Player 2"))
                                {
                                    const bool joystick = state.callbacks.playerUsesJoystick(player);
                                    if (ImGui::MenuItem("Keyboard", nullptr, !joystick))
                                        state.callbacks.setPlayerJoystick(player, false);
                                    if (ImGui::MenuItem("Joystick", nullptr, joystick))
                                        state.callbacks.setPlayerJoystick(player, true);
                                    ImGui::EndMenu();
                                }
                            }
                            ImGui::EndMenu();
                        }
                        ImGui::Separator();
                        if (ImGui::MenuItem("Invert buttons: 1 and 2", nullptr, &settings.invert12Enabled))
                        {
                            settings.invertT1112Enabled = false;
                            settings.invertT1T221Enabled = false;
                            state.callbacks.setExecutionSettings(settings);
                        }

                        if (ImGui::MenuItem("Use Y/B Buttons for 1/2 (SNES Style)", nullptr, &settings.invertT1112Enabled))
                        {
                            settings.invert12Enabled = false;
                            settings.invertT1T221Enabled = false;
                            state.callbacks.setExecutionSettings(settings);
                        }

                        if (ImGui::MenuItem("Use B/Y Buttons for 1/2 (SNES Style Inverted)", nullptr, &settings.invertT1T221Enabled))
                        {
                            settings.invert12Enabled = false;
                            settings.invertT1112Enabled = false;
                            state.callbacks.setExecutionSettings(settings);
                        }
                        ImGui::Separator();
                        if (ImGui::MenuItem("Configure Keyboard..."))
                        {
                            std::array<int, 10> order{0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
                            if (settings.invertT1112Enabled)
                                order = {0, 1, 2, 3, 6, 4, 7, 5, 8, 9};
                            else if (settings.invertT1T221Enabled)
                                order = {0, 1, 2, 3, 4, 6, 5, 7, 8, 9};
                            else if (settings.invert12Enabled)
                                order = {0, 1, 2, 3, 5, 4, 6, 7, 8, 9};
                            state.keyboardDialog.open(order);
                        }
                        ImGui::EndMenu();
                    }
                    ImGui::Separator();
                    if (ImGui::BeginMenu("Hacks", state.callbacks.executionSettings && state.callbacks.setExecutionSettings))
                    {
                        auto settings = state.callbacks.executionSettings();
                        if (ImGui::MenuItem("Enable Fast-Forward", "Tab / R2 (hold)", &settings.fastForwardEnabled))
                            state.callbacks.setExecutionSettings(settings);
                        if (ImGui::MenuItem("Enable Rewind", "Caps Lock / L2 (hold)", &settings.rewindEnabled))
                            state.callbacks.setExecutionSettings(settings);
                        if (ImGui::BeginMenu("Rewind Level", settings.rewindEnabled))
                        {
                            using R2SEGA8::Common::RewindLevel;
                            for (const auto &option : {std::pair{"Light", RewindLevel::Light},
                                                       std::pair{"Normal", RewindLevel::Normal},
                                                       std::pair{"Precise", RewindLevel::Precise}})
                                if (ImGui::MenuItem(option.first, nullptr, settings.rewindLevel == option.second))
                                {
                                    settings.rewindLevel = option.second;
                                    state.callbacks.setExecutionSettings(settings);
                                }
                            ImGui::EndMenu();
                        }
                        ImGui::Separator();
                        if (ImGui::MenuItem("Enable Unlimited Sprites", nullptr, &settings.unlimitedSpritesEnabled))
                            state.callbacks.setExecutionSettings(settings);
                        ImGui::Separator();
                        if (ImGui::MenuItem("Enable CPU Overclock", nullptr, &settings.cpuOverclockEnabled))
                            state.callbacks.setExecutionSettings(settings);
                        ImGui::BeginDisabled(!settings.cpuOverclockEnabled);
                        ImGui::SetNextItemWidth(150.0f);
                        if (ImGui::SliderFloat("CPU Multiplier", &settings.cpuMultiplier, 1.0f, 2.0f, "%.2fx", ImGuiSliderFlags_AlwaysClamp))
                            state.callbacks.setExecutionSettings(settings);
                        ImGui::EndDisabled();
                        ImGui::EndMenu();
                    }
                    ImGui::EndMenu();
                }

                // Menu Profiles
                if (state.profiles)
                    state.perform(drawProfileMenu(*state.profiles, state.gameProfile));

                if (ImGui::BeginMenu("Debug"))
                {
                    if (ImGui::MenuItem("Disassembler", nullptr, state.debugger && state.debugger->isOpen()))
                    {
                        if (state.debugger->isOpen())
                            state.debugger->close();
                        else
                        {
                            state.debugger->open();
                            if (state.callbacks.debugOpen)
                                state.callbacks.debugOpen();
                        }
                    }
                    ImGui::EndMenu();
                }
                if (ImGui::BeginMenu("About"))
                {
                    openAbout = ImGui::MenuItem("About R2SEGA8");
                    ImGui::EndMenu();
                }
                ImGui::EndMenuBar();
            }
            if (openAbout)
                ImGui::OpenPopup("About R2SEGA8");
            ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
            bool aboutVisible = true;
            if (ImGui::BeginPopupModal("About R2SEGA8", &aboutVisible, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
            {
                ImGui::TextUnformatted("Software livre e aberto para a comunidade.");
                ImGui::TextUnformatted("Ver licen\xC3\xA7"
                                       "a de uso.");
                ImGui::Spacing();
                ImGui::TextUnformatted("Vers\xC3\xA3"
                                       "o: " R2_APP_VERSION " - Data: 23/11/2026");
                ImGui::EndPopup();
            }
            if (state.callbacks.frame)
                state.videoPresenter.draw(state.window, state.renderer, state.nativeSize,
                                          state.displayWidth(), state.fullscreen, state.shader, state.callbacks, state.acceptsPointer(),
                                          state.backend);
            // Consome as consultas antes das ações, que podem invalidar os bytes apresentados.
            if (!fullscreen)
            {
                state.files.draw();
                state.keyboardDialog.draw([&](const R2Keyboard::Mapping &mapping)
                                          {
                    if (!state.keyboardConfig.save(mapping)) return false;
                    if (state.callbacks.setKeyboardMapping) state.callbacks.setKeyboardMapping(mapping);
                    return true; });
            }
        }
        ImGui::End();
        ImGui::Render();
        state.notifyInput();
        // A textura já recebeu o quadro. Daqui até o Present nenhum callback pode
        // consultar a placa em paralelo com o próximo quadro.
        if (afterUpload && state.running && !state.reportedMenuPause && !state.backend.pending &&
            !state.pendingDisplayScale && state.pendingFullscreen == Impl::Fullscreen::None &&
            !state.debugger->isOpen())
            afterUpload();
        const auto &io = ImGui::GetIO();
        if (!SDL_SetRenderScale(state.renderer, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y) ||
            !SDL_SetRenderDrawColor(state.renderer, fullscreen ? 0 : 18, fullscreen ? 0 : 21, fullscreen ? 0 : 28, 255) || !SDL_RenderClear(state.renderer))
            throw std::runtime_error(SDL_GetError());
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), state.renderer);
        if (!SDL_RenderPresent(state.renderer))
            throw std::runtime_error(SDL_GetError());
        if (state.debugger)
            state.debugger->render();
        // Aplica ações do menu depois de apresentar o quadro com a geometria usada durante seu desenho.
        if (state.pendingDisplayScale)
        {
            const auto scale = state.pendingDisplayScale;
            state.pendingDisplayScale = 0;
            state.resizeDisplay(scale);
        }
        if (state.pendingFullscreen != Impl::Fullscreen::None)
        {
            const auto mode = state.pendingFullscreen;
            state.pendingFullscreen = Impl::Fullscreen::None;
            state.setFullscreen(mode);
            state.notifyInput();
        }
    }
}