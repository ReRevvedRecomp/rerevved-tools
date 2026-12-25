#pragma once

#include "figure_model.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <vector>

namespace rerevved::tools
{

enum class FigureTechnique
{
    Skin,
    EyeOverlay,
    Lash,
};

// Texture file names the material refers to, empty when it has none. The file names are written as given.
struct FigureTextureNames
{
    std::string base;
    std::string normal;
    std::string sss;
    std::string sref;
    std::string rim;
    std::string env;
};

struct FigureMaterial
{
    // The glTF material it describes.
    std::string        name;
    FigureTechnique    technique = FigureTechnique::Skin;
    FigureTextureNames textures;
};

struct FigureGr2Request
{
    // Text stored as the file's source name.
    std::string sourceName;
    // Uniform factor from glTF units to model units.
    double                      scale = 1.0;
    std::vector<FigureMaterial> materials;
};

struct FigureGr2Result
{
    std::vector<std::byte> bytes;
    // The convention bones the figure did not hold and the writer added.
    std::vector<std::string> addedBones;
    std::uint32_t            boneCount    = 0;
    std::uint32_t            bindingCount = 0;
};

struct FigureClipResult
{
    std::vector<std::byte> bytes;
    std::uint32_t          trackCount  = 0;
    std::uint32_t          sampleCount = 0;
    // In seconds.
    float duration = 0.0F;
};

// Writes a big-endian version 7 model with its own type definitions and strings, from nothing but the input.
// Every group's material needs an entry in the request. The error names the first thing outside the contract.
[[nodiscard]] std::expected<FigureGr2Result, std::string> BuildFigureGr2(const FigureInput& input, const FigureGr2Request& request);

// Writes one animation of the input as a clip of its own: one track group that holds a transform track for every bone
// BuildFigureGr2 writes, with local transforms in the same conventions as the model's bones. Only the request's scale is
// used. The error names the first thing outside the contract.
[[nodiscard]] std::expected<FigureClipResult, std::string> BuildFigureClipGr2(const FigureInput& input, const FigureAnimation& animation, const FigureGr2Request& request);

} // namespace rerevved::tools
