#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string_view>
#include <vector>

namespace rerevved::tools
{

enum class TextureSourceKind
{
    Png,
};

struct Rgba8Image
{
    std::uint32_t          width           = 0;
    std::uint32_t          height          = 0;
    bool                   hasAlphaChannel = false;
    std::vector<std::byte> rgba8;
};

enum class TextureImportError
{
    InvalidPng,
    Png16BitUnsupported,
    PngGrayscaleUnsupported,
    PngColorTypeUnsupported,
    PngBitDepthUnsupported,
    SourceTooLarge,
    PngPixelLimitExceeded,
    AllocationFailed,
};

[[nodiscard]] std::string_view TextureImportErrorMessage(TextureImportError error);

[[nodiscard]] std::expected<Rgba8Image, TextureImportError>
ImportTexture(std::span<const std::byte> bytes, TextureSourceKind sourceKind);

} // namespace rerevved::tools
