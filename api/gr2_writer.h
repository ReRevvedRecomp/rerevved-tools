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
};

// Writes a model again with the weighted mesh called name replaced, positions in the bind pose. The file must hold its own strings.
[[nodiscard]] std::expected<std::vector<std::byte>, Gr2Error> ReplaceGr2WeightedMesh(std::span<const std::byte> bytes, std::string_view name, const Gr2WeightedMesh& mesh);

// Reads Wavefront OBJ triangles of position, texture coordinate and normal corners. V is flipped. Returns nullopt for anything else and over 65535 vertices.
[[nodiscard]] std::optional<Gr2RigidMesh> ParseObjRigidMesh(std::string_view text);

[[nodiscard]] std::optional<Gr2WeightedMesh> ParseObjWeightedMesh(std::string_view text);

} // namespace rerevved::tools
