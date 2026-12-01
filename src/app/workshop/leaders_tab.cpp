#include "workshop/leaders_tab.h"

#include "ui/native_dialog.h"
#include "ui/ui_widgets.h"

#include <GLFW/glfw3.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <format>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace rerevved::tools
{
namespace
{

constexpr float kListWidth = 280.0F;

struct TabText
{
    const char*    heading;
    const char*    emptyId;
    const char*    emptyTitle;
    const char*    emptyBody;
    const char*    noManifests;
    const char*    filterHint;
    const wchar_t* dialogTitle;
};

constexpr TabText kLeaderText{
    "Leaders",
    "leaders-empty",
    "No Leader Archive Open",
    "Choose the game's leader archive to list its leaders with their models, clips and textures. The archive is only read.",
    "This archive holds no asset manifests, so it lists no leaders.",
    "Filter leaders",
    L"Choose a Leader Archive",
};
constexpr TabText kUnitText{
    "Units",
    "units-empty",
    "No Unit Archive Open",
    "Choose the game's unit archive to list its units and their attachments with their models, clips and textures. The archive is only read.",
    "This archive holds no asset manifests, so it lists no units.",
    "Filter units",
    L"Choose a Unit Archive",
};

const TabText& textOf(const LeadersTabState& state)
{
    return state.kind == AssetTabKind::Units ? kUnitText : kLeaderText;
}

char foldAscii(char ch)
{
    return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch;
}

std::string upperAscii(std::string text)
{
    for (char& ch : text)
    {
        ch = ch >= 'a' && ch <= 'z' ? static_cast<char>(ch - 'a' + 'A') : ch;
    }
    return text;
}

const AttachmentSet* wornSet(const LeadersTabState& state)
{
    const auto set = std::ranges::find(state.sets, state.worn, &AttachmentSet::name);
    return state.worn.empty() || set == state.sets.end() ? nullptr : &*set;
}

std::size_t missingFiles(const LeaderRecord& record)
{
    const auto absent = [](const LeaderFile& file)
    {
        return !file.inArchive;
    };
    return static_cast<std::size_t>(std::ranges::count_if(record.models, absent) + std::ranges::count_if(record.textures, absent) + std::ranges::count_if(record.clips, absent, &LeaderClip::source));
}

// Draws text clipped to a rectangle, so a file name never acts as an ImGui ID.
void clippedText(ImVec2 at, ImVec2 maximum, ImU32 color, const std::string& text)
{
    auto* drawList = ImGui::GetWindowDrawList();
    drawList->PushClipRect(at, maximum, true);
    drawList->AddText(at, color, text.c_str());
    drawList->PopClipRect();
}

constexpr ImGuiTableFlags kTableFlags  = ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp;
constexpr float           kStatusWidth = 110.0F;

void cell(std::string_view text, ImU32 color)
{
    ImGui::TableNextColumn();
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
    ImGui::PopStyleColor();
}

void statusCell(const LeaderFile& file)
{
    cell(file.inArchive ? "In archive" : "Missing", file.inArchive ? ui::color::Muted : ui::color::Warning);
}

void drawFiles(const char* id, std::span<const LeaderFile> files)
{
    if (files.empty())
    {
        ui::Muted("None.");
        return;
    }
    if (ImGui::BeginTable(id, 2, kTableFlags))
    {
        ImGui::TableSetupColumn("File", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, kStatusWidth);
        for (const auto& file : files)
        {
            ImGui::TableNextRow();
            cell(file.file, ui::color::Text);
            statusCell(file);
        }
        ImGui::EndTable();
    }
}

constexpr std::array<float, 3>       kSpeeds{ 0.25F, 0.5F, 1.0F };
constexpr std::array<const char*, 3> kSpeedLabels{ "0.25x", "0.5x", "1x" };
constexpr std::array<const char*, 4> kShowLabels{ "Textured", "Outline", "Bones", "Both" };
constexpr float                      kSurfaceSharpness = 2.0F;

struct TeamColour
{
    const char*          name;
    std::array<float, 3> colour;
};

constexpr std::array<TeamColour, 6> kTeamColours{ {
    { "Blue", { 0.20F, 0.36F, 0.86F } },
    { "Red", { 0.82F, 0.16F, 0.16F } },
    { "Green", { 0.18F, 0.62F, 0.26F } },
    { "Yellow", { 0.92F, 0.78F, 0.16F } },
    { "Purple", { 0.56F, 0.26F, 0.72F } },
    { "White", { 0.94F, 0.94F, 0.94F } },
} };
// GL_CLAMP_TO_EDGE, which the OpenGL 1.1 header does not name.
constexpr GLint kClampToEdge = 0x812F;
constexpr ImU32 kMeshLine    = IM_COL32(139, 164, 210, 110);

void centredText(ImDrawList* drawList, ImVec2 minimum, ImVec2 maximum, ImU32 color, const std::string& text)
{
    const float wrap = std::max(120.0F, maximum.x - minimum.x - 48.0F);
    const auto  size = ImGui::CalcTextSize(text.c_str(), nullptr, false, wrap);
    drawList->AddText(nullptr, 0.0F, ImVec2((minimum.x + maximum.x - size.x) * 0.5F, (minimum.y + maximum.y - size.y) * 0.5F), color, text.c_str(), nullptr, wrap);
}

void refreshSurface(LeadersTabState& state, ImVec2 size)
{
    const auto&        viewer = state.viewer;
    const auto         width  = static_cast<std::uint32_t>(std::max(1.0F, size.x * kSurfaceSharpness));
    const auto         height = static_cast<std::uint32_t>(std::max(1.0F, size.y * kSurfaceSharpness));
    std::vector<float> key{ viewer.camera.yaw, viewer.camera.pitch, viewer.camera.target[0], viewer.camera.target[1], viewer.camera.target[2], viewer.camera.scale, viewer.time, static_cast<float>(viewer.clipIndex), static_cast<float>(width), static_cast<float>(height), static_cast<float>(state.teamColour) };
    auto               source = SurfaceSource(state);
    if (state.surfaceTexture != 0 && key == state.surfaceKey && source == state.surfaceSource)
    {
        return;
    }
    state.surfaceKey    = std::move(key);
    state.surfaceSource = std::move(source);
    ResetRasterTarget(state.surface, width, height, { ui::color::Sunken & 0xFFU, (ui::color::Sunken >> 8U) & 0xFFU, (ui::color::Sunken >> 16U) & 0xFFU, 255 });
    const bool      unit = state.kind == AssetTabKind::Units;
    const ModelLook look{ unit ? RasterAlpha::Tint : RasterAlpha::Cover, kTeamColours[static_cast<std::size_t>(std::clamp(state.teamColour, 0, static_cast<int>(kTeamColours.size()) - 1))].colour };
    RenderLeaderViewer(viewer, state.surface, kSurfaceSharpness, look);
    if (state.surfaceTexture == 0)
    {
        glGenTextures(1, &state.surfaceTexture);
    }
    glBindTexture(GL_TEXTURE_2D, state.surfaceTexture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, kClampToEdge);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, kClampToEdge);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0, GL_RGBA, GL_UNSIGNED_BYTE, state.surface.rgba.data());
}

