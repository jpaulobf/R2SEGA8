#include "Systems/Input.h"
#include "Systems/PauseState.h"
#include "Window/Window.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <fstream>
#include <imgui.h>
#include <imgui_internal.h>
#include <iostream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace
{
    SDL_Texture *videoTexture(unsigned width, unsigned height)
    {
        for (const auto *list : ImGui::GetDrawData()->CmdLists)
            for (const auto &command : list->CmdBuffer)
            {
                if (command.UserCallback || command.GetTexID() == ImTextureID_Invalid)
                    continue;
                auto *texture = reinterpret_cast<SDL_Texture *>(command.GetTexID());
                float w = 0, h = 0;
                if (SDL_GetTextureSize(texture, &w, &h) && w == width && h == height)
                    return texture;
            }
        return nullptr;
    }
    // Confirma que um quadro neutro chegou ao backend como textura com filtro de pixels.
    bool hasVideoTexture(unsigned width, unsigned height, SDL_ScaleMode expectedFilter = SDL_SCALEMODE_NEAREST)
    {
        const auto *data = ImGui::GetDrawData();
        for (const auto *list : data->CmdLists)
            for (const auto &command : list->CmdBuffer)
            {
                if (command.UserCallback || command.GetTexID() == ImTextureID_Invalid)
                    continue;
                auto *texture = reinterpret_cast<SDL_Texture *>(command.GetTexID());
                float w = 0, h = 0;
                SDL_ScaleMode filter;
                if (SDL_GetTextureSize(texture, &w, &h) && w == width && h == height && SDL_GetTextureScaleMode(texture, &filter) &&
                    filter == expectedFilter)
                    return true;
            }
        return false;
    }
    // Obtém o retângulo efetivamente enviado ao renderizador, incluindo centralização e escala.
    ImRect videoBounds(unsigned width, unsigned height)
    {
        const auto *data = ImGui::GetDrawData();
        for (const auto *list : data->CmdLists)
            for (const auto &command : list->CmdBuffer)
            {
                if (command.UserCallback || command.GetTexID() == ImTextureID_Invalid)
                    continue;
                auto *texture = reinterpret_cast<SDL_Texture *>(command.GetTexID());
                float w = 0, h = 0;
                if (!SDL_GetTextureSize(texture, &w, &h) || w != width || h != height)
                    continue;
                ImRect bounds(FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX);
                for (unsigned i = 0; i < command.ElemCount; ++i)
                    bounds.Add(list->VtxBuffer[list->IdxBuffer[command.IdxOffset + i] + command.VtxOffset].pos);
                return bounds;
            }
        throw std::runtime_error("Video rectangle is missing");
    }

    // Confere o tamanho físico do vídeo e o espaço adicional reservado à barra de menus.
    void checkScale(SDL_Window *native, unsigned scale)
    {
        int width = 0, height = 0;
        if (!SDL_GetWindowSizeInPixels(native, &width, &height))
            throw std::runtime_error(SDL_GetError());
        const auto bounds = videoBounds(8, 8);
        const auto density = SDL_GetWindowPixelDensity(native);
        if (width != static_cast<int>(256 * scale) || std::abs(height - (192 * scale + ImGui::GetFrameHeight() * density)) > 1 ||
            std::abs(bounds.GetWidth() * density - 256 * scale) > 1 || std::abs(bounds.GetHeight() * density - 192 * scale) > 1)
            throw std::runtime_error("Display scale mismatch: " + std::to_string(scale) + "X window=" + std::to_string(width) + "x" +
                                     std::to_string(height) + " video=" + std::to_string(bounds.GetWidth()) + "x" +
                                     std::to_string(bounds.GetHeight()) + " menu=" + std::to_string(ImGui::GetFrameHeight()));
    }

    // Usa atalhos e o próprio menu, e simula as transições que o backend dummy não maximiza nativamente.
    void displayOptions(R2SEGA8::Window::Window &window, SDL_Window *native)
    {
        checkScale(native, 3);
        SDL_Event key{};
        key.type = SDL_EVENT_KEY_DOWN;
        key.key.windowID = SDL_GetWindowID(native);
        key.key.mod = SDL_KMOD_CTRL;
        for (unsigned scale = 1; scale <= 5; ++scale)
        {
            key.key.key = SDLK_1 + scale - 1;
            SDL_PushEvent(&key);
            window.processEvents();
            window.render();
            window.render();
            checkScale(native, scale);
        }
        key.key.key = SDLK_1;
        key.key.windowID += 1000;
        SDL_PushEvent(&key);
        window.processEvents();
        checkScale(native, 5);
        key.key.windowID = SDL_GetWindowID(native);
        key.key.repeat = true;
        SDL_PushEvent(&key);
        window.processEvents();
        checkScale(native, 5);
        key.key.repeat = false;

        // Um tamanho normal arbitrário volta ao preset sem limitar o tamanho maximizado.
        SDL_SetWindowSize(native, 900, 500);
        SDL_Event resized{};
        resized.type = SDL_EVENT_WINDOW_RESIZED;
        resized.window.windowID = SDL_GetWindowID(native);
        SDL_PushEvent(&resized);
        window.processEvents();
        window.render();
        window.render();
        checkScale(native, 5);

        const auto *main = ImGui::FindWindowByName("R2SEGA8");
        const auto menuBar = ImHashStr("##MenuBar", 0, main->ID);
        ImGui::ActivateItemByID(ImHashStr("Display", 0, menuBar));
        window.render();
        const auto *menu = ImGui::FindWindowByName("###Menu_00");
        if (!menu || !menu->Active)
            throw std::runtime_error("Display menu did not open");
        ImGui::ActivateItemByID(ImHashStr("2X", 0, menu->ID));
        window.render();
        window.processEvents();
        window.render();
        checkScale(native, 2);

        SDL_Event maximized{};
        maximized.type = SDL_EVENT_WINDOW_MAXIMIZED;
        maximized.window.windowID = SDL_GetWindowID(native);
        SDL_PushEvent(&maximized);
        for (const auto size : {ImVec2(1600, 900), ImVec2(900, 1200)})
        {
            SDL_SetWindowSize(native, static_cast<int>(size.x), static_cast<int>(size.y));
            window.processEvents();
            window.render();
            window.render();
            const auto bounds = videoBounds(8, 8);
            const float availableHeight = size.y - ImGui::GetFrameHeight();
            const float scale = std::floor(std::min(size.x / 256.0f, availableHeight / 192.0f));
            if (std::abs(bounds.GetWidth() - 256 * scale) > 1 || std::abs(bounds.GetHeight() - 192 * scale) > 1 ||
                std::abs(bounds.Min.x - (size.x - bounds.GetWidth()) * 0.5f) > 1 ||
                std::abs(bounds.Min.y - (ImGui::GetFrameHeight() + (availableHeight - bounds.GetHeight()) * 0.5f)) > 1)
                throw std::runtime_error("Maximized video must use the largest centered integer scale");
        }
        maximized.type = SDL_EVENT_WINDOW_RESTORED;
        SDL_PushEvent(&maximized);
        window.processEvents();
        window.render();
        window.render();
        checkScale(native, 2);
        maximized.type = SDL_EVENT_WINDOW_MINIMIZED;
        SDL_PushEvent(&maximized);
        window.processEvents();
        if (!window.isMinimized())
            throw std::runtime_error("Minimization must tell the caller that presentation is suspended");
        maximized.type = SDL_EVENT_WINDOW_RESTORED;
        SDL_PushEvent(&maximized);
        window.processEvents();
        if (window.isMinimized())
            throw std::runtime_error("Restoration must allow presentation synchronization again");
        key.key.key = SDLK_3;
        SDL_PushEvent(&key);
        window.processEvents();
        window.render();
        window.render();
        checkScale(native, 3);
    }
    // Aciona uma opção dos menus reais, mantendo o teste independente das coordenadas do desktop.
    void menuOption(R2SEGA8::Window::Window &window, const char *menuName, const char *option)
    {
        const auto *main = ImGui::FindWindowByName("R2SEGA8");
        const auto menuBar = ImHashStr("##MenuBar", 0, main->ID);
        ImGui::ActivateItemByID(ImHashStr(menuName, 0, menuBar));
        window.render();
        const auto *menu = ImGui::FindWindowByName("###Menu_00");
        if (!menu || !menu->Active)
            throw std::runtime_error(std::string(menuName) + " menu did not open");
        ImGui::ActivateItemByID(ImHashStr(option, 0, menu->ID));
        window.render();
        window.render();
    }

    void submenuOption(R2SEGA8::Window::Window &window, const char *menuName, const char *submenuName, const char *option)
    {
        const auto *main = ImGui::FindWindowByName("R2SEGA8");
        const auto menuBar = ImHashStr("##MenuBar", 0, main->ID);
        ImGui::ActivateItemByID(ImHashStr(menuName, 0, menuBar));
        window.render();
        const auto *menu = ImGui::FindWindowByName("###Menu_00");
        if (!menu || !menu->Active)
            throw std::runtime_error(std::string(menuName) + " menu did not open");
        ImGui::ActivateItemByID(ImHashStr(submenuName, 0, menu->ID));
        window.render();
        const auto *submenu = ImGui::FindWindowByName("###Menu_01");
        if (!submenu || !submenu->Active)
            throw std::runtime_error(std::string(submenuName) + " menu did not open");
        ImGui::ActivateItemByID(ImHashStr(option, 0, submenu->ID));
        window.render();
        window.render();
    }

    void rewindLevelOption(R2SEGA8::Window::Window &window, const char *option)
    {
        submenuOption(window, "Hacks", "Rewind Level", option);
    }

    void fullscreenOptions(R2SEGA8::Window::Window &window, SDL_Window *native)
    {
        SDL_Event shortcut{};
        shortcut.type = SDL_EVENT_KEY_DOWN;
        shortcut.key.windowID = SDL_GetWindowID(native);
        shortcut.key.key = SDLK_F;
        shortcut.key.mod = SDL_KMOD_CTRL;
        SDL_PushEvent(&shortcut);
        window.processEvents();
        window.render();
        window.render();
        if (!(SDL_GetWindowFlags(native) & SDL_WINDOW_FULLSCREEN))
            throw std::runtime_error("Ctrl+F must enter fullscreen");
        const auto bounds = videoBounds(8, 8);
        const auto *viewport = ImGui::GetMainViewport();
        const float fit = std::min(viewport->Size.x / 256.0f, viewport->Size.y / 192.0f);
        const float scale = fit >= 1 ? std::floor(fit) : fit;
        if (std::abs(bounds.GetWidth() - 256 * scale) > 1 || std::abs(bounds.GetHeight() - 192 * scale) > 1)
            throw std::runtime_error("Ctrl+F must preserve the video aspect ratio");
        shortcut.key.repeat = true;
        SDL_PushEvent(&shortcut);
        window.processEvents();
        if (!(SDL_GetWindowFlags(native) & SDL_WINDOW_FULLSCREEN))
            throw std::runtime_error("Repeated Ctrl+F must not toggle fullscreen");
        shortcut.key.repeat = false;
        SDL_PushEvent(&shortcut);
        window.processEvents();
        window.render();
        window.render();
        if (SDL_GetWindowFlags(native) & SDL_WINDOW_FULLSCREEN)
            throw std::runtime_error("Ctrl+F must leave fullscreen");
        checkScale(native, 3);
        menuOption(window, "Display", "Integer Scaling");
        for (const bool stretched : {true, false})
        {
            menuOption(window, "Display", stretched ? "Fullscreen Stretched" : "Fullscreen");
            window.processEvents();
            window.render();
            window.render();
            if (!(SDL_GetWindowFlags(native) & SDL_WINDOW_FULLSCREEN))
                throw std::runtime_error("Display menu must enter fullscreen");
            const auto *main = ImGui::FindWindowByName("R2SEGA8");
            if (!main || (main->Flags & ImGuiWindowFlags_MenuBar))
                throw std::runtime_error("Fullscreen must hide the menu bar");
            const auto bounds = videoBounds(8, 8);
            const auto *viewport = ImGui::GetMainViewport();
            const float scale = std::min(viewport->Size.x / 256.0f, viewport->Size.y / 192.0f);
            const float width = stretched ? viewport->Size.x : 256 * scale;
            const float height = stretched ? viewport->Size.y : 192 * scale;
            if (std::abs(bounds.GetWidth() - width) > 1 || std::abs(bounds.GetHeight() - height) > 1 ||
                std::abs(bounds.Min.x - (viewport->Pos.x + (viewport->Size.x - width) / 2)) > 1 ||
                std::abs(bounds.Min.y - (viewport->Pos.y + (viewport->Size.y - height) / 2)) > 1)
                throw std::runtime_error("Fullscreen video geometry is incorrect");
            SDL_Event key{};
            key.type = SDL_EVENT_KEY_DOWN;
            key.key.windowID = SDL_GetWindowID(native);
            key.key.key = SDLK_ESCAPE;
            SDL_PushEvent(&key);
            window.processEvents();
            window.render();
            window.render();
            if (SDL_GetWindowFlags(native) & SDL_WINDOW_FULLSCREEN)
                throw std::runtime_error("Escape must leave fullscreen");
            checkScale(native, 3);
        }
        menuOption(window, "Display", "Integer Scaling");
    }

    // Menus publicam preferências por callback; a aplicação suspende VSync sem apagar a escolha do usuário.
    void executionOptions(R2SEGA8::Window::Window &window, SDL_Window *native, const R2SEGA8::Common::ExecutionSettings &settings,
                          const unsigned &changes)
    {
        auto *renderer = SDL_GetRenderer(native);
        int vsync = -1;
        const bool initialVSync = settings.vsync;
        if (!renderer || !SDL_GetRenderVSync(renderer, &vsync) || vsync != 0 || !settings.fastForwardEnabled)
            throw std::runtime_error("Window must start without renderer VSync and expose fast-forward availability");
        const unsigned previousChanges = changes;
        menuOption(window, "Display", "VSync");
        if (settings.vsync == initialVSync || !settings.fastForwardEnabled || changes != previousChanges + 1 ||
            !SDL_GetRenderVSync(renderer, &vsync) || vsync != 0)
            throw std::runtime_error("Display VSync must publish the preference through the callback");
        menuOption(window, "Display", "VSync");
        unsigned expectedChanges = previousChanges + 2;
        if (settings.vsync != initialVSync || changes != expectedChanges)
            throw std::runtime_error("Display VSync must toggle back through the callback");
        if (!settings.renderSprites || !settings.renderTiles)
            throw std::runtime_error("Display layers must be enabled by default");
        menuOption(window, "Display", "Render sprites");
        ++expectedChanges;
        if (settings.renderSprites || !settings.renderTiles || changes != expectedChanges)
            throw std::runtime_error("Sprite rendering must toggle independently");
        menuOption(window, "Display", "Render tiles");
        ++expectedChanges;
        if (settings.renderTiles || changes != expectedChanges)
            throw std::runtime_error("Tile rendering must toggle independently");
        menuOption(window, "Display", "Render sprites");
        menuOption(window, "Display", "Render tiles");
        expectedChanges += 2;
        if (!settings.renderSprites || !settings.renderTiles || changes != expectedChanges)
            throw std::runtime_error("Display layers must toggle back independently");
        if (!settings.vsync)
        {
            menuOption(window, "Display", "VSync");
            ++expectedChanges;
        }
        // Drivers sem sincronização vertical podem rejeitar a ativação; a desativação continua obrigatória.
        if (window.setVSync(true) && (!SDL_GetRenderVSync(renderer, &vsync) || vsync != 1))
            throw std::runtime_error("Successful VSync activation must configure the native renderer");
        if (!window.setVSync(false) || !SDL_GetRenderVSync(renderer, &vsync) || vsync != 0 || !settings.vsync)
            throw std::runtime_error("Temporary VSync suppression must preserve the menu preference");
        menuOption(window, "Hacks", "Enable Fast-Forward");
        ++expectedChanges;
        if (settings.fastForwardEnabled || !settings.vsync || changes != expectedChanges)
            throw std::runtime_error("Hacks must disable fast-forward without changing VSync");
        menuOption(window, "Hacks", "Enable Fast-Forward");
        ++expectedChanges;
        if (!initialVSync)
        {
            menuOption(window, "Display", "VSync");
            ++expectedChanges;
        }
        if (!settings.fastForwardEnabled || settings.vsync != initialVSync || changes != expectedChanges)
            throw std::runtime_error("Execution options must toggle back through the callbacks");
        if (settings.rewindEnabled || settings.rewindLevel != R2SEGA8::Common::RewindLevel::Normal)
            throw std::runtime_error("Rewind must start disabled at Normal level");
        menuOption(window, "Hacks", "Enable Rewind");
        ++expectedChanges;
        if (!settings.rewindEnabled || settings.rewindLevel != R2SEGA8::Common::RewindLevel::Normal || changes != expectedChanges)
            throw std::runtime_error("Rewind must be enabled through the menu");
        rewindLevelOption(window, "Precise");
        ++expectedChanges;
        if (settings.rewindLevel != R2SEGA8::Common::RewindLevel::Precise || changes != expectedChanges)
            throw std::runtime_error("Rewind level must be selectable through the submenu");
        rewindLevelOption(window, "Light");
        ++expectedChanges;
        if (settings.rewindLevel != R2SEGA8::Common::RewindLevel::Light || changes != expectedChanges)
            throw std::runtime_error("Light rewind level must be selectable through the submenu");
        rewindLevelOption(window, "Normal");
        ++expectedChanges;
        if (settings.rewindLevel != R2SEGA8::Common::RewindLevel::Normal || changes != expectedChanges)
            throw std::runtime_error("Normal rewind level must be selectable through the submenu");
        menuOption(window, "Hacks", "Enable Rewind");
        ++expectedChanges;
        if (settings.rewindEnabled || changes != expectedChanges)
            throw std::runtime_error("Rewind must be disabled through the menu");
        if (!settings.unlimitedSpritesEnabled)
            throw std::runtime_error("Unlimited sprites must be enabled by default");
        menuOption(window, "Hacks", "Enable Unlimited Sprites");
        ++expectedChanges;
        if (settings.unlimitedSpritesEnabled || !settings.fastForwardEnabled || changes != expectedChanges)
            throw std::runtime_error("Unlimited sprites must toggle independently through the callback");
        menuOption(window, "Hacks", "Enable Unlimited Sprites");
        ++expectedChanges;
        if (!settings.unlimitedSpritesEnabled || changes != expectedChanges)
            throw std::runtime_error("Unlimited sprites must toggle back through the callback");
        if (!settings.unlimitedSpritesEnabled)
            throw std::runtime_error("Unlimited sprites must be enabled by default");
        menuOption(window, "Hacks", "Enable Unlimited Sprites");
        ++expectedChanges;
        if (settings.unlimitedSpritesEnabled || !settings.fastForwardEnabled || changes != expectedChanges)
            throw std::runtime_error("Unlimited sprites must toggle independently through the callback");
        menuOption(window, "Hacks", "Enable Unlimited Sprites");
        ++expectedChanges;
        if (!settings.unlimitedSpritesEnabled || changes != expectedChanges)
            throw std::runtime_error("Unlimited sprites must toggle back through the callback");
        menuOption(window, "Display", "Bilinear Filter");
        ++expectedChanges;
        window.render();
        if (!settings.bilinearFilterEnabled || changes != expectedChanges || !hasVideoTexture(8, 8, SDL_SCALEMODE_LINEAR))
            throw std::runtime_error("Bilinear filtering must update the video texture");
        menuOption(window, "Display", "Bilinear Filter");
        ++expectedChanges;
        window.render();
        if (settings.bilinearFilterEnabled || changes != expectedChanges || !hasVideoTexture(8, 8))
            throw std::runtime_error("Disabling bilinear filtering must restore nearest filtering");
        auto *texture = videoTexture(8, 8);
        if (!texture || settings.pixelArtEnabled)
            throw std::runtime_error("Disabling bilinear filtering must leave Pixel Art off");
        menuOption(window, "Display", "Pixel Art");
        ++expectedChanges;
        SDL_ScaleMode filter = SDL_SCALEMODE_INVALID;
        if (!settings.pixelArtEnabled || settings.bilinearFilterEnabled || changes != expectedChanges ||
            !SDL_GetTextureScaleMode(texture, &filter) || filter != SDL_SCALEMODE_PIXELART)
            throw std::runtime_error("Pixel Art must render using the SDL texture filter");
        menuOption(window, "Display", "Bilinear Filter");
        ++expectedChanges;
        if (settings.pixelArtEnabled || !settings.bilinearFilterEnabled || changes != expectedChanges ||
            !hasVideoTexture(8, 8, SDL_SCALEMODE_LINEAR))
            throw std::runtime_error("Bilinear and Pixel Art must be mutually exclusive");
        menuOption(window, "Display", "Pixel Art");
        ++expectedChanges;
        if (!settings.pixelArtEnabled || settings.bilinearFilterEnabled || changes != expectedChanges ||
            !SDL_GetTextureScaleMode(texture, &filter) || filter != SDL_SCALEMODE_PIXELART)
            throw std::runtime_error("Pixel Art must replace bilinear filtering");
        menuOption(window, "Display", "Pixel Art");
        ++expectedChanges;
        if (settings.pixelArtEnabled || changes != expectedChanges || !hasVideoTexture(8, 8))
            throw std::runtime_error("Disabling Pixel Art must restore nearest filtering");
        if (settings.smoothDithering || settings.enableTransparency)
            throw std::runtime_error("Mode 4 filters must start disabled");
        menuOption(window, "Display", "Smooth Dithering");
        menuOption(window, "Display", "Enable Transparency");
        if (!settings.smoothDithering || !settings.enableTransparency)
            throw std::runtime_error("Mode 4 filters must work together");
        menuOption(window, "Display", "Smooth Dithering");
        if (settings.smoothDithering || !settings.enableTransparency)
            throw std::runtime_error("Disabling dithering must preserve transparency");
        menuOption(window, "Display", "Enable Transparency");
        expectedChanges += 4;
        if (settings.scanlinesEnabled || settings.scanlineLevel != 5)
            throw std::runtime_error("Scanlines must start disabled at 5%");
        menuOption(window, "Display", "Scanlines");
        ++expectedChanges;
        if (!settings.scanlinesEnabled || changes != expectedChanges)
            throw std::runtime_error("Scanlines must be enabled through the menu");
        submenuOption(window, "Display", "Scanline Levels", "25%");
        ++expectedChanges;
        if (settings.scanlineLevel != 25 || changes != expectedChanges)
            throw std::runtime_error("Scanline level must be selectable through the submenu");
        menuOption(window, "Display", "Scanlines");
        ++expectedChanges;
        if (settings.scanlinesEnabled || settings.scanlineLevel != 25 || changes != expectedChanges)
            throw std::runtime_error("Disabling scanlines must preserve the selected level");
    }

    // Exercita Pause/Break e menus reais contra o mesmo estado de pausa usado pela Engine.
    void pauseOptions(R2SEGA8::Window::Window &window, SDL_Window *native, R2SEGA8::Systems::PauseState &pause, const bool &menuPaused,
                      const unsigned &toggles)
    {
        const auto check = [](bool condition, const char *message)
        {
            if (!condition)
                throw std::runtime_error(message);
        };
        SDL_Event key{};
        key.type = SDL_EVENT_KEY_DOWN;
        key.key.windowID = SDL_GetWindowID(native);
        key.key.key = SDLK_PAUSE;
        const auto press = [&]()
        {
            SDL_PushEvent(&key);
            window.processEvents();
        };
        const auto open = [&](const char *name)
        {
            const auto *main = ImGui::FindWindowByName("R2SEGA8");
            const auto bar = ImHashStr("##MenuBar", 0, main->ID);
            ImGui::ActivateItemByID(ImHashStr(name, 0, bar));
            window.render();
            check(menuPaused && pause.paused(), "An open menu must request temporary emulation pause");
        };
        const auto close = [&]()
        {
            ImGui::ClosePopupToLevel(0, true);
            window.render();
            check(!menuPaused, "Closing the menu must release only its own pause request");
        };
        check(!pause.paused() && toggles == 0, "The initial session must not be manually paused");
        press();
        check(pause.paused() && toggles == 1, "Pause/Break must toggle manual pause through the callback");
        key.key.repeat = true;
        press();
        key.key.repeat = false;
        key.key.windowID += 1000;
        press();
        key.key.windowID = SDL_GetWindowID(native);
        key.key.mod = SDL_KMOD_ALT;
        press();
        check(pause.paused() && toggles == 1, "Pause must ignore repeats, foreign windows and modified shortcuts");
        key.key.mod = 0;
        press();
        check(!pause.paused(), "A second Pause/Break press must resume manual execution");
        open("File");
        close();
        check(!pause.paused(), "Closing a menu must resume a session without manual pause");
        press();
        open("Display");
        close();
        check(pause.paused(), "Closing a menu must preserve an existing manual pause");
        open("Hacks");
        press();
        check(pause.paused(), "Removing manual pause while a menu is open must keep the menu pause");
        close();
        check(!pause.paused(), "Closing the last pause source must resume execution");
        open("File");
        press();
        close();
        check(pause.paused(), "Manual pause requested inside a menu must survive closing it");
        press();
        check(!pause.paused(), "Pause/Break must remain available after menu capture");
    }

    // Aciona a linha real do seletor pela sua ID, sem coordenadas de tela ou uma confirmação intermediária.
    void activateROMEntry(R2SEGA8::Window::Window &window, int index)
    {
        const auto *dialog = ImGui::FindWindowByName("Open ROM");
        const ImGuiWindow *files = nullptr;
        if (dialog)
            for (const auto *child : dialog->DC.ChildWindows)
                if (std::string(child->Name).find("/Files_") != std::string::npos)
                    files = child;
        if (!files)
            throw std::runtime_error("ROM file list is missing");
        const auto row = ImHashData(&index, sizeof(index), files->ID);
        ImGui::ActivateItemByID(ImHashStr("##entry", 0, row));
        window.render();
    }

    // Remove somente os arquivos e a pasta que esta suíte criou, sem apagar conteúdo recursivamente.
    void cleanupROMFixtures(const std::filesystem::path &fixture)
    {
        if (fixture.empty())
            return;
        std::error_code ignored;
        for (const auto name : {"01.sg", "02.Sc", "03.SMS", "04.GG", "05.BIN", "06.ZIP", "07##.SG"})
            std::filesystem::remove(fixture.parent_path() / name, ignored);
        std::filesystem::remove(fixture.parent_path(), ignored);
    }
} // namespace

