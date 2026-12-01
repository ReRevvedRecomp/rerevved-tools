#include "workshop/model_raster.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>

namespace rerevved::tools
{
namespace
{

constexpr std::array<float, 4> kPlain{ 176.0F, 190.0F, 214.0F, 255.0F };
// A covering texel that shows less than this is not drawn, and one that shows at least half hides what is behind it.
constexpr float kHiddenCover = 4.0F / 255.0F;
constexpr float kSolidCover  = 0.5F;
constexpr float kEdgeSlack   = 1e-4F;

bool usable(const RasterImage& image)
{
    return image.width != 0 && image.height != 0 && image.rgba.size() == static_cast<std::size_t>(image.width) * image.height * 4;
}

std::uint32_t wrapped(std::int64_t value, std::uint32_t size)
{
    const auto rest = value % static_cast<std::int64_t>(size);
    return static_cast<std::uint32_t>(rest < 0 ? rest + size : rest);
}

// A coordinate is taken modulo 1 before it scales to texels, so a huge one never reaches an integer
// conversion. One that is not finite reads the first texel.
float repeated(float coordinate)
{
    return std::isfinite(coordinate) ? coordinate - std::floor(coordinate) : 0.0F;
}

std::array<float, 4> sample(const RasterImage& image, float u, float v)
{
    u                  = repeated(u);
    v                  = repeated(v);
    const float x      = u * static_cast<float>(image.width) - 0.5F;
    const float y      = v * static_cast<float>(image.height) - 0.5F;
    const float left   = std::floor(x);
    const float top    = std::floor(y);
    const float alongX = x - left;
    const float alongY = y - top;
    const auto  x0     = wrapped(static_cast<std::int64_t>(left), image.width);
    const auto  x1     = wrapped(static_cast<std::int64_t>(left) + 1, image.width);
    const auto  y0     = wrapped(static_cast<std::int64_t>(top), image.height);
    const auto  y1     = wrapped(static_cast<std::int64_t>(top) + 1, image.height);
    const auto  texel  = [&](std::uint32_t column, std::uint32_t row)
    {
        return image.rgba.data() + (static_cast<std::size_t>(row) * image.width + column) * 4;
    };
    const auto*          a = texel(x0, y0);
    const auto*          b = texel(x1, y0);
    const auto*          c = texel(x0, y1);
    const auto*          d = texel(x1, y1);
    std::array<float, 4> colour{};
    for (std::size_t channel = 0; channel < 4; ++channel)
    {
        const float upper = static_cast<float>(a[channel]) + (static_cast<float>(b[channel]) - static_cast<float>(a[channel])) * alongX;
        const float lower = static_cast<float>(c[channel]) + (static_cast<float>(d[channel]) - static_cast<float>(c[channel])) * alongX;
        colour[channel]   = upper + (lower - upper) * alongY;
    }
    return colour;
}

} // namespace

void ResetRasterTarget(RasterTarget& target, std::uint32_t width, std::uint32_t height, std::array<std::uint8_t, 4> fill)
{
    target.width  = width;
    target.height = height;
    target.rgba.resize(static_cast<std::size_t>(width) * height * 4);
    for (std::size_t index = 0; index < target.rgba.size(); ++index)
    {
        target.rgba[index] = fill[index % 4];
    }
    target.depth.assign(static_cast<std::size_t>(width) * height, -std::numeric_limits<float>::infinity());
}

void DrawRasterTriangles(RasterTarget& target, std::span<const RasterVertex> vertices, std::span<const std::uint32_t> indices, const RasterTexture* texture, RasterAlpha alpha, std::array<float, 3> tint)
{
    if (target.width == 0 || target.height == 0 || target.rgba.size() != static_cast<std::size_t>(target.width) * target.height * 4 || target.depth.size() != static_cast<std::size_t>(target.width) * target.height)
    {
        return;
    }
    const bool textured = texture != nullptr && !texture->levels.empty() && std::ranges::all_of(texture->levels, usable);
    for (std::size_t index = 0; index + 2 < indices.size(); index += 3)
    {
        if (indices[index] >= vertices.size() || indices[index + 1] >= vertices.size() || indices[index + 2] >= vertices.size())
        {
            return;
        }
        const auto& a    = vertices[indices[index]];
        const auto& b    = vertices[indices[index + 1]];
        const auto& c    = vertices[indices[index + 2]];
        const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        if (!std::isfinite(area) || std::abs(area) < 1e-8F)
        {
            continue;
        }
        const float lowX  = std::min({ a.x, b.x, c.x });
        const float highX = std::max({ a.x, b.x, c.x });
        const float lowY  = std::min({ a.y, b.y, c.y });
        const float highY = std::max({ a.y, b.y, c.y });
        if (highX < 0.0F || highY < 0.0F || lowX >= static_cast<float>(target.width) || lowY >= static_cast<float>(target.height))
        {
            continue;
        }
        const auto firstX = static_cast<std::uint32_t>(std::max(0.0F, std::floor(lowX)));
        const auto firstY = static_cast<std::uint32_t>(std::max(0.0F, std::floor(lowY)));
        const auto lastX  = static_cast<std::uint32_t>(std::min(static_cast<float>(target.width - 1), std::floor(highX)));
        const auto lastY  = static_cast<std::uint32_t>(std::min(static_cast<float>(target.height - 1), std::floor(highY)));

        const RasterImage* image = nullptr;
        if (textured)
        {
            const auto& base   = texture->levels[0];
            const float texels = std::abs((b.u - a.u) * (c.v - a.v) - (b.v - a.v) * (c.u - a.u)) * static_cast<float>(base.width) * static_cast<float>(base.height);
            const float level  = texels > 0.0F ? 0.5F * std::log2(texels / std::abs(area)) : 0.0F;
            image              = &texture->levels[static_cast<std::size_t>(std::lround(std::clamp(level, 0.0F, static_cast<float>(texture->levels.size() - 1))))];
        }

        const float inverse = 1.0F / area;
        for (std::uint32_t row = firstY; row <= lastY; ++row)
        {
            const float y = static_cast<float>(row) + 0.5F;
            for (std::uint32_t column = firstX; column <= lastX; ++column)
            {
                const float x     = static_cast<float>(column) + 0.5F;
                const float nearA = ((b.x - x) * (c.y - y) - (b.y - y) * (c.x - x)) * inverse;
                const float nearB = ((c.x - x) * (a.y - y) - (c.y - y) * (a.x - x)) * inverse;
                const float nearC = 1.0F - nearA - nearB;
                if (nearA < -kEdgeSlack || nearB < -kEdgeSlack || nearC < -kEdgeSlack)
                {
                    continue;
                }
                const auto  pixel = static_cast<std::size_t>(row) * target.width + column;
                const float depth = nearA * a.depth + nearB * b.depth + nearC * c.depth;
                if (!(depth > target.depth[pixel]))
                {
                    continue;
                }
                const float light  = std::clamp(nearA * a.light + nearB * b.light + nearC * c.light, 0.0F, 1.0F);
                auto        colour = image != nullptr ? sample(*image, nearA * a.u + nearB * b.u + nearC * c.u, nearA * a.v + nearB * b.v + nearC * c.v) : kPlain;
                const float stored = std::clamp(colour[3] / 255.0F, 0.0F, 1.0F);
                float       cover  = 1.0F;
                if (alpha == RasterAlpha::Tint)
                {
                    for (std::size_t channel = 0; channel < 3; ++channel)
                    {
                        colour[channel] *= tint[channel] * (1.0F - stored) + stored;
                    }
                }
                else if (alpha == RasterAlpha::Cover)
                {
                    cover = stored;
                    if (cover < kHiddenCover)
                    {
                        continue;
                    }
                }
                if (cover >= kSolidCover)
                {
                    target.depth[pixel] = depth;
                }
                auto* out = target.rgba.data() + pixel * 4;
                for (std::size_t channel = 0; channel < 3; ++channel)
                {
                    out[channel] = static_cast<std::uint8_t>(std::clamp(colour[channel] * light * cover + static_cast<float>(out[channel]) * (1.0F - cover) + 0.5F, 0.0F, 255.0F));
                }
                out[3] = static_cast<std::uint8_t>(std::clamp(255.0F * cover + static_cast<float>(out[3]) * (1.0F - cover) + 0.5F, 0.0F, 255.0F));
            }
        }
    }
}

} // namespace rerevved::tools