void drawSkeletonView(LeadersTabState& state, const LeaderRecord& record, float height)
{
    auto&        viewer  = state.viewer;
    const int    show    = state.show;
    const auto   minimum = ImGui::GetCursorScreenPos();
    const ImVec2 size(std::max(120.0F, ImGui::GetContentRegionAvail().x), height);
    const ImVec2 maximum(minimum.x + size.x, minimum.y + size.y);
    ImGui::InvisibleButton("##leader-view", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const auto& io = ImGui::GetIO();
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0F))
    {
        OrbitCameraBy(viewer.camera, io.MouseDelta.x, io.MouseDelta.y);
    }
    else if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0F))
    {
        PanCameraBy(viewer.camera, io.MouseDelta.x, io.MouseDelta.y);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
        if (io.MouseWheel != 0.0F)
        {
            ZoomCameraBy(viewer.camera, io.MouseWheel);
        }
    }

    auto* drawList = ImGui::GetWindowDrawList();
    drawList->AddRectFilled(minimum, maximum, ui::color::Sunken, 6.0F);
    drawList->AddRect(minimum, maximum, ui::color::Border, 6.0F);
    drawList->PushClipRect(minimum, maximum, true);
    if (!viewer.skeleton || !viewer.poseError.empty())
    {
        centredText(drawList, minimum, maximum, ui::color::Warning, viewer.skeleton ? viewer.poseError : viewer.modelError);
        drawList->PopClipRect();
        return;
    }

    const auto joints = LeaderJointPositions(viewer);
    if (std::exchange(viewer.fitPending, false))
    {
        FitCamera(viewer.camera, LeaderFitPoints(viewer, joints), std::min(size.x, size.y) * 0.5F - 28.0F);
    }
    const std::array<float, 2> center{ (minimum.x + maximum.x) * 0.5F, (minimum.y + maximum.y) * 0.5F };
    std::vector<ImVec2>        points;
    for (const auto& joint : joints)
    {
        const auto point = ProjectPoint(viewer.camera, joint, center);
        points.emplace_back(point[0], point[1]);
    }
    const bool hasMesh   = !viewer.meshPoints.empty();
    const bool showMesh  = (show == 1 || show == 3) && hasMesh;
    const bool showBones = show == 2 || show == 3 || !hasMesh;
    if (show == 0 && hasMesh)
    {
        refreshSurface(state, size);
        drawList->AddImageRounded(static_cast<ImTextureID>(state.surfaceTexture), minimum, maximum, ImVec2(0.0F, 0.0F), ImVec2(1.0F, 1.0F), IM_COL32_WHITE, 6.0F);
        drawList->AddRect(minimum, maximum, ui::color::Border, 6.0F);
    }
    if (showMesh)
    {
        std::vector<ImVec2> corners;
        corners.reserve(viewer.meshPoints.size());
        for (const auto& vertex : viewer.meshPoints)
        {
            const auto point = ProjectPoint(viewer.camera, vertex, center);
            corners.emplace_back(point[0], point[1]);
        }
        for (const auto& edge : viewer.meshEdges)
        {
            const auto& from = corners[edge[0]];
            const auto& to   = corners[edge[1]];
            if (std::max(from.x, to.x) < minimum.x || std::min(from.x, to.x) > maximum.x || std::max(from.y, to.y) < minimum.y || std::min(from.y, to.y) > maximum.y)
            {
                continue;
            }
            drawList->AddLine(from, to, kMeshLine, 1.0F);
        }
    }
    const auto& bones  = viewer.skeleton->bones;
    const auto  driven = [&](std::size_t index)
    {
        return !viewer.clip || (index < viewer.pose.tracked.size() && viewer.pose.tracked[index] != 0);
    };
    for (std::size_t index = 0; showBones && index < bones.size() && index < points.size(); ++index)
    {
        const auto parent = bones[index].parentIndex;
        if (parent >= 0 && static_cast<std::size_t>(parent) < points.size())
        {
            drawList->AddLine(points[static_cast<std::size_t>(parent)], points[index], driven(index) ? ui::color::Accent : ui::color::Faint, 1.5F);
        }
    }
    for (std::size_t index = 0; showBones && index < points.size(); ++index)
    {
        drawList->AddCircleFilled(points[index], 2.0F, driven(index) ? ui::color::Text : ui::color::Muted, 8);
    }

    const bool        hasClip  = viewer.clipIndex < record.clips.size();
    const char* const boneWord = bones.size() == 1 ? "bone" : "bones";
    const std::string caption  = hasClip ? record.clips[viewer.clipIndex].name : std::string("Stored pose");
    drawList->AddText(ImVec2(minimum.x + 12.0F, minimum.y + 10.0F), ui::color::Text, caption.c_str());
    drawList->AddText(ImVec2(minimum.x + 12.0F, minimum.y + 10.0F + ImGui::GetFontSize() + 2.0F), ui::color::Muted, (viewer.meshes.empty() ? std::format("{} {}, no mesh", bones.size(), boneWord) : std::format("{} {}, {} triangles", bones.size(), boneWord, viewer.triangleCount)).c_str());
    const auto& surfaceError = show == 0 ? viewer.textureError : viewer.clipError;
    if (!viewer.clipError.empty() || !viewer.meshError.empty() || !viewer.wornError.empty() || !surfaceError.empty())
    {
        centredText(drawList, ImVec2(minimum.x, maximum.y - 64.0F), maximum, ui::color::Warning, !viewer.clipError.empty() ? viewer.clipError : (!viewer.meshError.empty() ? viewer.meshError : (!viewer.wornError.empty() ? viewer.wornError : surfaceError)));
    }
    else
    {
        drawList->AddText(ImVec2(minimum.x + 12.0F, maximum.y - ImGui::GetFontSize() - 10.0F), ui::color::Faint, "Drag to turn. Right drag to move. Wheel to zoom.");
    }
    drawList->PopClipRect();
}

