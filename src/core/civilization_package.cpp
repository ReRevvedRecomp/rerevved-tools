#include "civilization_package.h"

#include "texture_import.h"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <system_error>
#include <utility>

#include <stb_image_write.h>
#include <toml++/toml.hpp>

namespace rerevved::tools
{
namespace
{

constexpr std::string_view kShippedLimits =
#include "civilization_limits.inc"
    ;

constexpr std::string_view                kManifestFile    = "mod.toml";
constexpr std::string_view                kContentKind     = "civilization";
constexpr std::size_t                     kDdsHeaderSize   = 128;
constexpr std::uint32_t                   kDdsRgbWithAlpha = 0x41;
constexpr std::array<std::string_view, 4> kEraKeys         = { "ancient", "medieval", "industrial", "modern" };
constexpr std::array<std::string_view, 3> kSlotNames       = { "icon", "leader", "leader-large" };
constexpr std::array<std::string_view, 3> kSlotKeys        = { "icon", "leader", "leader_large" };
constexpr std::array<std::string_view, 2> kMusicSlotNames  = { "greet", "greet-short" };
constexpr std::array<std::string_view, 2> kMusicSlotKeys   = { "music", "music_short" };

constexpr std::uint32_t kGameMusicSampleRate  = 22050;
constexpr std::uint32_t kGameMusicBitrateKbit = 64;

constexpr std::uint64_t kManifestSizeLimit    = 16ULL * 1024 * 1024;
constexpr std::uint64_t kMaximumFileSizeLimit = 64ULL * 1024 * 1024;
constexpr std::uint32_t kMaximumImageSide     = 4096;

std::optional<toml::table> parseToml(std::string_view text, std::string& error)
{
    try
    {
        return toml::parse(text);
    }
    catch (const toml::parse_error& failure)
    {
        error = std::format("not valid TOML at line {}: {}", failure.source().begin.line, failure.description());
        return std::nullopt;
    }
}

std::optional<std::uint64_t> readCount(const toml::table& table, std::string_view section, std::string_view key, std::uint64_t maximum)
{
    const auto value = table[section][key].value_exact<std::int64_t>();
    if (!value || *value < 1 || static_cast<std::uint64_t>(*value) > maximum)
    {
        return std::nullopt;
    }
    return static_cast<std::uint64_t>(*value);
}

bool plainText(std::string_view text, std::string_view forbidden)
{
    return std::ranges::all_of(text, [&](char ch)
                               {
                                   return ch >= 0x20 && ch <= 0x7E && forbidden.find(ch) == std::string_view::npos;
                               });
}

bool packageFileName(std::string_view name)
{
    constexpr std::string_view characters = "abcdefghijklmnopqrstuvwxyz0123456789_-.";
    const auto                 dot        = name.find('.');
    return !name.empty() && name.size() <= 63 && dot != std::string_view::npos && dot != 0 && dot + 1 < name.size() &&
           name.find('.', dot + 1) == std::string_view::npos && name.find_first_not_of(characters) == std::string_view::npos;
}

bool packageId(std::string_view id)
{
    if (id.empty() || id.size() > 63 || id.front() == '-' || id.back() == '-' || id.find("--") != std::string_view::npos)
    {
        return false;
    }
    return std::ranges::all_of(id, [](char ch)
                               {
                                   return ch == '-' || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9');
                               });
}

bool packageVersion(std::string_view text)
{
    const auto dot = text.find('.');
    if (dot == std::string_view::npos || text.find('.', dot + 1) != std::string_view::npos)
    {
        return false;
    }
    for (const auto part : { text.substr(0, dot), text.substr(dot + 1) })
    {
        std::uint64_t value = 0;
        const auto    end   = part.data() + part.size();
        const auto    read  = std::from_chars(part.data(), end, value);
        if (part.empty() || read.ec != std::errc() || read.ptr != end)
        {
            return false;
        }
    }
    return true;
}

std::expected<std::vector<std::byte>, std::string> readPackageFile(const std::filesystem::path& folder, std::string_view name, std::uint64_t limit)
{
    const auto      path = folder / name;
    std::error_code error;
    const auto      status = std::filesystem::symlink_status(path, error);
    if (error || !std::filesystem::is_regular_file(status))
    {
        return std::unexpected(std::string("is not a file in the package"));
    }
    const auto size = std::filesystem::file_size(path, error);
    if (error || size > limit)
    {
        return std::unexpected(std::format("is over {} bytes", limit));
    }
    std::ifstream input(path, std::ios::binary);
    if (!input)
    {
        return std::unexpected(std::string("cannot be read"));
    }
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (static_cast<std::uint64_t>(input.gcount()) != size || input.peek() != std::ifstream::traits_type::eof())
    {
        return std::unexpected(std::string("changed while it was read"));
    }
    return bytes;
}

std::string_view textOf(std::span<const std::byte> bytes)
{
    return { reinterpret_cast<const char*>(bytes.data()), bytes.size() };
}

std::uint32_t readU32Le(std::span<const std::byte> bytes, std::size_t offset)
{
    std::uint32_t value = 0;
    for (std::size_t index = 0; index < 4; ++index)
    {
        value |= std::to_integer<std::uint32_t>(bytes[offset + index]) << (index * 8);
    }
    return value;
}

void writeU32Le(std::vector<std::byte>& bytes, std::size_t offset, std::uint32_t value)
{
    for (std::size_t index = 0; index < 4; ++index)
    {
        bytes[offset + index] = static_cast<std::byte>((value >> (index * 8)) & 0xFFU);
    }
}

std::string sizeRule(CivilizationImageSlot slot, const CivilizationLimits& limits)
{
    return slot == CivilizationImageSlot::LeaderLarge
               ? std::format("a height of {} and a width up to {}", limits.largeImageHeight, limits.largeImageMaxWidth)
               : std::format("{} by {}", limits.smallImageSide, limits.smallImageSide);
}

bool sizeFits(CivilizationImageSlot slot, std::uint32_t width, std::uint32_t height, const CivilizationLimits& limits)
{
    return slot == CivilizationImageSlot::LeaderLarge ? height == limits.largeImageHeight && width <= limits.largeImageMaxWidth
                                                      : width == limits.smallImageSide && height == limits.smallImageSide;
}

std::string textRule(std::size_t minimum, std::size_t limit, const CivilizationLimits& limits)
{
    return std::format("expected {} to {} printable ASCII characters, none of \"{}\"", minimum, limit, limits.forbiddenCharacters);
}

void checkText(const toml::table& table, std::string_view prefix, std::string_view key, std::size_t limit, bool required, const CivilizationLimits& limits, std::string* out, std::vector<std::string>& problems)
{
    const auto value = table[key].value<std::string>();
    if (!value)
    {
        if (table.contains(key) || required)
        {
            problems.push_back(std::format("{}{}: expected a string", prefix, key));
        }
        return;
    }
    if ((required && value->empty()) || value->size() > limit || !plainText(*value, limits.forbiddenCharacters))
    {
        problems.push_back(std::format("{}{}: {}", prefix, key, textRule(required ? 1 : 0, limit, limits)));
        return;
    }
    if (out != nullptr)
    {
        *out = *value;
    }
}

void checkDefinition(std::string_view file, std::string_view text, const CivilizationLimits& limits, CivilizationPackageReport& report)
{
    std::string error;
    const auto  table = parseToml(text, error);
    if (!table)
    {
        report.problems.push_back(std::format("{}: {}", file, error));
        return;
    }
    const auto prefix = std::format("{}: ", file);
    checkText(*table, prefix, "civilization", limits.nameLimit, true, limits, &report.civilization, report.problems);
    checkText(*table, prefix, "leader", limits.nameLimit, true, limits, &report.leader, report.problems);
    const auto colour     = (*table)["colour"].value<std::string>();
    const bool colourFits = colour && colour->size() == 7 && colour->front() == '#' &&
                            std::all_of(colour->begin() + 1, colour->end(), [](char ch)
                                        {
                                            return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
                                        });
    if (!colourFits)
    {
        report.problems.push_back(std::format("{}colour: expected \"#RRGGBB\"", prefix));
    }
    else
    {
        std::from_chars(colour->data() + 1, colour->data() + colour->size(), report.colour, 16);
    }
    const auto* cities = (*table)["cities"].as_array();
    if (cities == nullptr || cities->size() != limits.cityCount)
    {
        report.problems.push_back(std::format("{}cities: expected {} names", prefix, limits.cityCount));
    }
    else
    {
        for (std::size_t index = 0; index < cities->size(); ++index)
        {
            const auto city = (*cities)[index].value<std::string>();
            if (!city || city->empty() || city->size() > limits.nameLimit || !plainText(*city, limits.forbiddenCharacters))
            {
                report.problems.push_back(std::format("{}cities: entry {}: {}", prefix, index + 1, textRule(1, limits.nameLimit, limits)));
            }
        }
    }
    checkText(*table, prefix, "starting_bonus", limits.lineLimit, false, limits, nullptr, report.problems);
    checkText(*table, prefix, "special_units", limits.lineLimit, false, limits, nullptr, report.problems);
    const auto* eras = (*table)["era_bonuses"].as_table();
    if (eras == nullptr)
    {
        report.problems.push_back(std::format("{}era_bonuses: expected a table", prefix));
        return;
    }
    const auto eraPrefix = std::format("{}era_bonuses.", prefix);
    for (const auto key : kEraKeys)
    {
        checkText(*eras, eraPrefix, key, limits.eraBonusLimit, true, limits, nullptr, report.problems);
    }
}

std::optional<std::string> checkManifest(const std::filesystem::path& folder, const CivilizationLimits& limits, CivilizationPackageReport& report)
{
    const auto bytes = readPackageFile(folder, kManifestFile, kManifestSizeLimit);
    if (!bytes)
    {
        report.problems.push_back(std::format("{}: {}", kManifestFile, bytes.error()));
        return std::nullopt;
    }
    std::string error;
    const auto  table = parseToml(textOf(*bytes), error);
    if (!table)
    {
        report.problems.push_back(std::format("{}: {}", kManifestFile, error));
        return std::nullopt;
    }
    const auto problem = [&](std::string_view text)
    {
        report.problems.push_back(std::format("{}: {}", kManifestFile, text));
    };
    if ((*table)["manifest_version"].value_exact<std::int64_t>() != 2)
    {
        problem("manifest_version: expected 2");
    }
    const auto id = (*table)["mod"]["id"].value<std::string>();
    if (!id || !packageId(*id))
    {
        problem("[mod].id: expected 1 to 63 lowercase letters, digits and single hyphens, with no hyphen at either end");
    }
    else
    {
        report.id = *id;
        if (folder.filename().string() != *id)
        {
            problem(std::format("[mod].id: \"{}\" is not the folder name", *id));
        }
    }
    if (const auto name = (*table)["mod"]["name"].value<std::string>(); !name || name->empty())
    {
        problem("[mod].name: expected a name");
    }
    if (const auto version = (*table)["mod"]["version"].value<std::string>(); !version || !packageVersion(*version))
    {
        problem("[mod].version: expected two numbers as major.minor");
    }
    if (const auto* content = (*table)["content"].as_table())
    {
        for (const auto& [key, value] : *content)
        {
            if (key != "kind" && key != "definition")
            {
                problem(std::format("[content].{}: the game knows only kind and definition", key.str()));
            }
        }
    }
    if ((*table)["content"]["kind"].value<std::string>() != std::string(kContentKind))
    {
        problem(std::format("[content].kind: expected \"{}\"", kContentKind));
    }
    const auto definition = (*table)["content"]["definition"].value<std::string>();
    if (!definition || !packageFileName(*definition))
    {
        problem("[content].definition: expected a lowercase file name with one extension");
        return std::nullopt;
    }
    return definition;
}

// Kilobits per second by bitrate index, for MPEG-2 and MPEG-2.5 then MPEG-1. Index 0 is free format and 15 is reserved.
constexpr std::array<std::array<std::uint32_t, 15>, 2> kLayer3Bitrates = { { { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160 },
                                                                             { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320 } } };
// Hertz by sample rate index, for MPEG-2.5, MPEG-2 then MPEG-1.
constexpr std::array<std::array<std::uint32_t, 3>, 3> kSampleRates = { { { 11025, 12000, 8000 }, { 22050, 24000, 16000 }, { 44100, 48000, 32000 } } };

struct FrameHeader
{
    std::size_t   length     = 0;
    std::uint32_t sampleRate = 0;
    std::uint32_t bitrate    = 0;
    std::uint32_t samples    = 0;
    bool          mpeg1      = false;
    bool          stereo     = false;
    bool          crc        = false;
};

// A whole number of these units makes up the time of one sample at every rate a Layer 3 frame has.
constexpr std::uint64_t kDurationUnitsPerSecond = 14'112'000;

std::expected<FrameHeader, std::string_view> readFrameHeader(std::span<const std::byte> bytes, std::size_t offset)
{
    if (bytes.size() - offset < 4)
    {
        return std::unexpected(std::string_view("too few bytes for a header"));
    }
    const auto first  = std::to_integer<unsigned>(bytes[offset]);
    const auto second = std::to_integer<unsigned>(bytes[offset + 1]);
    const auto third  = std::to_integer<unsigned>(bytes[offset + 2]);
    const auto fourth = std::to_integer<unsigned>(bytes[offset + 3]);
    if (first != 0xFF || (second & 0xE0U) != 0xE0U)
    {
        return std::unexpected(std::string_view("no frame sync"));
    }
    const auto version = (second >> 3U) & 3U;
    if (version == 1)
    {
        return std::unexpected(std::string_view("reserved version"));
    }
    if (((second >> 1U) & 3U) != 1)
    {
        return std::unexpected(std::string_view("not Layer 3"));
    }
    const auto bitrateIndex = third >> 4U;
    if (bitrateIndex == 0)
    {
        return std::unexpected(std::string_view("free-format bitrate"));
    }
    if (bitrateIndex == 15)
    {
        return std::unexpected(std::string_view("reserved bitrate"));
    }
    const auto rateIndex = (third >> 2U) & 3U;
    if (rateIndex == 3)
    {
        return std::unexpected(std::string_view("reserved sample rate"));
    }
    FrameHeader header;
    header.mpeg1      = version == 3;
    header.bitrate    = kLayer3Bitrates[header.mpeg1 ? 1 : 0][bitrateIndex];
    header.sampleRate = kSampleRates[version == 0 ? 0 : version == 2 ? 1
                                                                     : 2][rateIndex];
    header.samples    = header.mpeg1 ? 1152 : 576;
    header.stereo     = (fourth >> 6U) != 3;
    header.crc        = (second & 1U) == 0;
    header.length     = (header.mpeg1 ? 144U : 72U) * header.bitrate * 1000U / header.sampleRate + ((third >> 1U) & 1U);
    return header;
}

std::string_view xingHeaderOf(std::span<const std::byte> frame, const FrameHeader& header)
{
    const std::size_t sideInfo = header.mpeg1 ? (header.stereo ? 32 : 17) : (header.stereo ? 17 : 9);
    const std::size_t offset   = 4 + (header.crc ? 2 : 0) + sideInfo;
    if (frame.size() >= offset + 4)
    {
        const std::string_view tag(reinterpret_cast<const char*>(frame.data()) + offset, 4);
        if (tag == "Xing")
        {
            return "Xing";
        }
        if (tag == "Info")
        {
            return "Info";
        }
    }
    return {};
}

bool hasBytes(std::span<const std::byte> bytes, std::size_t offset, std::string_view text)
{
    return bytes.size() - offset >= text.size() && std::memcmp(bytes.data() + offset, text.data(), text.size()) == 0;
}

std::expected<std::size_t, std::string> id3v2Size(std::span<const std::byte> bytes)
{
    if (!hasBytes(bytes, 0, "ID3"))
    {
        return std::size_t{ 0 };
    }
    // Version and revision bytes, flags, then a size of four 7 bit bytes that excludes the 10 byte header.
    bool        valid = bytes.size() >= 10 && std::to_integer<unsigned>(bytes[3]) != 0xFF && std::to_integer<unsigned>(bytes[4]) != 0xFF;
    std::size_t size  = 0;
    for (std::size_t index = 6; valid && index < 10; ++index)
    {
        const auto part = std::to_integer<std::size_t>(bytes[index]);
        valid           = part < 0x80;
        size            = size << 7U | part;
    }
    if (!valid)
    {
        return std::unexpected(std::string("has an ID3v2 tag with a damaged header"));
    }
    const bool        footer = (std::to_integer<unsigned>(bytes[5]) & 0x10U) != 0;
    const std::size_t total  = 10 + size + (footer ? 10 : 0);
    if (total > bytes.size())
    {
        return std::unexpected(std::string("has an ID3v2 tag that runs past the end of the file"));
    }
    // A footer is the identifier "3DI" and a copy of the header's version, flags and size.
    if (footer && (!hasBytes(bytes, total - 10, "3DI") || std::memcmp(bytes.data() + total - 7, bytes.data() + 3, 7) != 0))
    {
        return std::unexpected(std::string("has an ID3v2 tag with a damaged footer"));
    }
    return total;
}

std::string musicLimitText(const CivilizationMusicStream& stream, const CivilizationLimits& limits)
{
    const auto& format   = stream.format;
    const bool  constant = format.bitrateKbit != 0;
    const auto  limit    = CivilizationMusicSizeLimit(limits);
    const auto  allowed  = constant ? limit * 8 / format.bitrateKbit : limit * format.durationMs / stream.audioBytes;
    const auto  rate     = constant ? std::format("{} kbit/s", format.bitrateKbit) : std::format("its average of {} kbit/s", stream.audioBytes * 8 / format.durationMs);
    return std::format("{} bytes, which allows {} ms at {}", limit, allowed, rate);
}

std::string bitrateText(const CivilizationMusicFormat& format)
{
    return format.bitrateKbit != 0 ? std::format("{} kbit/s", format.bitrateKbit) : std::string("a variable bitrate");
}

} // namespace

std::expected<CivilizationMusicStream, std::string> ReadCivilizationMusic(std::span<const std::byte> mp3, bool allowTags)
{
    const auto leading = id3v2Size(mp3);
    if (!leading)
    {
        return std::unexpected(leading.error());
    }
    if (!allowTags && *leading != 0)
    {
        return std::unexpected(std::string("has an ID3v2 tag, which must be removed"));
    }
    CivilizationMusicStream stream;
    stream.audioOffset = *leading;
    const auto audio   = mp3.subspan(*leading);

    auto&                      format = stream.format;
    std::optional<FrameHeader> firstFrame;
    std::uint64_t              units    = 0;
    bool                       trailing = false;
    std::size_t                offset   = 0;
    while (offset < audio.size())
    {
        const auto header = readFrameHeader(audio, offset);
        if (!header)
        {
            if (audio.size() - offset == 128 && hasBytes(audio, offset, "TAG"))
            {
                trailing = true;
                break;
            }
            return std::unexpected(std::format("has no Layer 3 frame at byte {} ({})", stream.audioOffset + offset, header.error()));
        }
        if (header->length > audio.size() - offset)
        {
            return std::unexpected(std::format("ends inside the frame at byte {}", stream.audioOffset + offset));
        }
        if (!firstFrame)
        {
            firstFrame         = *header;
            format.sampleRate  = header->sampleRate;
            format.stereo      = header->stereo;
            format.bitrateKbit = header->bitrate;
            format.xingHeader  = xingHeaderOf(audio.subspan(offset, header->length), *header);
        }
        format.mixed |= header->sampleRate != firstFrame->sampleRate || header->stereo != firstFrame->stereo;
        if (header->bitrate != firstFrame->bitrate)
        {
            format.bitrateKbit = 0;
        }
        units += std::uint64_t{ header->samples } * (kDurationUnitsPerSecond / header->sampleRate);
        ++format.frames;
        offset += header->length;
    }
    if (trailing && !allowTags)
    {
        return std::unexpected(std::string("has an ID3v1 tag, which must be removed"));
    }
    if (format.frames == 0)
    {
        return std::unexpected(std::string("holds no MPEG audio Layer 3 frames"));
    }
    format.durationMs = (units * 1000 + kDurationUnitsPerSecond / 2) / kDurationUnitsPerSecond;
    stream.audioBytes = offset;
    stream.tagBytes   = *leading + (trailing ? 128 : 0);
    return stream;
}

std::expected<CivilizationLimits, std::string> ParseCivilizationLimits(std::string_view text)
{
    std::string error;
    const auto  table = parseToml(text, error);
    if (!table)
    {
        return std::unexpected("The limits table is " + error + ".");
    }
    if ((*table)["table_version"].value_exact<std::int64_t>() != 1)
    {
        return std::unexpected(std::string("The limits table is not table_version 1."));
    }
    CivilizationLimits limits;
    std::string        fault;
    const auto         fail = [&](std::string_view section, std::string_view key)
    {
        if (fault.empty())
        {
            fault = std::format("The limits table's [{}] {} is {}.", section, key, (*table)[section][key] ? "out of range" : "missing");
        }
    };
    const auto count = [&](std::string_view section, std::string_view key, std::uint64_t maximum)
    {
        const auto value = readCount(*table, section, key, maximum);
        if (!value)
        {
            fail(section, key);
        }
        return value.value_or(0);
    };
    const auto forbidden = (*table)["text"]["forbidden_characters"].value<std::string>();
    if (!forbidden)
    {
        fail("text", "forbidden_characters");
    }
    const auto name   = count("text", "name_limit", 4096);
    const auto line   = count("text", "line_limit", 4096);
    const auto era    = count("text", "era_bonus_limit", 4096);
    const auto cities = count("text", "city_count", 4096);
    const auto size   = count("files", "size_limit", kMaximumFileSizeLimit);
    const auto side   = count("images", "small_side", 4096);
    const auto height = count("images", "large_height", 4096);
    const auto width  = count("images", "large_max_width", 4096);
    const auto music  = count("music", "size_limit", kMaximumFileSizeLimit);
    if (!fault.empty())
    {
        return std::unexpected(fault);
    }
    for (std::size_t index = 0; index < kSlotKeys.size(); ++index)
    {
        const auto file = (*table)["files"][kSlotKeys[index]].value<std::string>();
        if (!file || !packageFileName(*file))
        {
            return std::unexpected(std::format("The limits table names no file for {}.", kSlotKeys[index]));
        }
        limits.imageFiles[index] = *file;
    }
    for (std::size_t index = 0; index < kMusicSlotKeys.size(); ++index)
    {
        const auto file = (*table)["files"][kMusicSlotKeys[index]].value<std::string>();
        if (!file || !packageFileName(*file))
        {
            return std::unexpected(std::format("The limits table names no file for {}.", kMusicSlotKeys[index]));
        }
        limits.musicFiles[index] = *file;
    }
    limits.musicSizeLimit      = music;
    limits.forbiddenCharacters = *forbidden;
    limits.nameLimit           = static_cast<std::size_t>(name);
    limits.lineLimit           = static_cast<std::size_t>(line);
    limits.eraBonusLimit       = static_cast<std::size_t>(era);
    limits.cityCount           = static_cast<std::size_t>(cities);
    limits.fileSizeLimit       = size;
    limits.smallImageSide      = static_cast<std::uint32_t>(side);
    limits.largeImageHeight    = static_cast<std::uint32_t>(height);
    limits.largeImageMaxWidth  = static_cast<std::uint32_t>(width);
    return limits;
}

const CivilizationLimits& ShippedCivilizationLimits()
{
    static const CivilizationLimits limits = ParseCivilizationLimits(kShippedLimits).value_or(CivilizationLimits{});
    return limits;
}

std::string_view CivilizationImageSlotName(CivilizationImageSlot slot)
{
    return kSlotNames[static_cast<std::size_t>(slot)];
}

std::string_view CivilizationMusicSlotName(CivilizationMusicSlot slot)
{
    return kMusicSlotNames[static_cast<std::size_t>(slot)];
}

std::uint64_t CivilizationMusicSizeLimit(const CivilizationLimits& limits)
{
    return std::min(limits.musicSizeLimit, limits.fileSizeLimit);
}

std::expected<CivilizationImageSize, std::string> ReadCivilizationImageSize(std::span<const std::byte> dds)
{
    // Header words after the magic: size 124 at 4, height at 12, width at 16, pixel format size 32 at 76,
    // flags at 80, bit count at 88, then the red, green, blue and alpha masks.
    const bool layout = dds.size() >= kDdsHeaderSize && std::memcmp(dds.data(), "DDS ", 4) == 0 && readU32Le(dds, 4) == 124 &&
                        readU32Le(dds, 76) == 32 && (readU32Le(dds, 80) & kDdsRgbWithAlpha) == kDdsRgbWithAlpha && readU32Le(dds, 88) == 32 &&
                        readU32Le(dds, 92) == 0x00FF0000U && readU32Le(dds, 96) == 0x0000FF00U && readU32Le(dds, 100) == 0x000000FFU &&
                        readU32Le(dds, 104) == 0xFF000000U;
    if (!layout)
    {
        return std::unexpected(std::string("expected an uncompressed 32-bit A8R8G8B8 DDS file"));
    }
    const CivilizationImageSize size{ readU32Le(dds, 16), readU32Le(dds, 12) };
    if (size.width == 0 || size.height == 0 || size.width > kMaximumImageSide || size.height > kMaximumImageSide ||
        dds.size() - kDdsHeaderSize != std::size_t{ size.width } * size.height * 4)
    {
        return std::unexpected(std::string("expected exactly its pixels after the header"));
    }
    return size;
}

CivilizationPackageReport ValidateCivilizationPackage(const std::filesystem::path& folder, const CivilizationLimits& limits)
{
    CivilizationPackageReport report;
    for (const auto& file : limits.imageFiles)
    {
        if (!packageFileName(file))
        {
            report.problems.push_back(std::format("{}: the limits name a file that is not a plain file name in the package", file));
        }
    }
    for (const auto& file : limits.musicFiles)
    {
        if (!packageFileName(file))
        {
            report.problems.push_back(std::format("{}: the limits name a file that is not a plain file name in the package", file));
        }
    }
    if (!report.problems.empty())
    {
        return report;
    }
    std::error_code error;
    if (!std::filesystem::is_directory(std::filesystem::symlink_status(folder, error)) || error)
    {
        report.problems.emplace_back("The package is not a folder.");
        return report;
    }
    if (const auto definition = checkManifest(folder, limits, report))
    {
        report.definition = *definition;
        const auto bytes  = readPackageFile(folder, *definition, limits.fileSizeLimit);
        if (!bytes)
        {
            report.problems.push_back(std::format("{}: {}", *definition, bytes.error()));
        }
        else
        {
            checkDefinition(*definition, textOf(*bytes), limits, report);
        }
    }
    for (const auto slot : kCivilizationImageSlots)
    {
        const auto& file  = limits.imageFiles[static_cast<std::size_t>(slot)];
        const auto  bytes = readPackageFile(folder, file, limits.fileSizeLimit);
        if (!bytes)
        {
            report.problems.push_back(std::format("{}: {}", file, bytes.error()));
            continue;
        }
        const auto size = ReadCivilizationImageSize(*bytes);
        if (!size)
        {
            report.problems.push_back(std::format("{}: {}", file, size.error()));
            continue;
        }
        if (!sizeFits(slot, size->width, size->height, limits))
        {
            report.problems.push_back(std::format("{}: is {} by {}, expected {}", file, size->width, size->height, sizeRule(slot, limits)));
            continue;
        }
        report.images.push_back({ slot, file, size->width, size->height, bytes->size() });
    }
    std::array<bool, 2> present{};
    std::array<bool, 2> unreadable{};
    for (const auto slot : kCivilizationMusicSlots)
    {
        const auto      index = static_cast<std::size_t>(slot);
        std::error_code status;
        const auto      type = std::filesystem::symlink_status(folder / limits.musicFiles[index], status).type();
        if (type == std::filesystem::file_type::not_found)
        {
            continue;
        }
        if (status || type == std::filesystem::file_type::none)
        {
            report.problems.push_back(std::format("{}: cannot be examined", limits.musicFiles[index]));
            unreadable[index] = true;
            continue;
        }
        present[index] = true;
    }
    for (const auto slot : kCivilizationMusicSlots)
    {
        if (!present[static_cast<std::size_t>(slot)])
        {
            continue;
        }
        const auto& file = limits.musicFiles[static_cast<std::size_t>(slot)];
        if (slot == CivilizationMusicSlot::GreetShort && !present[0] && !unreadable[0])
        {
            report.problems.push_back(std::format("{}: the game ignores {} without {}", file, file, limits.musicFiles[0]));
        }
        const auto bytes = readPackageFile(folder, file, limits.fileSizeLimit);
        if (!bytes)
        {
            report.problems.push_back(std::format("{}: {}", file, bytes.error()));
            continue;
        }
        const auto stream = ReadCivilizationMusic(*bytes, false);
        if (!stream)
        {
            report.problems.push_back(std::format("{}: {}", file, stream.error()));
            continue;
        }
        if (bytes->size() > CivilizationMusicSizeLimit(limits))
        {
            report.problems.push_back(std::format("{}: is {} bytes, over the limit of {}", file, bytes->size(), musicLimitText(*stream, limits)));
            continue;
        }
        report.music.push_back({ slot, file, bytes->size(), stream->format });
    }
    return report;
}

namespace
{

struct Canvas
{
    std::uint32_t          width  = 0;
    std::uint32_t          height = 0;
    std::vector<std::byte> rgba8;