int main()
{
    std::filesystem::path fixture;
    try
    {
        const auto directory = std::filesystem::temp_directory_path() /
                               ("r2sega8-window-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directory(directory);
        fixture = directory / "01.sg";
        for (const auto name : {"01.sg", "02.Sc", "03.SMS", "04.GG", "05.BIN", "06.ZIP", "07##.SG"})
        {
            std::ofstream file(directory / name, std::ios::binary);
            file << "test ROM";
        }
        // Duas sessões verificam o encerramento e a recriação dos recursos SDL3 e ImGui.
        for (int session = 0; session < 2; ++session)
        {
            int loads = 0;
            int exits = 0, attempts = 0, memoryQueries = 0;
            bool rejectLoad = false;
            bool inputAllowed = false, lastKeyAllowed = false;
            int phaserX = -1, phaserY = -1;
            bool phaserTrigger = false;
            R2SEGA8::Systems::Input hostInput;
            unsigned keyEvents = 0;
            bool frameEnabled = false;
            unsigned frameWidth = 8, frameHeight = 8;
            std::array<std::uint8_t, 8 * 8 * 4> pixels{};
            for (std::size_t i = 0; i < pixels.size(); i += 4)
            {
                pixels[i] = 33;
                pixels[i + 1] = 200;
                pixels[i + 2] = 66;
                pixels[i + 3] = 255;
            }
            std::filesystem::path loadedPath;
            unsigned resets = 0, unloads = 0;
            unsigned saves = 0, stateLoads = 0, lastSlot = 0;
            auto loadedType = R2SEGA8::Common::SystemType::Unknown;
            std::vector<std::uint8_t> rom;
            std::array<std::uint8_t, 1024> ram{};
            R2SEGA8::Window::Callbacks callbacks;
            R2SEGA8::Systems::PauseState pause;
            bool menuPaused = false;
            unsigned pauseToggles = 0;
            callbacks.togglePause = [&]()
            {
                ++pauseToggles;
                pause.toggleManual();
            };
            callbacks.menuPause = [&](bool paused)
            {
                menuPaused = paused;
                pause.setMenuPaused(paused);
            };
            double emulatedFPS = 0;
            callbacks.fps = [&]()
            { return emulatedFPS; };
            R2SEGA8::Common::ExecutionSettings executionSettings;
            unsigned executionChanges = 0;
            callbacks.executionSettings = [&]()
            { return executionSettings; };
            callbacks.setExecutionSettings = [&](const R2SEGA8::Common::ExecutionSettings &settings)
            {
                executionSettings = settings;
                ++executionChanges;
            };
            callbacks.consoleProfileAvailable = [&]()
            { return loadedPath.empty() || loadedType == R2SEGA8::Common::SystemType::MasterSystem; };
            callbacks.hasRom = [&]()
            { return !loadedPath.empty(); };
            callbacks.canSaveState = [&]()
            { return !loadedPath.empty(); };
            callbacks.saveState = [&](unsigned slot)
            { ++saves; lastSlot = slot; };
            callbacks.loadState = [&](unsigned slot)
            { ++stateLoads; lastSlot = slot; };
            callbacks.reset = [&]()
            { ++resets; };
            callbacks.unload = [&]()
            {
                ++unloads;
                loadedPath.clear();
                emulatedFPS = 0;
                frameEnabled = false;
                rom.clear();
            };
            // O teste da interface usa dados neutros e não vincula o núcleo de emulação.
            callbacks.inputEvent = [&](const SDL_Event &event, bool enabled)
            {
                hostInput.handleEvent(event, enabled);
                if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP)
                {
                    ++keyEvents;
                    lastKeyAllowed = enabled;
                }
            };
            callbacks.inputAvailability = [&](bool enabled)
            {
                inputAllowed = enabled;
                if (!enabled)
                    hostInput.clear();
            };
            callbacks.lightPhaser = [&](int x, int y, bool trigger)
            { phaserX = x; phaserY = y; phaserTrigger = trigger; };
            callbacks.openRom = [&](R2SEGA8::Core::Cartridge cartridge, auto type, const auto &settings)
            {
                ++attempts;
                if (rejectLoad)
                    throw std::runtime_error("Load rejected by application callback");
                executionSettings = settings;
                loadedPath = cartridge.path();
                if (cartridge.rom().empty())
                    throw std::runtime_error("ROM callback received an empty image");
                emulatedFPS = 59.92;
                loadedType = type;
                rom.assign(8, 0x42);
                ++loads;
                frameEnabled = true;
            };
            callbacks.memory = [&]() -> R2SEGA8::Window::MemoryView
            {
                ++memoryQueries;
                return {{rom.data(), rom.size()}, {ram.data(), ram.size()}};
            };
            callbacks.exit = [&]()
            { ++exits; };
            std::pair<unsigned, unsigned> presentationSize{256, 192};
            callbacks.presentationSize = [&]()
            { return presentationSize; };
            callbacks.frame = [&]() -> R2SEGA8::Window::FrameView
            {
                if (!frameEnabled)
                    return {};
                return {pixels.data(), frameWidth, frameHeight, frameWidth * 4};
            };
            R2SEGA8::Window::Window window(std::move(callbacks), {256, 192});
            window.open();
            if (!window.processEvents())
                throw std::runtime_error("Window closed unexpectedly");
            window.render();
            window.render();
            int nativeCount = 0;
            auto **nativeWindows = SDL_GetWindows(&nativeCount);
            if (!nativeWindows || nativeCount != 1)
                throw std::runtime_error("Missing native test window");
            auto *nativeWindow = nativeWindows[0];
            const auto windowID = SDL_GetWindowID(nativeWindow);
            const std::string idleTitle = SDL_GetWindowTitle(nativeWindow);
            const std::string idleSuffix = " | FPS : 0.00";
            if (idleTitle.size() <= idleSuffix.size() || idleTitle.compare(idleTitle.size() - idleSuffix.size(), idleSuffix.size(), idleSuffix) != 0)
                throw std::runtime_error("The idle title must show zero emulated FPS without a ROM name");
            const auto titlePrefix = idleTitle.substr(0, idleTitle.size() - idleSuffix.size());
            SDL_free(nativeWindows);
            SDL_Event focus{};
            focus.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
            focus.window.windowID = windowID;
            SDL_PushEvent(&focus);
            SDL_Event key{};
            key.type = SDL_EVENT_KEY_DOWN;
            key.key.windowID = windowID;
            key.key.key = SDLK_K;
            SDL_PushEvent(&key);
            window.processEvents();
            if (!inputAllowed || !keyEvents || !lastKeyAllowed)
                throw std::runtime_error("Focused gameplay input was captured by idle navigation");
            focus.type = SDL_EVENT_WINDOW_FOCUS_LOST;
            focus.window.windowID = windowID + 1000;
            SDL_PushEvent(&focus);
            window.processEvents();
            if (!inputAllowed)
                throw std::runtime_error("Foreign window focus event disabled gameplay");
            focus.window.windowID = windowID;
            SDL_PushEvent(&focus);
            key.type = SDL_EVENT_KEY_UP;
            const auto beforeRelease = keyEvents;
            SDL_PushEvent(&key);
            window.processEvents();
            if (inputAllowed || lastKeyAllowed || keyEvents != beforeRelease + 1)
                throw std::runtime_error("Focus loss must disable input while still routing releases");
            focus.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
            SDL_PushEvent(&focus);
            window.processEvents();
            ImGui::GetIO().WantCaptureKeyboard = true;
            SDL_PushEvent(&key);
            window.processEvents();
            if (inputAllowed || lastKeyAllowed)
                throw std::runtime_error("ImGui capture did not block gameplay");
            ImGui::GetIO().WantCaptureKeyboard = false;
            SDL_Event tab{};
            tab.type = SDL_EVENT_KEY_DOWN;
            tab.key.windowID = windowID;
            tab.key.key = SDLK_TAB;
            SDL_PushEvent(&tab);
            window.processEvents();
            window.render();
            window.render();
            if (!hostInput.isFastForwardPressed())
                throw std::runtime_error("Idle ImGui navigation must not consume held TAB fast-forward");
            window.requestOpen(fixture.parent_path());
            SDL_PushEvent(&key);
            window.processEvents();
            if (inputAllowed || lastKeyAllowed || hostInput.isFastForwardPressed())
                throw std::runtime_error("Requested dialog must block input before its first draw");
            window.render();
            if (!ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
                throw std::runtime_error("Open ROM dialog did not open");
            if (inputAllowed)
                throw std::runtime_error("Open ROM dialog must keep gameplay input disabled");
            activateROMEntry(window, 0);
            if (loads != 1 || attempts != 1 || loadedPath != fixture || loadedType != R2SEGA8::Common::SystemType::SG1000 ||
                memoryQueries != 0 || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
                throw std::runtime_error("Clicking a ROM must load once by extension and close the dialog");
            window.render();
            if (!executionSettings.pixelArtEnabled || executionSettings.bilinearFilterEnabled)
                throw std::runtime_error("Pixel Art must be the default display filter");
            // Use the ImGui image path to inspect the video bounds for Light Phaser tests.
            menuOption(window, "Display", "Pixel Art");
            window.render();
            if (executionSettings.pixelArtEnabled || !hasVideoTexture(8, 8))
                throw std::runtime_error("Frame callback did not produce a nearest-filtered presentation texture");
            {
                const auto bounds = videoBounds(8, 8);
                SDL_Event motion{};
                motion.type = SDL_EVENT_MOUSE_MOTION;
                motion.motion.windowID = windowID;
                motion.motion.x = (bounds.Min.x + bounds.Max.x) * 0.5f;
                motion.motion.y = (bounds.Min.y + bounds.Max.y) * 0.5f;
                SDL_PushEvent(&motion);
                SDL_Event click{};
                click.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
                click.button.windowID = windowID;
                click.button.button = SDL_BUTTON_LEFT;
                click.button.x = motion.motion.x;
                click.button.y = motion.motion.y;
                SDL_PushEvent(&click);
                window.processEvents();
                window.render();
                if (!inputAllowed || !phaserTrigger || phaserX < 126 || phaserX > 130 || phaserY < 94 || phaserY > 98)
                    throw std::runtime_error("Light Phaser mouse input was not mapped to the video center: " +
                                             std::to_string(phaserX) + "," + std::to_string(phaserY) +
                                             " trigger=" + std::to_string(phaserTrigger) + " enabled=" + std::to_string(inputAllowed));
                // Clicar na imagem pode fazer o ImGui capturar o teclado nos quadros
                // seguintes, sem impedir que a mira e o gatilho continuem ativos.
                window.processEvents();
                window.render();
                window.processEvents();
                window.render();
                if (!phaserTrigger || phaserX < 126 || phaserX > 130 || phaserY < 94 || phaserY > 98)
                    throw std::runtime_error("Keyboard capture must not interrupt a held Light Phaser trigger");
                click.type = SDL_EVENT_MOUSE_BUTTON_UP;
                SDL_PushEvent(&click);
                window.processEvents();
                window.render();
                focus.type = SDL_EVENT_WINDOW_FOCUS_LOST;
                SDL_PushEvent(&focus);
                window.processEvents();
                if (phaserTrigger || phaserX != -1 || phaserY != -1)
                    throw std::runtime_error("Focus loss must release the Light Phaser");
                focus.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
                SDL_PushEvent(&focus);
                window.processEvents();
            }
            displayOptions(window, nativeWindow);
            fullscreenOptions(window, nativeWindow);
            if (std::string(SDL_GetWindowTitle(nativeWindow)) != titlePrefix + " | FPS : 59.92 | 01.sg")
                throw std::runtime_error("FPS must precede the ROM filename in the native title");
            emulatedFPS = 245.75;
            window.render();
            window.render();
            if (std::string(SDL_GetWindowTitle(nativeWindow)) != titlePrefix + " | FPS : 245.75 | 01.sg")
                throw std::runtime_error("Updated emulated FPS must replace the title value without duplicating the filename");
            executionOptions(window, nativeWindow, executionSettings, executionChanges);
            for (const auto system : {R2SEGA8::Common::SystemType::SG1000, R2SEGA8::Common::SystemType::GameGear})
            {
                loadedType = system;
                const auto *main = ImGui::FindWindowByName("R2SEGA8");
                const auto menuBar = ImHashStr("##MenuBar", 0, main->ID);
                ImGui::ActivateItemByID(ImHashStr("Display", 0, menuBar));
                window.render();
                const auto *menu = ImGui::FindWindowByName("###Menu_00");
                if (!menu || !menu->Active)
                    throw std::runtime_error("Display menu did not open");
                ImGui::ActivateItemByID(ImHashStr("Console Region", 0, menu->ID));
                window.render();
                const auto *submenu = ImGui::FindWindowByName("###Menu_01");
                if (submenu && submenu->Active)
                    throw std::runtime_error("Console profile must be disabled for unsupported systems");
                ImGui::ClosePopupsOverWindow(nullptr, false);
                window.render();
            }
            loadedType = R2SEGA8::Common::SystemType::MasterSystem;
            submenuOption(window, "Display", "Console Region", "PAL");
            if (executionSettings.consoleProfile != R2SEGA8::Common::ConsoleProfile::PAL)
                throw std::runtime_error("Console profile menu must select PAL");
            submenuOption(window, "Display", "Console Region", "NTSC");
            if (executionSettings.consoleProfile != R2SEGA8::Common::ConsoleProfile::NTSC)
                throw std::runtime_error("Console profile menu must select NTSC");
            submenuOption(window, "Display", "Console Region", "Auto");
            if (executionSettings.consoleProfile != R2SEGA8::Common::ConsoleProfile::Auto)
                throw std::runtime_error("Console profile menu must select Auto");
            loadedType = R2SEGA8::Common::SystemType::SG1000;
            pauseOptions(window, nativeWindow, pause, menuPaused, pauseToggles);
            menuOption(window, "Display", "Bilinear Filter");
            frameWidth = 16;
            frameHeight = 4;
            window.render();
            if (!hasVideoTexture(16, 4, SDL_SCALEMODE_LINEAR))
                throw std::runtime_error("Recreated presentation texture must retain bilinear filtering");
            menuOption(window, "Display", "Bilinear Filter");
            window.render();
            if (!hasVideoTexture(16, 4))
                throw std::runtime_error("Disabling bilinear filtering must update the recreated texture");
            menuOption(window, "Hacks", "Enable CPU Overclock");
            window.render();
            if (std::string(SDL_GetWindowTitle(nativeWindow)) != titlePrefix + " | FPS : 245.75 | 01.sg | CPU OVERCLOCK enabled... Games can crash!!")
                throw std::runtime_error("Overclock warning must appear in the window title");
            menuOption(window, "Hacks", "Enable CPU Overclock");
            window.render();
            if (std::string(SDL_GetWindowTitle(nativeWindow)) != titlePrefix + " | FPS : 245.75 | 01.sg")
                throw std::runtime_error("Overclock warning must disappear when disabled");
            menuOption(window, "Display", "Crop 8px from Left");
            window.render();
            window.render();
            int croppedWidth = 0, croppedHeight = 0;
            SDL_GetWindowSizeInPixels(nativeWindow, &croppedWidth, &croppedHeight);
            if (!executionSettings.cropLeftEnabled || croppedWidth != 248 * 3 || !hasVideoTexture(8, 4))
                throw std::runtime_error("Crop must update the texture and window width");
            menuOption(window, "Display", "Fullscreen");
            window.render();
            window.render();
            const auto croppedBounds = videoBounds(8, 4);
            const auto *viewport = ImGui::GetMainViewport();
            const float croppedScale = std::floor(std::min(viewport->Size.x / 248.0f, viewport->Size.y / 192.0f));
            if (std::abs(croppedBounds.GetWidth() - 248 * croppedScale) > 1 ||
                std::abs(croppedBounds.Min.x - (viewport->Pos.x + (viewport->Size.x - croppedBounds.GetWidth()) / 2)) > 1 ||
                std::abs(croppedBounds.Min.y - (viewport->Pos.y + (viewport->Size.y - croppedBounds.GetHeight()) / 2)) > 1)
                throw std::runtime_error("Cropped fullscreen video must preserve its aspect ratio and be centered");
            SDL_Event leaveFullscreen{};
            leaveFullscreen.type = SDL_EVENT_KEY_DOWN;
            leaveFullscreen.key.windowID = windowID;
            leaveFullscreen.key.key = SDLK_ESCAPE;
            SDL_PushEvent(&leaveFullscreen);
            window.processEvents();
            window.render();
            menuOption(window, "Display", "Crop 8px from Left");
            window.render();
            if (executionSettings.cropLeftEnabled || !hasVideoTexture(16, 4))
                throw std::runtime_error("Disabling crop must restore the full texture");
            frameEnabled = false;
            window.render();
            if (hasVideoTexture(16, 4))
                throw std::runtime_error("Empty frame callback displayed a stale video image");
            frameEnabled = true;
            const R2SEGA8::Common::SystemType systems[] = {R2SEGA8::Common::SystemType::MasterSystem, R2SEGA8::Common::SystemType::GameGear};
            for (int index = 1; index <= 2; ++index)
            {
                window.requestOpen(fixture.parent_path());
                window.render();
                activateROMEntry(window, index);
                if (loads != index + 1 || loadedType != systems[index - 1])
                    throw std::runtime_error("The selector must skip .sc and recognize supported extensions case-insensitively");
            }
            const auto previousPath = loadedPath;
            rejectLoad = true;
            window.requestOpen(fixture.parent_path());
            window.render();
            activateROMEntry(window, 0);
            const auto failedAttempts = attempts;
            window.render();
            window.render();
            if (loads != 3 || attempts != failedAttempts || loadedPath != previousPath ||
                !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
                throw std::runtime_error("A rejected click must preserve the active ROM and must not retry every frame");
            rejectLoad = false;
            activateROMEntry(window, 5);
            if (loads != 4 || loadedPath.filename() != "07##.SG" || loadedType != R2SEGA8::Common::SystemType::SG1000)
                throw std::runtime_error("A fresh click must recover from errors and preserve filenames containing ##");
            for (int index : {3, 4})
            {
                window.requestOpen(fixture.parent_path());
                window.render();
                const auto before = attempts;
                activateROMEntry(window, index);
                if (loads != 4 || attempts != before ||
                    !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
                    throw std::runtime_error("BIN or invalid ZIP must preserve the loaded ROM");
            }
            const auto beforeUnsupported = attempts;
            const auto loadedBeforeUnsupported = loadedPath;
            window.requestOpen(fixture.parent_path() / "02.Sc");
            window.render();
            if (attempts != beforeUnsupported || loadedPath != loadedBeforeUnsupported ||
                !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
                throw std::runtime_error("A direct .sc request must be rejected without replacing the active ROM");
            const auto beforeMissing = attempts;
            window.requestOpen(fixture);
            window.requestOpen(fixture.parent_path() / "missing.sg");
            window.render();
            window.render();
            if (loads != 4 || attempts != beforeMissing)
                throw std::runtime_error("Missing file must discard an older scheduled load");
            window.requestOpen(fixture);
            window.render();
            if (loads != 5 || loadedPath != fixture ||
                ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
                throw std::runtime_error("Direct file requests must also load without confirmation");
            SDL_Event stateFocus{};
            stateFocus.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
            stateFocus.window.windowID = windowID;
            SDL_PushEvent(&stateFocus);
            SDL_Event stateKey{};
            stateKey.type = SDL_EVENT_KEY_DOWN;
            stateKey.key.windowID = windowID;
            stateKey.key.key = SDLK_F5;
            SDL_PushEvent(&stateKey);
            stateKey.key.key = SDLK_F6;
            SDL_PushEvent(&stateKey);
            stateKey.key.repeat = true;
            SDL_PushEvent(&stateKey);
            window.processEvents();
            if (saves != 1 || stateLoads != 1 || lastSlot != 1)
                throw std::runtime_error("F5/F6 must use the selected slot and ignore repeats");
            // F12 deve acionar somente a aplicação desta janela, sem repetir ao manter a tecla pressionada.
            SDL_Event resetKey{};
            resetKey.type = SDL_EVENT_KEY_DOWN;
            resetKey.key.windowID = windowID;
            resetKey.key.key = SDLK_F12;
            SDL_PushEvent(&resetKey);
            window.processEvents();
            if (resets != 1)
                throw std::runtime_error("F12 must request reset through the application callback");
            resetKey.key.repeat = true;
            SDL_PushEvent(&resetKey);
            window.processEvents();
            resetKey.key.repeat = false;
            resetKey.key.windowID = windowID + 1000;
            SDL_PushEvent(&resetKey);
            window.processEvents();
            const auto *mainMenu = ImGui::FindWindowByName("R2SEGA8");
            const auto menuBarID = ImHashStr("##MenuBar", 0, mainMenu->ID);
            ImGui::ActivateItemByID(ImHashStr("File", 0, menuBarID));
            window.render();
            const auto *fileMenu = ImGui::FindWindowByName("###Menu_00");
            if (!fileMenu || !fileMenu->Active)
                throw std::runtime_error("File menu did not open");
            ImGui::ActivateItemByID(ImHashStr("Unload", 0, fileMenu->ID));
            window.render();
            if (unloads != 1 || !loadedPath.empty() || std::string(SDL_GetWindowTitle(nativeWindow)) != idleTitle ||
                hasVideoTexture(8, 8))
                throw std::runtime_error("Unload must notify the application, clear the video and restore the title");
            resetKey.key.windowID = windowID;
            SDL_PushEvent(&resetKey);
            window.processEvents();
            if (resets != 1)
                throw std::runtime_error("F12 must ignore repeats, foreign windows and an unloaded session");
            const auto beforePause = pauseToggles;
            resetKey.key.key = SDLK_PAUSE;
            SDL_PushEvent(&resetKey);
            window.processEvents();
            if (pauseToggles != beforePause)
                throw std::runtime_error("Pause/Break must ignore an unloaded session");
            presentationSize = {160, 144};
            window.render();
            int resizedWidth = 0, resizedHeight = 0;
            SDL_GetWindowSizeInPixels(nativeWindow, &resizedWidth, &resizedHeight);
            if (resizedWidth != 160 * 3 || std::abs(resizedHeight - (144 * 3 + ImGui::GetFrameHeight() * SDL_GetWindowPixelDensity(nativeWindow))) > 1)
                throw std::runtime_error("Game Gear presentation must resize to 160x144 at the selected scale");
            presentationSize = {256, 192};
            window.render();
            SDL_GetWindowSizeInPixels(nativeWindow, &resizedWidth, &resizedHeight);
            if (resizedWidth != 256 * 3)
                throw std::runtime_error("Switching back must restore the console presentation width");
            SDL_Event quit{};
            quit.type = SDL_EVENT_QUIT;
            if (!SDL_PushEvent(&quit) || !SDL_PushEvent(&quit) || window.processEvents() || exits != 1)
                throw std::runtime_error("Quit event was ignored");
        }
        cleanupROMFixtures(fixture);
        std::cout << "Window, display, direct ROM selection, extensions, file errors, input and shutdown passed.\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::error_code ignored;
        cleanupROMFixtures(fixture);
        std::cerr << error.what() << '\n';
        return 1;
    }
}