void drawPlayback(LeadersTabState& state)
{
    auto&       viewer   = state.viewer;
    const float duration = LeaderClipDuration(viewer);
    const bool  playable = viewer.clip.has_value() && duration > 0.0F;
    if (ui::SecondaryButton(nullptr, viewer.playing ? "Pause##leader-play" : "Play##leader-play", playable, "Pick a clip to play.", 92.0F))
    {
        viewer.playing = !viewer.playing;
    }
    ImGui::SameLine();
    const float trailing = 640.0F;
    ImGui::SetNextItemWidth(std::max(120.0F, ImGui::GetContentRegionAvail().x - trailing));
    ImGui::BeginDisabled(!playable);
    float time = viewer.time;
    ImGui::AlignTextToFramePadding();
    if (ImGui::SliderFloat("##leader-time", &time, 0.0F, std::max(duration, 0.001F), "%.2f s", ImGuiSliderFlags_AlwaysClamp))
    {
        // A scrub stops playback. The end of the clip is the same pose as its start, so stop just short of it.
        viewer.playing = false;
        SetLeaderViewerTime(viewer, std::min(time, std::nextafter(duration, 0.0F)));
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ui::Muted(std::format("of {:.2f} s", duration));
    ImGui::SameLine();
    ui::Segmented("leader-speed", kSpeedLabels, state.speed);
    ImGui::SameLine();
    ui::Segmented("leader-show", kShowLabels, state.show);
    ImGui::SameLine();
    if (ui::GhostButton(nullptr, "Fit View##leader-fit", viewer.skeleton.has_value()))
    {
        viewer.camera     = {};
        viewer.fitPending = true;
    }
    const bool swatches = state.show == 0;
    if (state.kind != AssetTabKind::Units || viewer.meshPoints.empty() || (!swatches && state.sets.empty()))
    {
        return;
    }
    if (!state.sets.empty())
    {
        ImGui::AlignTextToFramePadding();
        ui::Muted("Wears");
        ImGui::SameLine(0.0F, 12.0F);
        if (ui::SecondaryButton(nullptr, std::format("{}##unit-wears", WornSetLabel(state)).c_str(), true, {}, 120.0F))
        {
            ImGui::OpenPopup("##unit-wears-menu");
        }
        const ImVec2 under(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + 2.0F);
        const auto*  viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(under);
        ImGui::SetNextWindowSizeConstraints(ImVec2(ImGui::GetItemRectSize().x, 0.0F), ImVec2(FLT_MAX, std::max(120.0F, viewport->Pos.y + viewport->Size.y - under.y - 12.0F)));
        if (ImGui::BeginPopup("##unit-wears-menu"))
        {
            if (ImGui::Selectable("Nothing", wornSet(state) == nullptr) && !state.worn.empty())
            {
                state.worn.clear();
                WearAttachments(viewer, nullptr);
            }
            for (const auto& set : state.sets)
            {
                if (ImGui::Selectable(upperAscii(set.name).c_str(), state.worn == set.name) && state.worn != set.name)
                {
                    state.worn = set.name;
                    WearAttachments(viewer, &set);
                }
            }
            ImGui::EndPopup();
        }
        if (!swatches)
        {
            return;
        }
        ImGui::SameLine(0.0F, 24.0F);
    }
    ImGui::AlignTextToFramePadding();
    ui::Muted("Team colour");
    auto*       drawList = ImGui::GetWindowDrawList();
    const float side     = ImGui::GetFrameHeight();
    for (std::size_t index = 0; index < kTeamColours.size(); ++index)
    {
        ImGui::SameLine(0.0F, index == 0 ? 12.0F : 6.0F);
        const auto minimum = ImGui::GetCursorScreenPos();
        const auto maximum = ImVec2(minimum.x + side, minimum.y + side);
        if (ImGui::InvisibleButton(std::format("##team-{}", kTeamColours[index].name).c_str(), ImVec2(side, side)))
        {
            state.teamColour = static_cast<int>(index);
        }
        const auto& colour = kTeamColours[index].colour;
        drawList->AddRectFilled(minimum, maximum, ImGui::ColorConvertFloat4ToU32(ImVec4(colour[0], colour[1], colour[2], 1.0F)), 4.0F);
        const bool chosen = state.teamColour == static_cast<int>(index);
        drawList->AddRect(minimum, maximum, chosen ? ui::color::Text : (ImGui::IsItemHovered() ? ui::color::Muted : ui::color::Border), 4.0F, 0, chosen ? 2.0F : 1.0F);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("%s", kTeamColours[index].name);
        }
    }
}

