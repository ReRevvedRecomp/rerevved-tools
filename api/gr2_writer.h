#pragma once

#include "gr2_document.h"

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

[[nodiscard]] std::expected<std::vector<std::byte>, Gr2Error> StoreGr2Sections(std::span<const std::byte> bytes);

[[nodiscard]] std::expected<std::vector<std::byte>, Gr2Error> EmbedGr2Strings(std::span<const std::byte> bytes, const Gr2StringDatabase& strings);

struct Gr2RigidVertex
{
    std::array<float, 3> position{};
    std::array<float, 3> normal{};
    std::array<float, 2> textureCoordinate{};
};

struct Gr2RigidMesh
{
    std::vector<Gr2RigidVertex> vertices;
    // Three vertex indices per triangle, counter-clockwise seen from outside.
    std::vector<std::uint16_t> indices;
};

// Every string whose file name, the text after its last slash, equals from becomes to.
struct Gr2StringChange
{
    std::string from;
    std::string to;
};

// Writes a rigid piece again with another mesh. The file must hold its own strings, one mesh, one bone binding and one triangle group.
[[nodiscard]] std::expected<std::vector<std::byte>, Gr2Error> ReplaceGr2RigidMesh(std::span<const std::byte> bytes, const Gr2RigidMesh& mesh, std::span<const Gr2StringChange> changes = {});

struct Gr2WeightedVertex
{
    std::array<float, 3>        position{};
    std::array<float, 3>        normal{};
    std::array<float, 2>        textureCoordinate{};
    std::array<std::uint8_t, 4> bones{};
    std::array<std::uint8_t, 4> weights{};
};

struct Gr2WeightedMesh
{
    std::vector<std::string>       bones;
    std::vector<Gr2WeightedVertex> vertices;
    // Three vertex indices per triangle, counter-clockwise seen from outside.
    std::vector<std::uint16_t> indices;
    // How many OBJ position vertices a #bone line gave a bone of their own. Informational; the writer ignores it.
    std::uint32_t overriddenVertices = 0;
};

// Writes a model again with the weighted mesh called name replaced, positions in the bind pose. The file must hold its own strings.
[[nodiscard]] std::expected<std::vector<std::byte>, Gr2Error> ReplaceGr2WeightedMesh(std::span<const std::byte> bytes, std::string_view name, const Gr2WeightedMesh& mesh);

enum class Gr2HideProblem
{
    Template,
    NoTriangles,
    UnknownMesh,
    OutOfRange,
    Repeated,
    Indices,
};

struct Gr2HideError
{
    Gr2HideProblem problem = Gr2HideProblem::Template;
    // What the reader or the writer reported for a Template problem.
    Gr2Error source = Gr2Error::InvalidMesh;
    // The triangle that an OutOfRange or Repeated problem names.
    std::uint32_t triangle = 0;
};

[[nodiscard]] std::string Gr2HideErrorMessage(const Gr2HideError& error);

// Reads a JSON array of triangle numbers such as [3,4,17]. Returns nullopt for anything else, and over a million numbers.
[[nodiscard]] std::optional<std::vector<std::uint32_t>> ParseGr2TriangleList(std::string_view text);

// Writes a model again with each listed triangle of the mesh called name made degenerate, all three of its indices set to its first. Triangle n is the
// indices 3n to 3n+2 of the mesh's 16 bit index list. Nothing else changes: the index count, vertices, weights and bindings stay as they are. The file must
// hold its own strings and the mesh its own index list, with no 32 bit indices.
[[nodiscard]] std::expected<std::vector<std::byte>, Gr2HideError> HideGr2Triangles(std::span<const std::byte> bytes, std::string_view name, std::span<const std::uint32_t> triangles);

// Reads Wavefront OBJ triangles of position, texture coordinate and normal corners. V is flipped. Returns nullopt for anything else and over 65535 vertices.
[[nodiscard]] std::optional<Gr2RigidMesh> ParseObjRigidMesh(std::string_view text);

enum class Gr2ObjProblem
{
    Faces,
    BoneLine,
    BoneVertex,
    BoneRepeated,
};

// Reads OBJ text as ParseObjWeightedMesh does and says what it refused.
[[nodiscard]] std::expected<Gr2WeightedMesh, Gr2ObjProblem> ReadObjWeightedMesh(std::string_view text);

// Faces take the bone of their g line. A line "#bone <position number from 1> <bone name>" gives that position vertex the named bone at every corner instead.
[[nodiscard]] std::optional<Gr2WeightedMesh> ParseObjWeightedMesh(std::string_view text);

// How a poses file gives a bone: "world" or "local" (the parser reads both as Both, and neither as Neither, which the writer refuses).
enum class Gr2PoseForm
{
    World,
    Local,
    Both,
    Neither,
};

struct Gr2PosedBone
{
    std::string name;
    // The 16 cells that Gr2Pose::world holds, with the translation in cells 12 to 14: the bone's world matrix, or its transform in its parent's space when form is Local.
    std::array<float, 16> world{};
    Gr2PoseForm           form = Gr2PoseForm::World;
};

struct Gr2PoseFrame
{
    float                     time = 0.0F;
    std::vector<Gr2PosedBone> bones;
};

// Reads {"frames":[{"time":<seconds>,"bones":[{"name":"<bone>","world":[16 numbers]}]}]}, where a bone may give "local" instead of "world". Other keys are skipped. Returns nullopt for anything else.
[[nodiscard]] std::optional<std::vector<Gr2PoseFrame>> ParseGr2PoseFrames(std::string_view text);

enum class Gr2ClipProblem
{
    Template,
    NoAnimation,
    AnimationGroup,
    Frames,
    BonesDiffer,
    Matrix,
    UnknownBone,
    MissingTrack,
    MissingParent,
    ScaleShear,
    Precision,
    PoseForm,
};

struct Gr2ClipError
{
    Gr2ClipProblem problem = Gr2ClipProblem::Template;
    // What the reader or the writer reported for a Template problem.
    Gr2Error source = Gr2Error::InvalidCurve;
    // The bone that the other problems name.
    std::string bone;
};

[[nodiscard]] std::string Gr2ClipErrorMessage(const Gr2ClipError& error);

// Writes a clip again with the position and orientation curves of every listed bone's track fitted to the frames. The file must hold its own strings,
// and the first animation must name exactly the first track group, which is the clip. A world bone's parent must be listed too, as a world bone; a local bone needs no parent. Other tracks, the scale and shear curves and the timing stay as they are.
[[nodiscard]] std::expected<std::vector<std::byte>, Gr2ClipError> ReplaceGr2ClipPoses(std::span<const std::byte> bytes, const Gr2Skeleton& skeleton, std::span<const Gr2PoseFrame> frames);

} // namespace rerevved::tools
