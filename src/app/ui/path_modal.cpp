#include "ui/path_modal.h"

#include <imgui.h>

namespace rerevved::tools
{

void OpenPathModal(PathModalState& state, PathModalKind kind)
{
    state.kind = kind;
    state.diagnostic.clear();
    state.requested      = true;
    state.closeRequested = false;
}

PathModalAction DrawPathModal(PathModalState& state)
{
    constexpr auto title = "Enter path###TexturePathModal";
    if (state.requested)
    {
        ImGui::OpenPopup(title);
        state.requested = false;
    }
    ImGui::SetNextWindowSize(ImVec2(560, 0), ImGuiCond_FirstUseEver);
    if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        return PathModalAction::None;
    }
    if (state.closeRequested)
    {
        state.closeRequested = false;
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return PathModalAction::None;
    }
    const bool archive = state.kind == PathModalKind::ArchiveFile;
    ImGui::TextWrapped("%s", archive ? "Enter the path of an FPK archive. It is only read." : "Choose an existing output parent. The pack ID names a new child directory.");
    ImGui::SetNextItemWidth(-1);
    const bool enter = ImGui::InputText(archive ? "Archive path" : "Output parent path", state.path.data(), state.path.size(), ImGuiInputTextFlags_EnterReturnsTrue);
    if (!state.diagnostic.empty())
    {
        ImGui::TextWrapped("%s", state.diagnostic.c_str());
    }
    PathModalAction action = PathModalAction::None;
    if (ImGui::Button(archive ? "Open Archive" : "Use Output Parent") || enter)
    {
        if (state.path[0] == '\0')
        {
            state.diagnostic = "Enter a path before submitting.";
        }
        else
        {
            action = PathModalAction::Submit;
        }
    }
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
    {
        action = PathModalAction::Cancel;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    return action;
}

void ClosePathModal(PathModalState& state)
{
    state.closeRequested = true;
}

} // namespace rerevved::tools