void drawClips(LeadersTabState& state, const LeaderRecord& record)
{
    const std::span<const LeaderClip> clips = record.clips;
    if (clips.empty())
    {
        ui::Muted("None.");
        return;
    }
    if (ImGui::BeginTable("##clips", 4, kTableFlags))
    {
        ImGui::TableSetupColumn("Clip", ImGuiTableColumnFlags_WidthStretch, 0.8F);
        ImGui::TableSetupColumn("Layer", ImGuiTableColumnFlags_WidthFixed, 60.0F);
        ImGui::TableSetupColumn("File", ImGuiTableColumnFlags_WidthStretch, 1.4F);
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, kStatusWidth);
        ImGui::TableHeadersRow();
        for (std::size_t index = 0; index < clips.size(); ++index)
        {
            const auto& clip = clips[index];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const bool selected = state.viewer.clipIndex == index;
            if (ImGui::Selectable(std::format("##clip-{}", index).c_str(), selected, ImGuiSelectableFlags_SpanAllColumns))
            {
                ShowLeaderClip(state.viewer, record, selected ? kNoLeaderClip : index);
            }
            ImGui::SameLine(0.0F, 0.0F);
            ImGui::TextUnformatted(clip.name.data(), clip.name.data() + clip.name.size());
            cell(clip.layer, ui::color::Muted);
            cell(clip.source.file, ui::color::Muted);
            statusCell(clip.source);
        }
        ImGui::EndTable();
    }
}

