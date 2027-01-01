#pragma once

#include <imgui_internal.h>
#include <stdexcept>
#include <string>

namespace R2SEGA8::Tests
{
    template <class Frame>
    ImGuiWindow *openOption(const char *label, Frame frame)
    {
        auto *main = ImGui::FindWindowByName("R2SEGA8");
        if (!main)
            throw std::runtime_error("Missing main window");
        ImGui::ActivateItemByID(ImHashStr("Options", 0, ImHashStr("##MenuBar", 0, main->ID)));
        frame();
        auto *options = ImGui::FindWindowByName("###Menu_00");
        if (!options || !options->Active)
            throw std::runtime_error("Options menu did not open");
        ImGui::ActivateItemByID(options->GetID(label));
        frame();
        auto *menu = ImGui::FindWindowByName("###Menu_01");
        if (!menu || !menu->Active)
            throw std::runtime_error(std::string(label) + " menu did not open");
        return menu;
    }
}