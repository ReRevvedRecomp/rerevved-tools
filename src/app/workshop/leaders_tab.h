#pragma once

#include "leader_library.h"
#include "ui/native_dialog.h"
#include "ui/path_modal.h"
#include "workshop/leader_viewer.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rerevved::tools
{

enum class AssetTabKind
{
    Leaders,
    Units,
};

struct LeadersTabState
{
    AssetTabKind                 kind = AssetTabKind::Leaders;
    std::filesystem::path        archive;
    std::optional<LeaderLibrary> library;
    std::string                  error;
    std::size_t                  selected      = 0;
    bool                         requestChoose = false;
    LeaderViewer                 viewer;
    int                          speed = 2;
    int                          show  = 0;
    RasterTarget                 surface;
    unsigned int                 surfaceTexture = 0;
    std::vector<float>           surfaceKey;
    std::string                  surfaceSource;
    // Counts the archives opened, so a reopened archive is drawn again even at the same path.
    std::uint64_t              opened     = 0;
    int                        teamColour = 0;
    std::vector<AttachmentSet> sets;
    std::string                worn;
    std::array<char, 64>       filter{};
    std::vector<std::size_t>   visible;
    std::string                visibleFilter;
    PathModalState             pathModal;
};

[[nodiscard]] LeadersTabState          MakeUnitsTabState();
void                                   OpenLeaderArchive(LeadersTabState& state, const std::filesystem::path& archive);
[[nodiscard]] bool                     IsLeaderArchivePath(const std::filesystem::path& path);
void                                   ChooseLeaderArchive(LeadersTabState& state);
void                                   UseArchiveDialogResult(LeadersTabState& state, const NativeDialogResult& chosen);
[[nodiscard]] std::vector<std::size_t> ListLeadersMatching(const LeaderLibrary& library, std::string_view filter);
[[nodiscard]] std::string              SurfaceSource(const LeadersTabState& state);
[[nodiscard]] std::string              WornSetLabel(const LeadersTabState& state);
[[nodiscard]] std::string              LeaderLabel(const LeaderRecord& record);
void                                   DrawLeadersTab(LeadersTabState& state);

} // namespace rerevved::tools