void drawLeader(LeadersTabState& state, const LeaderRecord& record)
{
    ui::Title(LeaderLabel(record));
    ui::Caption(record.manifest);
    ui::VerticalSpace(6.0F);
    if (!record.error.empty())
    {
        ui::TonedText(ui::Tone::Error, record.error);
        return;
    }
    ui::Chip(ui::Tone::Neutral, std::format("{} {}", record.models.size(), record.models.size() == 1 ? "model" : "models"), {}, ui::icon::Box);
    ImGui::SameLine();
    ui::Chip(ui::Tone::Neutral, std::format("{} {}", record.clips.size(), record.clips.size() == 1 ? "clip" : "clips"), {}, ui::icon::Activity);
    ImGui::SameLine();
    ui::Chip(ui::Tone::Neutral, std::format("{} {}", record.textures.size(), record.textures.size() == 1 ? "texture" : "textures"), {}, ui::icon::Image);
    if (const auto missing = missingFiles(record); missing != 0)
    {
        ImGui::SameLine();
        ui::Chip(ui::Tone::Warn, std::format("{} missing", missing), "The manifest names files that the archive does not hold.", ui::icon::Alert);
    }
    ui::VerticalSpace(10.0F);

    if (state.viewer.archive != state.archive || state.viewer.manifest != record.manifest)
    {
        ShowLeader(state.viewer, state.archive, record);
        state.sets = state.kind == AssetTabKind::Units && state.library ? ListAttachmentSets(state.viewer, *state.library) : std::vector<AttachmentSet>();
        if (const auto* set = wornSet(state))
        {
            WearAttachments(state.viewer, set);
        }
    }
    AdvanceLeaderViewer(state.viewer, ImGui::GetIO().DeltaTime * kSpeeds[static_cast<std::size_t>(std::clamp(state.speed, 0, 2))]);
    drawSkeletonView(state, record, std::clamp(ImGui::GetContentRegionAvail().y * 0.55F, 240.0F, 520.0F));
    ui::VerticalSpace(6.0F);
    drawPlayback(state);
    ui::VerticalSpace(10.0F);

    ui::SectionHeading("Clips");
    drawClips(state, record);
    ui::VerticalSpace(10.0F);

    ui::SectionHeading("Model");
    drawFiles("##models", record.models);
    ui::VerticalSpace(10.0F);

    ui::SectionHeading("Textures");
    drawFiles("##textures", record.textures);
}

} // namespace

