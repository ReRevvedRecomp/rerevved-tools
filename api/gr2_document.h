#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rerevved::tools
{

inline constexpr std::size_t   kGr2MaximumFileBytes      = 2 * 1024 * 1024;
inline constexpr std::size_t   kGr2MaximumExpandedBytes  = 4 * 1024 * 1024;
inline constexpr std::uint32_t kGr2MaximumStrings        = 65536;
inline constexpr std::uint32_t kGr2MaximumSkeletons      = 16;
inline constexpr std::uint32_t kGr2MaximumBones          = 1024;
inline constexpr std::uint32_t kGr2MaximumTrackGroups    = 64;
inline constexpr std::uint32_t kGr2MaximumTracks         = 1024;
inline constexpr std::uint32_t kGr2MaximumAnimations     = 64;
inline constexpr std::uint32_t kGr2MaximumCurveValues    = 65536;
inline constexpr std::uint32_t kGr2MaximumMeshes         = 64;
inline constexpr std::uint32_t kGr2MaximumVertices       = 65536;
inline constexpr std::uint32_t kGr2MaximumIndices        = 1U << 20;
inline constexpr std::uint32_t kGr2MaximumBoneBindings   = 256;
inline constexpr std::uint32_t kGr2MaximumMaterials      = 256;
inline constexpr std::uint32_t kGr2MaximumMaterialMaps   = 64;
inline constexpr std::uint32_t kGr2MaximumTriangleGroups = 4096;

enum class Gr2Error
{
    TooLarge,
    NotGr2,
    UnsupportedProfile,
    Truncated,
    InvalidSection,
    InvalidCompression,
    InvalidFixup,
    InvalidMarshalling,
    InvalidType,
    InvalidReference,
    InvalidString,
    MissingStringDatabase,
    StringDatabaseMismatch,
    MissingMember,
    TooManyItems,
    UnsupportedCurve,
    InvalidCurve,
    InvalidSkeleton,
    InvalidMesh,
    NonFiniteValue,
};

struct Gr2StringDatabase
{
    std::uint32_t            crc = 0;
    std::vector<std::string> strings;
};

struct Gr2Transform
{
    std::uint32_t        flags = 0;
    std::array<float, 3> position{};
    std::array<float, 4> orientation{};
    std::array<float, 9> scaleShear{};
};

struct Gr2Bone
{
    std::string           name;
    std::int32_t          parentIndex = -1;
    Gr2Transform          transform;
    std::array<float, 16> inverseWorld{};
    float                 lodError = 0.0F;
};

struct Gr2Skeleton
{
    std::string          name;
    std::int32_t         lodType = 0;
    std::vector<Gr2Bone> bones;
};

// controls holds dimension values per row: one per knot or keyframe, one for a constant curve, none for DaIdentity.
struct Gr2Curve
{
    std::string        codec;
    std::uint8_t       format    = 0;
    std::uint8_t       degree    = 0;
    std::uint32_t      dimension = 0;
    std::vector<float> knots;
    std::vector<float> controls;
};

struct Gr2TransformTrack
{
    std::string  name;
    std::int32_t flags = 0;
    Gr2Curve     orientation;
    Gr2Curve     position;
    Gr2Curve     scaleShear;
};

struct Gr2TrackGroup
{
    std::string                    name;
    std::uint32_t                  vectorTrackCount = 0;
    std::uint32_t                  textTrackCount   = 0;
    std::vector<Gr2TransformTrack> transformTracks;
    // Granny skips sampling a track whose LOD error is below the allowed error.
    std::vector<float> transformLodErrors;
};

struct Gr2Animation
{
    std::string              name;
    float                    duration     = 0.0F;
    float                    timeStep     = 0.0F;
    float                    oversampling = 0.0F;
    std::vector<std::string> trackGroups;
};

struct Gr2Material
{
    std::string name;
    std::string textureSource;
};

[[nodiscard]] std::string_view Gr2FileNameOf(std::string_view path);

struct Gr2TriangleGroup
{
    std::uint32_t material      = 0;
    std::uint32_t firstTriangle = 0;
    std::uint32_t triangleCount = 0;
};

struct Gr2Mesh
{
    std::string                       name;
    std::vector<std::array<float, 3>> positions;
    std::vector<std::uint32_t>        indices;
    std::vector<std::string>          boneBindings;
    // Four bone binding indices and four weights out of 255 per vertex. Both are empty for a mesh
    // without vertex weights, which follows its first bone binding as a whole.
    std::vector<std::array<std::uint8_t, 4>> boneIndices;
    std::vector<std::array<std::uint8_t, 4>> boneWeights;
    std::vector<std::array<float, 3>>        normals;
    std::vector<std::array<float, 2>>        textureCoordinates;
    std::vector<Gr2Material>                 materials;
    std::vector<Gr2TriangleGroup>            groups;
};

struct Gr2Document
{
    std::string                fromFileName;
    std::vector<Gr2Skeleton>   skeletons;
    std::vector<Gr2TrackGroup> trackGroups;
    std::vector<Gr2Animation>  animations;
    std::vector<Gr2Mesh>       meshes;
    std::uint64_t              materialVisits = 0;
};

[[nodiscard]] std::string_view Gr2ErrorMessage(Gr2Error error);

[[nodiscard]] std::expected<Gr2StringDatabase, Gr2Error> ParseGr2StringDatabase(std::span<const std::byte> bytes);

// Reads skeletons, track groups and animations. A file that names a string database needs the matching one.
[[nodiscard]] std::expected<Gr2Document, Gr2Error> ParseGr2Document(std::span<const std::byte> bytes, const Gr2StringDatabase* strings = nullptr);

} // namespace rerevved::tools
