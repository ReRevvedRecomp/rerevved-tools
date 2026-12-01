#pragma once

#include <cstddef>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rerevved::tools
{

inline constexpr std::size_t kAssetManifestMaximumBytes      = 64 * 1024;
inline constexpr std::size_t kAssetManifestMaximumElements   = 4096;
inline constexpr std::size_t kAssetManifestMaximumAttributes = 16;

enum class AssetManifestError
{
    TooLarge,
    MalformedXml,
    UnsupportedXml,
    TooManyElements,
    TooManyAttributes,
    DuplicateAttribute,
};

struct AssetManifestAttribute
{
    std::string name;
    std::string value;
};

struct AssetManifestElement
{
    std::string                         name;
    std::vector<AssetManifestAttribute> attributes;
};

struct AssetManifest
{
    std::string                       root;
    std::vector<AssetManifestElement> elements;
};

[[nodiscard]] std::string_view AssetManifestErrorMessage(AssetManifestError error);

// This is a strict plain ASCII subset reader, not a general XML reader.
[[nodiscard]] std::expected<AssetManifest, AssetManifestError>
ParseAssetManifest(std::span<const std::byte> bytes);

[[nodiscard]] const std::string* FindAssetManifestAttribute(const AssetManifestElement& element, std::string_view name);

} // namespace rerevved::tools