LeadersTabState MakeUnitsTabState()
{
    LeadersTabState state;
    state.kind = AssetTabKind::Units;
    return state;
}

void OpenLeaderArchive(LeadersTabState& state, const std::filesystem::path& archive)
{
    state.archive  = archive;
    state.selected = 0;
    state.error.clear();
    state.library.reset();
    state.viewer = {};
    state.filter = {};
    state.visible.clear();
    state.visibleFilter.clear();
    ++state.opened;
    auto library = ReadLeaderLibrary(archive);
    if (!library)
    {
        state.error = library.error();
    }
    else if (library->leaders.empty())
    {
        state.error = textOf(state).noManifests;
    }
    else
    {
        state.library = std::move(*library);
        state.visible = ListLeadersMatching(*state.library, {});
    }
}

std::vector<std::size_t> ListLeadersMatching(const LeaderLibrary& library, std::string_view filter)
{
    std::vector<std::size_t> matching;
    for (std::size_t index = 0; index < library.leaders.size(); ++index)
    {
        if (MatchesAssetFilter(LeaderLabel(library.leaders[index]), filter))
        {
            matching.push_back(index);
        }
    }
    return matching;
}

std::string SurfaceSource(const LeadersTabState& state)
{
    return std::format("{}|{}|{}|{}", PathToUtf8(state.viewer.archive), state.viewer.manifest, state.worn, state.opened);
}

std::string WornSetLabel(const LeadersTabState& state)
{
    const auto* set = wornSet(state);
    return set == nullptr ? std::string("Nothing") : upperAscii(set->name);
}

bool IsLeaderArchivePath(const std::filesystem::path& path)
{
    auto extension = PathToUtf8(path.extension());
    std::ranges::transform(extension, extension.begin(), foldAscii);
    return extension == ".fpk";
}

void ChooseLeaderArchive(LeadersTabState& state)
{
    static constexpr FileDialogFilter filters[] = {
        { L"FPK archives", L"*.fpk" },
        { L"All files", L"*.*" },
    };
    UseArchiveDialogResult(state, OpenFileDialog(textOf(state).dialogTitle, filters));
}

