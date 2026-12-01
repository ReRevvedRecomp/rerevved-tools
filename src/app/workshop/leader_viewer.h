#pragma once

#include "fpk_table.h"
#include "gr2_document.h"
#include "gr2_pose.h"
#include "leader_library.h"
#include "workshop/model_raster.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rerevved::tools
{

// An orthographic view that orbits a target with Z up. At yaw 0 the screen's right is +Y.
struct OrbitCamera
{
    float                yaw   = 0.0F;
    float                pitch = 0.28F;
    std::array<float, 3> target{};
    float                scale = 1.0F;
};

[[nodiscard]] std::array<float, 2> ProjectPoint(const OrbitCamera& camera, const std::array<float, 3>& point, std::array<float, 2> center);
void                               OrbitCameraBy(OrbitCamera& camera, float deltaX, float deltaY);
void                               PanCameraBy(OrbitCamera& camera, float deltaX, float deltaY);
void                               ZoomCameraBy(OrbitCamera& camera, float wheel);
[[nodiscard]] std::array<float, 3> CameraTowardViewer(const OrbitCamera& camera);
// Centres on the points and scales so most fit within halfExtent pixels. Far points such as camera helper bones do not widen the view.
void FitCamera(OrbitCamera& camera, std::span<const std::array<float, 3>> points, float halfExtent);

[[nodiscard]] bool MatchesAssetFilter(std::string_view name, std::string_view filter);

inline constexpr std::size_t   kNoLeaderClip       = static_cast<std::size_t>(-1);
inline constexpr std::size_t   kNoModelTexture     = static_cast<std::size_t>(-1);
inline constexpr std::uint64_t kTextureBudget      = 512ULL * 1024 * 1024;
inline constexpr std::uint64_t kSiblingTableBudget = 64ULL * 1024 * 1024;

// One texture a material names, by archive entry name in lower case.
struct ModelTexture
{
    std::string                          name;
    std::shared_ptr<const RasterTexture> image;
    std::string                          error;
    float                                solidShare = 1.0F;
    std::filesystem::path                archive;
    std::uint64_t                        offset = 0;
    std::uint64_t                        size   = 0;
};

struct ModelLook
{
    RasterAlpha          alpha = RasterAlpha::Ignore;
    std::array<float, 3> tint{ 1.0F, 1.0F, 1.0F };
};

struct ModelPart
{
    std::size_t   mesh         = 0;
    std::uint32_t firstVertex  = 0;
    std::uint32_t firstIndex   = 0;
    std::uint32_t indexCount   = 0;
    std::size_t   texture      = kNoModelTexture;
    bool          teamColoured = true;
};

struct WornAttachment
{
    std::string file;
    std::string bone;
};

struct AttachmentSet
{
    std::string                 name;
    std::vector<WornAttachment> items;
};

struct LeaderViewer
{
    std::filesystem::path      archive;
    std::vector<FpkTableEntry> table;
    std::string                manifest;

    std::optional<Gr2StringDatabase> strings;
    bool                             stringsTried = false;

    std::optional<Gr2Skeleton> skeleton;
    std::string                modelFile;
    std::string                modelError;

    std::vector<Gr2Mesh>                      meshes;
    std::size_t                               ownMeshes = 0;
    std::vector<std::size_t>                  wornBones;
    std::string                               wornError;
    std::vector<std::array<float, 3>>         meshPoints;
    std::vector<std::array<std::uint32_t, 2>> meshEdges;
    std::size_t                               triangleCount = 0;
    std::string                               meshError;

    std::vector<ModelPart>                                 parts;
    std::vector<ModelTexture>                              textures;
    std::string                                            textureError;
    std::uint64_t                                          textureBudget = kTextureBudget;
    std::uint64_t                                          textureBytes  = 0;
    std::optional<std::vector<std::vector<FpkTableEntry>>> siblings;
    std::uint64_t                                          siblingBudget = kSiblingTableBudget;

    std::optional<Gr2Document> clip;
    std::size_t                clipIndex = kNoLeaderClip;
    std::string                clipError;

    float       time       = 0.0F;
    bool        playing    = false;
    bool        fitPending = false;
    Gr2Pose     pose;
    std::string poseError;
    OrbitCamera camera;
};

void                                     ShowLeader(LeaderViewer& viewer, const std::filesystem::path& archive, const LeaderRecord& record);
[[nodiscard]] std::vector<AttachmentSet> ListAttachmentSets(const LeaderViewer& viewer, const LeaderLibrary& library);
void                                     WearAttachments(LeaderViewer& viewer, const AttachmentSet* set);
// Loads one clip, starts it from the beginning and asks for a new fit that keeps the view's angle. kNoLeaderClip returns to the stored pose.
void                                                ShowLeaderClip(LeaderViewer& viewer, const LeaderRecord& record, std::size_t index);
[[nodiscard]] float                                 LeaderClipDuration(const LeaderViewer& viewer);
void                                                SetLeaderViewerTime(LeaderViewer& viewer, float time);
void                                                AdvanceLeaderViewer(LeaderViewer& viewer, float seconds);
[[nodiscard]] std::span<const std::array<float, 3>> LeaderFitPoints(const LeaderViewer& viewer, std::span<const std::array<float, 3>> joints);
// pixelsPerViewPixel scales the camera for a target larger than the view.
void                                            RenderLeaderViewer(const LeaderViewer& viewer, RasterTarget& target, float pixelsPerViewPixel, const ModelLook& look = {});
[[nodiscard]] std::vector<std::array<float, 3>> LeaderJointPositions(const LeaderViewer& viewer);

} // namespace rerevved::tools