    void fill(std::uint32_t x, std::uint32_t y, std::uint32_t w, std::uint32_t h, std::uint32_t rgb)
    {
        for (std::uint32_t row = y; row < y + h; ++row)
        {
            for (std::uint32_t column = x; column < x + w; ++column)
            {
                auto* pixel = rgba8.data() + (std::size_t{ row } * width + column) * 4;
                pixel[0]    = static_cast<std::byte>(rgb >> 16 & 0xFFU);
                pixel[1]    = static_cast<std::byte>(rgb >> 8 & 0xFFU);
                pixel[2]    = static_cast<std::byte>(rgb & 0xFFU);
                pixel[3]    = std::byte{ 0xFF };
            }
        }
    }

    void blend(std::uint32_t x, std::uint32_t y, std::span<const std::byte> dds, CivilizationImageSize size)
    {
        for (std::uint32_t row = 0; row < size.height; ++row)
        {
            for (std::uint32_t column = 0; column < size.width; ++column)
            {
                const auto* source = dds.data() + kDdsHeaderSize + (std::size_t{ row } * size.width + column) * 4;
                auto*       pixel  = rgba8.data() + (std::size_t{ y + row } * width + x + column) * 4;
                const auto  alpha  = std::to_integer<std::uint32_t>(source[3]);
                for (std::size_t channel = 0; channel < 3; ++channel)
                {
                    // The file stores blue, green, red.
                    const auto over  = std::to_integer<std::uint32_t>(source[2 - channel]);
                    const auto under = std::to_integer<std::uint32_t>(pixel[channel]);
                    pixel[channel]   = static_cast<std::byte>((over * alpha + under * (255 - alpha) + 127) / 255);
                }
            }
        }
    }
};

void appendPng(void* context, void* data, int size)
{
    auto&      png   = *static_cast<std::vector<std::byte>*>(context);
    const auto bytes = std::span(static_cast<const std::byte*>(data), static_cast<std::size_t>(size));
    png.insert(png.end(), bytes.begin(), bytes.end());
}

} // namespace

std::expected<CivilizationPreview, std::vector<std::string>>
RenderCivilizationPreview(const std::filesystem::path& folder, const CivilizationLimits& limits)
{
    auto report = ValidateCivilizationPackage(folder, limits);
    if (!report.problems.empty())
    {
        return std::unexpected(std::move(report.problems));
    }
    constexpr std::uint32_t kGap   = 16;
    constexpr std::uint32_t kSheet = 0x303038;
    constexpr std::uint32_t kDark  = 0x101014;
    constexpr std::uint32_t kLight = 0xE8E8E8;
    const auto              side   = limits.smallImageSide;
    const auto              gridX  = kGap + limits.largeImageMaxWidth + kGap;
    CivilizationPreview     preview;
    preview.width                               = gridX + 3 * side + 3 * kGap;
    preview.height                              = 2 * kGap + std::max(limits.largeImageHeight, 2 * side + kGap);
    constexpr std::uint64_t kMaximumSheetPixels = 16ULL * 1024 * 1024;
    if (std::uint64_t{ preview.width } * preview.height > kMaximumSheetPixels)
    {
        return std::unexpected(std::vector{ std::string("The limits table allows images too large to preview.") });
    }
    Canvas canvas{ preview.width, preview.height, std::vector<std::byte>(std::size_t{ preview.width } * preview.height * 4) };
    canvas.fill(0, 0, preview.width, preview.height, kSheet);

    const std::array<std::pair<std::string_view, std::uint32_t>, 3> backgrounds = { { { "dark", kDark }, { "light", kLight }, { "team", report.colour } } };
    for (const auto slot : kCivilizationImageSlots)
    {
        const auto& file  = limits.imageFiles[static_cast<std::size_t>(slot)];
        const auto  bytes = readPackageFile(folder, file, limits.fileSizeLimit);
        const auto  size  = bytes ? ReadCivilizationImageSize(*bytes) : std::unexpected(bytes.error());
        if (!size || !sizeFits(slot, size->width, size->height, limits))
        {
            return std::unexpected(std::vector{ std::format("{}: changed while it was read", file) });
        }
        if (slot == CivilizationImageSlot::LeaderLarge)
        {
            canvas.fill(kGap, kGap, limits.largeImageMaxWidth, limits.largeImageHeight, kDark);
            canvas.blend(kGap, kGap, *bytes, *size);
            preview.regions.push_back({ slot, "dark", kGap, kGap, limits.largeImageMaxWidth, limits.largeImageHeight });
            continue;
        }
        const auto y = kGap + (slot == CivilizationImageSlot::Leader ? side + kGap : 0);
        for (std::uint32_t index = 0; index < backgrounds.size(); ++index)
        {
            const auto x = gridX + index * (side + kGap);
            canvas.fill(x, y, side, side, backgrounds[index].second);
            canvas.blend(x, y, *bytes, *size);
            preview.regions.push_back({ slot, backgrounds[index].first, x, y, side, side });
        }
    }
    if (stbi_write_png_to_func(appendPng, &preview.png, static_cast<int>(preview.width), static_cast<int>(preview.height), 4, canvas.rgba8.data(), static_cast<int>(preview.width * 4)) == 0)
    {
        return std::unexpected(std::vector{ std::string("The preview could not be encoded.") });
    }
    return preview;
}

std::expected<EncodedCivilizationImage, std::string>
EncodeCivilizationImage(std::span<const std::byte> png, CivilizationImageSlot slot, const CivilizationLimits& limits)
{
    const auto image = ImportTexture(png, TextureSourceKind::Png);
    if (!image)
    {
        return std::unexpected(std::string(TextureImportErrorMessage(image.error())));
    }
    if (!sizeFits(slot, image->width, image->height, limits))
    {
        return std::unexpected(std::format("The image is {} by {}. The {} slot takes {}.", image->width, image->height, CivilizationImageSlotName(slot), sizeRule(slot, limits)));
    }
    if (image->width > kMaximumImageSide || image->height > kMaximumImageSide)
    {
        return std::unexpected(std::format("The image is over {} pixels on a side.", kMaximumImageSide));
    }
    const auto pixelBytes = std::size_t{ image->width } * image->height * 4;
    if (image->rgba8.size() != pixelBytes || kDdsHeaderSize + pixelBytes > limits.fileSizeLimit)
    {
        return std::unexpected(std::format("The image does not fit a file of {} bytes.", limits.fileSizeLimit));
    }
    EncodedCivilizationImage encoded{ image->width, image->height, std::vector<std::byte>(kDdsHeaderSize + pixelBytes) };
    auto&                    dds = encoded.dds;
    std::memcpy(dds.data(), "DDS ", 4);
    writeU32Le(dds, 4, 124);
    // Caps, height, width, pixel format and linear size.
    writeU32Le(dds, 8, 0x81007);
    writeU32Le(dds, 12, image->height);
    writeU32Le(dds, 16, image->width);
    writeU32Le(dds, 20, static_cast<std::uint32_t>(pixelBytes));
    writeU32Le(dds, 76, 32);
    writeU32Le(dds, 80, kDdsRgbWithAlpha);
    writeU32Le(dds, 88, 32);
    writeU32Le(dds, 92, 0x00FF0000U);
    writeU32Le(dds, 96, 0x0000FF00U);
    writeU32Le(dds, 100, 0x000000FFU);
    writeU32Le(dds, 104, 0xFF000000U);
    writeU32Le(dds, 108, 0x1000);
    for (std::size_t offset = 0; offset < pixelBytes; offset += 4)
    {
        dds[kDdsHeaderSize + offset]     = image->rgba8[offset + 2];
        dds[kDdsHeaderSize + offset + 1] = image->rgba8[offset + 1];
        dds[kDdsHeaderSize + offset + 2] = image->rgba8[offset];
        dds[kDdsHeaderSize + offset + 3] = image->rgba8[offset + 3];
    }
    return encoded;
}

std::expected<EncodedCivilizationMusic, std::string> EncodeCivilizationMusic(std::span<const std::byte> mp3, const CivilizationLimits& limits)
{
    const auto stream = ReadCivilizationMusic(mp3, true);
    if (!stream)
    {
        return std::unexpected("The MP3 " + stream.error() + ".");
    }
    if (stream->audioBytes > CivilizationMusicSizeLimit(limits))
    {
        return std::unexpected(std::format("The MP3 frames are {} bytes. The limit is {}.", stream->audioBytes, musicLimitText(*stream, limits)));
    }
    EncodedCivilizationMusic encoded;
    const auto&              format = stream->format;
    encoded.format                  = format;
    encoded.tagBytes                = stream->tagBytes;
    const auto frames               = mp3.subspan(stream->audioOffset, stream->audioBytes);
    encoded.frames.assign(frames.begin(), frames.end());
    if (format.mixed || format.sampleRate != kGameMusicSampleRate || !format.stereo || format.bitrateKbit != kGameMusicBitrateKbit)
    {
        encoded.notes.push_back(std::format("The game's own greeting music is 22050 Hz stereo at 64 kbit/s. This file is {} Hz {} at {}.", format.sampleRate, format.stereo ? "stereo" : "mono", bitrateText(format)));
    }
    if (format.mixed)
    {
        encoded.notes.emplace_back("The frames differ in sample rate or channel mode, and the values reported are the first frame's.");
    }
    if (!format.xingHeader.empty())
    {
        encoded.notes.push_back(std::format("The first frame carries its {} header, which is kept.", format.xingHeader));
    }
    return encoded;
}

std::expected<CivilizationTemplate, std::string> MakeCivilizationTemplate(std::string_view id, const CivilizationLimits& limits)
{
    if (!packageId(id))
    {
        return std::unexpected(std::string("The id must be 1 to 63 lowercase letters, digits and single hyphens, with no hyphen at either end."));
    }
    CivilizationTemplate result;
    result.manifest = std::format("manifest_version = 2\n"
                                  "\n"
                                  "[mod]\n"
                                  "id = \"{0}\"\n"
                                  "name = \"{0}\"\n"
                                  "version = \"1.0\"\n"
                                  "author = \"\"\n"
                                  "description = \"\"\n"
                                  "\n"
                                  "[content]\n"
                                  "kind = \"{1}\"\n"
                                  "definition = \"{2}\"\n",
                                  id,
                                  kContentKind,
                                  kCivilizationDefinitionFile);
    auto& text      = result.definition;
    text            = std::format("# A custom civilization. The folder also holds three uncompressed 32-bit\n"
                                  "# A8R8G8B8 DDS images with a clear background:\n"
                                  "#   {}  {} by {}, the civilization symbol\n"
                                  "#   {}  {} by {}, the leader portrait\n"
                                  "#   {}  {} high and up to {} wide, the selection screen portrait\n"
                                  "# It may also hold greeting music, MPEG audio Layer 3 frames with no tag, up to {} bytes:\n"
                                  "#   {}  the greeting music, and {}  a short one the game ignores without it\n"
                                  "# Text is printable ASCII with none of \"{}\".\n"
                                  "\n"
                                  "# The people, as the game names a civilization. Up to {} characters.\n"
                                  "civilization = \"Civilization\"\n"
                                  "leader = \"Leader\"\n"
                                  "# Team colour, \"#RRGGBB\".\n"
                                  "colour = \"#808080\"\n"
                                  "\n"
                                  "# Exactly {}, the capital first.\n"
                                  "cities = [\n",
                                  limits.imageFiles[0],
                                  limits.smallImageSide,
                                  limits.smallImageSide,
                                  limits.imageFiles[1],
                                  limits.smallImageSide,
                                  limits.smallImageSide,
                                  limits.imageFiles[2],
                                  limits.largeImageHeight,
                                  limits.largeImageMaxWidth,
                                  CivilizationMusicSizeLimit(limits),
                                  limits.musicFiles[0],
                                  limits.musicFiles[1],
                                  limits.forbiddenCharacters,
                                  limits.nameLimit,
                                  limits.cityCount);
    for (std::size_t index = 0; index < limits.cityCount; ++index)
    {
        text += std::format("    \"City {}\",\n", index + 1);
    }
    text += std::format("]\n"
                        "\n"
                        "# Selection screen lines, up to {} characters each; either may be empty.\n"
                        "starting_bonus = \"\"\n"
                        "special_units = \"\"\n"
                        "\n"
                        "# One line per era, up to {} characters.\n"
                        "[era_bonuses]\n",
                        limits.lineLimit,
                        limits.eraBonusLimit);
    for (const auto key : kEraKeys)
    {
        text += std::format("{} = \"None\"\n", key);
    }
    return result;
}

} // namespace rerevved::tools