void UseArchiveDialogResult(LeadersTabState& state, const NativeDialogResult& chosen)
{
    if (!chosen)
    {
        if (chosen.error() == NativeDialogError::Unsupported)
        {
            OpenPathModal(state.pathModal, PathModalKind::ArchiveFile);
        }
    }
    else if (*chosen)
    {
        OpenLeaderArchive(state, **chosen);
    }
}

std::string LeaderLabel(const LeaderRecord& record)
{
    const auto dot = record.manifest.rfind('.');
    return dot == std::string::npos ? record.manifest : record.manifest.substr(0, dot);
}

void DrawLeadersTab(LeadersTabState& state)
{
    const auto& text = textOf(state);
    if (std::exchange(state.requestChoose, false))
    {
        ChooseLeaderArchive(state);
    }
    if (DrawPathModal(state.pathModal) == PathModalAction::Submit)
    {
        OpenLeaderArchive(state, PathFromUtf8(state.pathModal.path.data()));
        ClosePathModal(state.pathModal);
    }
    if (!state.library)
    {
        const bool  failed = !state.error.empty();
        const auto  title  = failed ? PathToUtf8(state.archive.filename()) + " could not be listed" : std::string(text.emptyTitle);
        const auto  body   = failed ? state.error : std::string(text.emptyBody);
        const float height = std::max(200.0F, ImGui::GetContentRegionAvail().y);
        if (ui::EmptyState(text.emptyId, failed ? ui::icon::XCircle : ui::icon::Archive, title, body, ui::icon::FolderOpen, "Choose Archive", height))
        {
            state.requestChoose = true;
        }
        return;
    }

    const auto& leaders = state.library->leaders;
    state.selected      = std::min(state.selected, leaders.size() - 1);
    ImGui::BeginChild("leader-list", ImVec2(kListWidth, 0.0F), ImGuiChildFlags_NavFlattened);
    ui::SectionHeading(text.heading);
    ui::Caption(std::format("{} in {}", leaders.size(), PathToUtf8(state.archive.filename())));
    ui::VerticalSpace(4.0F);
    ImGui::SetNextItemWidth(-12.0F);
    ImGui::InputTextWithHint("##asset-filter", text.filterHint, state.filter.data(), state.filter.size());
    ui::VerticalSpace(4.0F);
    const std::string_view filter(state.filter.data());
    if (state.visibleFilter != filter)
    {
        state.visible       = ListLeadersMatching(*state.library, filter);
        state.visibleFilter = filter;
    }
    ImGui::BeginChild("leader-rows", ImVec2(0.0F, 0.0F), ImGuiChildFlags_NavFlattened);
    const float      row = ImGui::GetFrameHeight();
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(state.visible.size()), ImGui::GetFrameHeightWithSpacing());
    while (clipper.Step())
    {
        for (int at = clipper.DisplayStart; at < clipper.DisplayEnd; ++at)
        {
            const auto index = state.visible[static_cast<std::size_t>(at)];
            ImGui::PushID(static_cast<int>(index));
            const auto corner = ImGui::GetCursorScreenPos();
            if (ImGui::Selectable(("##row-" + LeaderLabel(leaders[index])).c_str(), state.selected == index, ImGuiSelectableFlags_None, ImVec2(0.0F, row)))
            {
                state.selected = index;
            }
            const auto maximum = ImGui::GetItemRectMax();
            const bool broken  = !leaders[index].error.empty() || missingFiles(leaders[index]) != 0;
            clippedText(ImVec2(corner.x + 8.0F, corner.y + (row - ImGui::GetFontSize()) * 0.5F), maximum, broken ? ui::color::Warning : ui::color::Text, LeaderLabel(leaders[index]));
            ImGui::PopID();
        }
    }
    if (state.visible.empty())
    {
        ui::Muted("No name holds that text.");
    }
    ImGui::EndChild();
    ImGui::EndChild();
    ImGui::SameLine(0.0F, 20.0F);
    ImGui::BeginChild("leader-detail", ImVec2(0.0F, 0.0F), ImGuiChildFlags_NavFlattened);
    drawLeader(state, leaders[state.selected]);
    ImGui::EndChild();
}

} // namespace rerevved::tools
