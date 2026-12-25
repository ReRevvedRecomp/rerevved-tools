#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>
#include <vector>

namespace rerevved::tools
{

struct LeaderFigureFile
{
    std::string            name;
    std::vector<std::byte> bytes;
};

// A clip file the figure writes from one animation of the glTF binary.
struct LeaderFigureClip
{
    std::string   file;
    std::string   animation;
    std::uint32_t samples  = 0;
    float         duration = 0.0F;
    std::uint32_t tracks   = 0;
};

struct LeaderFigureResult
{
    // The loose files in the order they are written: the model, the manifest, the clips, the converted textures, then
    // dlc.fpk.
    std::vector<LeaderFigureFile> files;
    // Entries of dlc.fpk, in archive order, lower case.
    std::vector<std::string> archiveEntries;
    // Texture names the model and manifest use that the figure does not ship, as written in the description.
    std::vector<std::string> suppliedTextures;
    // Materials the description names that no triangle uses. They are left out of everything.
    std::vector<std::string> unusedMaterials;
    // Convention bones the writer added because the model did not hold them.
    std::vector<std::string> addedBones;
    std::uint32_t            boneCount     = 0;
    std::uint32_t            bindingCount  = 0;
    std::uint32_t            vertexCount   = 0;
    std::uint32_t            triangleCount = 0;
    std::uint32_t            animationRows = 0;
    // The animation rows that name a glTF animation, in description order.
    std::vector<LeaderFigureClip> clips;
};

// Reads a figure description (TOML) and everything it names, relative to the description's folder, and builds the
// figure's files in memory. Nothing is written. The error names the first thing outside the contract.
[[nodiscard]] std::expected<LeaderFigureResult, std::string> BuildLeaderFigure(const std::filesystem::path& description);

} // namespace rerevved::tools
