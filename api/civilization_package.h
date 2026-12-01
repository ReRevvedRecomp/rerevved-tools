#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rerevved::tools
{

enum class CivilizationImageSlot
{
    Icon,
    Leader,
    LeaderLarge,
};

inline constexpr std::array kCivilizationImageSlots = { CivilizationImageSlot::Icon, CivilizationImageSlot::Leader, CivilizationImageSlot::LeaderLarge };

enum class CivilizationMusicSlot
{
    Greet,
    GreetShort,
};

inline constexpr std::array kCivilizationMusicSlots = { CivilizationMusicSlot::Greet, CivilizationMusicSlot::GreetShort };

struct CivilizationLimits
{
    std::string                forbiddenCharacters;
    std::size_t                nameLimit          = 0;
    std::size_t                lineLimit          = 0;
    std::size_t                eraBonusLimit      = 0;
    std::size_t                cityCount          = 0;
    std::uint64_t              fileSizeLimit      = 0;
    std::uint32_t              smallImageSide     = 0;
    std::uint32_t              largeImageHeight   = 0;
    std::uint32_t              largeImageMaxWidth = 0;
    std::uint64_t              musicSizeLimit     = 0;
    std::array<std::string, 3> imageFiles;
    std::array<std::string, 2> musicFiles;
};

[[nodiscard]] std::expected<CivilizationLimits, std::string> ParseCivilizationLimits(std::string_view text);

[[nodiscard]] const CivilizationLimits& ShippedCivilizationLimits();

[[nodiscard]] std::string_view CivilizationImageSlotName(CivilizationImageSlot slot);

[[nodiscard]] std::string_view CivilizationMusicSlotName(CivilizationMusicSlot slot);

[[nodiscard]] std::uint64_t CivilizationMusicSizeLimit(const CivilizationLimits& limits);

struct CivilizationImage
{
    CivilizationImageSlot slot = CivilizationImageSlot::Icon;
    std::string           file;
    std::uint32_t         width  = 0;
    std::uint32_t         height = 0;
    std::uint64_t         bytes  = 0;
};

struct CivilizationMusicFormat
{
    std::uint64_t frames     = 0;
    std::uint32_t sampleRate = 0;
    bool          stereo     = false;
    // Kilobits per second, or 0 when the frame bitrates differ.
    std::uint32_t    bitrateKbit = 0;
    std::uint64_t    durationMs  = 0;
    std::string_view xingHeader;
    bool             mixed = false;
};

struct CivilizationMusic
{
    CivilizationMusicSlot   slot = CivilizationMusicSlot::Greet;
    std::string             file;
    std::uint64_t           bytes = 0;
    CivilizationMusicFormat format;
};

struct CivilizationMusicStream
{
    CivilizationMusicFormat format;
    std::size_t             audioOffset = 0;
    std::size_t             audioBytes  = 0;
    std::uint64_t           tagBytes    = 0;
};

// Finds the whole Layer 3 frames. ID3v2 at the start and ID3v1 at the end are skipped when allowTags is set, else faults. The error continues a subject: "has no ...".
[[nodiscard]] std::expected<CivilizationMusicStream, std::string> ReadCivilizationMusic(std::span<const std::byte> mp3, bool allowTags);

struct CivilizationPackageReport
{
    std::string id;
    std::string definition;
    std::string civilization;
    std::string leader;
    // 0xRRGGBB.
    std::uint32_t                  colour = 0;
    std::vector<CivilizationImage> images;
    std::vector<CivilizationMusic> music;
    std::vector<std::string>       problems;
};

[[nodiscard]] CivilizationPackageReport ValidateCivilizationPackage(const std::filesystem::path& folder, const CivilizationLimits& limits);

struct EncodedCivilizationImage
{
    std::uint32_t          width  = 0;
    std::uint32_t          height = 0;
    std::vector<std::byte> dds;
};

[[nodiscard]] std::expected<EncodedCivilizationImage, std::string>
EncodeCivilizationImage(std::span<const std::byte> png, CivilizationImageSlot slot, const CivilizationLimits& limits);

struct CivilizationImageSize
{
    std::uint32_t width  = 0;
    std::uint32_t height = 0;
};

[[nodiscard]] std::expected<CivilizationImageSize, std::string> ReadCivilizationImageSize(std::span<const std::byte> dds);

struct EncodedCivilizationMusic
{
    CivilizationMusicFormat  format;
    std::uint64_t            tagBytes = 0;
    std::vector<std::string> notes;
    std::vector<std::byte>   frames;
};

[[nodiscard]] std::expected<EncodedCivilizationMusic, std::string> EncodeCivilizationMusic(std::span<const std::byte> mp3, const CivilizationLimits& limits);

struct CivilizationPreviewRegion
{
    CivilizationImageSlot slot = CivilizationImageSlot::Icon;
    std::string_view      background;
    std::uint32_t         x      = 0;
    std::uint32_t         y      = 0;
    std::uint32_t         width  = 0;
    std::uint32_t         height = 0;
};

struct CivilizationPreview
{
    std::uint32_t                          width  = 0;
    std::uint32_t                          height = 0;
    std::vector<CivilizationPreviewRegion> regions;
    std::vector<std::byte>                 png;
};

[[nodiscard]] std::expected<CivilizationPreview, std::vector<std::string>>
RenderCivilizationPreview(const std::filesystem::path& folder, const CivilizationLimits& limits);

struct CivilizationTemplate
{
    std::string manifest;
    std::string definition;
};

inline constexpr std::string_view kCivilizationDefinitionFile = "civilization.toml";

[[nodiscard]] std::expected<CivilizationTemplate, std::string> MakeCivilizationTemplate(std::string_view id, const CivilizationLimits& limits);

} // namespace rerevved::tools
