#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace rerevved::tools
{

// Rows of RGBA bytes, top row first.
struct RasterImage
{
    std::uint32_t             width  = 0;
    std::uint32_t             height = 0;
    std::vector<std::uint8_t> rgba;
};

struct RasterTexture
{
    std::vector<RasterImage> levels;
};

struct RasterTarget
{
    std::uint32_t             width  = 0;
    std::uint32_t             height = 0;
    std::vector<std::uint8_t> rgba;
    std::vector<float>        depth;
};

// A corner in target pixels. A larger depth is nearer the viewer. light scales the colour and runs from 0 to 1.
struct RasterVertex
{
    float x     = 0.0F;
    float y     = 0.0F;
    float depth = 0.0F;
    float u     = 0.0F;
    float v     = 0.0F;
    float light = 1.0F;
};

enum class RasterAlpha
{
    Ignore,
    Cover,
    Tint,
};

void ResetRasterTarget(RasterTarget& target, std::uint32_t width, std::uint32_t height, std::array<std::uint8_t, 4> fill = {});
// tint is used only by RasterAlpha::Tint. An index past the vertices ends the list.
void DrawRasterTriangles(RasterTarget&                  target,
                         std::span<const RasterVertex>  vertices,
                         std::span<const std::uint32_t> indices,
                         const RasterTexture*           texture,
                         RasterAlpha                    alpha = RasterAlpha::Ignore,
                         std::array<float, 3>           tint  = { 1.0F, 1.0F, 1.0F });

} // namespace rerevved::tools
