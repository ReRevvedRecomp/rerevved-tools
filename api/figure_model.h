#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rerevved::tools
{

inline constexpr std::string_view                kFigureRootBone        = "GrannyRootBone";
inline constexpr std::string_view                kFigureCameraBone      = "Bone_Camera01";
inline constexpr std::array<std::string_view, 5> kFigureConventionBones = { "Bone_Camera01", "LeaderHead_POINT", "Target_PushByLeader", "_EYE_TARGET", "EYE_TARGET" };

inline constexpr std::uint32_t kFigureMaximumVertices = 65535;
inline constexpr std::uint32_t kFigureMaximumBindings = 255;
inline constexpr std::uint32_t kFigureMaximumGroups   = 4096;
inline constexpr std::uint32_t kFigureMaximumIndices  = 1U << 20;

inline constexpr std::uint32_t kFigureMaximumAnimations = 256;
inline constexpr std::uint32_t kFigureMaximumSamples    = 4096;
// The most keyframes all channels hold, in one animation and in the whole file.
inline constexpr std::uint32_t kFigureMaximumAnimationKeys = 1U << 18;
inline constexpr std::uint32_t kFigureMaximumKeys          = 1U << 20;
// The most bone matrices all animations of one figure hold, which bounds the memory of a read.
inline constexpr std::uint64_t kFigureMaximumAnimationMatrices = 1U << 20;

// One node of the figure's armature. Parents come before their children.
struct FigureBone
{
    std::string name;
    // The nearest bone above this one in the scene, or -1.
    std::int32_t parent = -1;
    // The bind world matrix in glTF space, in glTF's column major order.
    std::array<float, 16> world{};
    // The skin's inverse bind matrix, in the same order. Only a skin joint has one.
    std::optional<std::array<float, 16>> inverseBind;
};

struct FigureVertex
{
    std::array<float, 3> position{};
    std::array<float, 3> normal{};
    // V grows downward, as in glTF.
    std::array<float, 2>         textureCoordinate{};
    std::array<std::uint32_t, 4> joints{};
    std::array<float, 4>         weights{};
};

// A run of triangles that share a material. Indices address the figure's vertices.
struct FigureGroup
{
    std::string                material;
    std::vector<std::uint32_t> indices;
};

// One glTF animation, sampled at the union of its keyframe times. worlds[sample][bone] is the world matrix of the
// figure's bone of that index at times[sample], in the space and order of FigureBone::world.
struct FigureAnimation
{
    std::string name;
    // In seconds, strictly increasing, the first being 0.
    std::vector<float>                              times;
    std::vector<std::vector<std::array<float, 16>>> worlds;
};

// A skinned figure in glTF space (Y up, counter-clockwise front faces), before any title convention.
struct FigureInput
{
    std::string                  meshName;
    std::vector<FigureBone>      bones;
    std::vector<FigureVertex>    vertices;
    std::vector<FigureGroup>     groups;
    std::vector<FigureAnimation> animations;
};

// Reads a glTF binary with one skinned mesh node. The error names the first thing outside that contract.
[[nodiscard]] std::expected<FigureInput, std::string> ReadGltfFigure(std::span<const std::byte> glb);

} // namespace rerevved::tools
