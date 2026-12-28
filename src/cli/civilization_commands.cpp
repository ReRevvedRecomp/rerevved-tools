#include "cli/civilization_commands.h"

#include "civilization_package.h"
#include "cli/content_commands.h"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <system_error>
#include <vector>

namespace rerevved::tools
{
namespace
{

constexpr std::uint64_t    kMaximumPngBytes    = 64ULL * 1024 * 1024;
constexpr std::uint64_t    kMaximumMp3Bytes    = 64ULL * 1024 * 1024;
constexpr std::uint64_t    kMaximumLimitsBytes = 64ULL * 1024;
constexpr std::string_view kSlotOption         = "--slot";
constexpr std::string_view kLimitsOption       = "--limits";
constexpr std::string_view kUsage              = "Usage: rerevved-asset-cli civilization <command> ...\n"
                                                 "  new <id> <folder>  Write a new package folder named <id> inside an existing folder.\n"
                                                 "                     It holds mod.toml and civilization.toml with a stand-in for every key.\n"
                                                 "  validate <package folder> [--limits <file>]\n"
                                                 "                     Apply the game's limits to a package folder and report what it holds.\n"
                                                 "  image <png> --slot icon|leader|leader-large <new file> [--limits <file>]\n"
                                                 "                     Write a PNG as the DDS image of a slot, without scaling it.\n"
                                                 "  audio <mp3> --slot greet|greet-short <new file> [--limits <file>]\n"
                                                 "                     Write the MPEG audio Layer 3 frames of an MP3 as the music file of a slot, without re-encoding.\n"
                                                 "  preview <package folder> <new png> [--limits <file>]\n"
                                                 "                     Write a sheet of the package's images over dark, light and team colour panels.\n"
                                                 "--limits reads the limits table of another game version in place of the one built in.\n"
                                                 "Results are JSON on standard output. Sources are only read, and nothing is replaced.\n";

std::string quote(std::string_view text)
{
    return detail::QuoteContentText(text);
}

std::expected<std::vector<std::byte>, std::string> readSource(std::string_view name, std::uint64_t limit)
{
    const std::filesystem::path path(name);
    std::error_code             error;
    const auto                  size = std::filesystem::file_size(path, error);
    std::ifstream               input(path, std::ios::binary);
    if (error || !input)
    {
        return std::unexpected("Could not read " + path.filename().string() + ".");
    }
    if (size > limit)
    {
        return std::unexpected(path.filename().string() + " is over " + std::to_string(limit) + " bytes.");
    }
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (static_cast<std::uint64_t>(input.gcount()) != size)
    {
        return std::unexpected("Could not read " + path.filename().string() + ".");
    }
    return bytes;
}

bool writeNewFile(const std::filesystem::path& path, std::string_view bytes, std::ostream& err)
{
    std::ofstream output(path, std::ios::binary | std::ios::noreplace);
    if (!output)
    {
        err << "Could not create " << path.filename().string() << ". The destination must be a new file.\n";
        return false;
    }
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    output.close();
    if (!output)
    {
        std::error_code error;
        std::filesystem::remove(path, error);
        err << "Could not write " << path.filename().string() << ".\n";
        return false;
    }
    return true;
}

std::optional<CivilizationLimits> chooseLimits(std::optional<std::string_view> file, std::ostream& err)
{
    if (!file)
    {
        return ShippedCivilizationLimits();
    }
    const auto bytes = readSource(*file, kMaximumLimitsBytes);
    if (!bytes)
    {
        err << bytes.error() << '\n';
        return std::nullopt;
    }
    auto limits = ParseCivilizationLimits({ reinterpret_cast<const char*>(bytes->data()), bytes->size() });
    if (!limits)
    {
        err << limits.error() << '\n';
        return std::nullopt;
    }
    return std::move(*limits);
}

void writeSlotSize(CivilizationImageSlot slot, const CivilizationLimits& limits, std::ostream& out)
{
    if (slot == CivilizationImageSlot::LeaderLarge)
    {
        out << "\"height\":" << limits.largeImageHeight << ",\"maximumWidth\":" << limits.largeImageMaxWidth;
    }
    else
    {
        out << "\"width\":" << limits.smallImageSide << ",\"height\":" << limits.smallImageSide;
    }
}

void writeMusicFormat(const CivilizationMusicFormat& format, std::ostream& out)
{
    out << "\"frames\":" << format.frames << ",\"sampleRate\":" << format.sampleRate << ",\"channelMode\":" << (format.stereo ? "\"stereo\"" : "\"mono\"") << ",\"bitrateKbit\":";
    if (format.bitrateKbit == 0)
    {
        out << "\"variable\"";
    }
    else
    {
        out << format.bitrateKbit;
    }
    out << ",\"durationMs\":" << format.durationMs;
}

int newPackage(std::string_view id, std::string_view parent, std::ostream& out, std::ostream& err)
{
    const auto& limits = ShippedCivilizationLimits();
    const auto  text   = MakeCivilizationTemplate(id, limits);
    if (!text)
    {
        err << text.error() << '\n';
        return kContentExitFailure;
    }
    const auto      folder = std::filesystem::path(parent) / id;
    std::error_code error;
    // create_directory makes nothing when the folder exists, and reports that as false.
    if (!std::filesystem::create_directory(folder, error) || error)
    {
        err << "Could not create the folder " << id << ". It must be new, inside a folder that exists.\n";
        return kContentExitFailure;
    }
    if (!writeNewFile(folder / "mod.toml", text->manifest, err) || !writeNewFile(folder / kCivilizationDefinitionFile, text->definition, err))
    {
        std::filesystem::remove(folder / "mod.toml", error);
        std::filesystem::remove(folder, error);
        return kContentExitFailure;
    }
    out << "{\"id\":" << quote(id) << ",\"folder\":" << quote(id) << ",\"files\":[\"mod.toml\"," << quote(kCivilizationDefinitionFile) << "],\"missingImages\":[";
    for (const auto slot : kCivilizationImageSlots)
    {
        out << (slot == CivilizationImageSlot::Icon ? "" : ",") << "\n{\"slot\":" << quote(CivilizationImageSlotName(slot)) << ",\"file\":" << quote(limits.imageFiles[static_cast<std::size_t>(slot)]) << ',';
        writeSlotSize(slot, limits, out);
        out << '}';
    }
    out << "\n]}\n";
    return kContentExitSuccess;
}

std::filesystem::path packagePath(std::string_view folder)
{
    std::error_code error;
    auto            path = std::filesystem::absolute(std::filesystem::path(folder), error).lexically_normal();
    return path.has_filename() ? path : path.parent_path();
}

int validatePackage(std::string_view folder, std::optional<std::string_view> limitsFile, std::ostream& out, std::ostream& err)
{
    const auto limits = chooseLimits(limitsFile, err);
    if (!limits)
    {
        return kContentExitFailure;
    }
    const auto path   = packagePath(folder);
    const auto report = ValidateCivilizationPackage(path, *limits);
    if (!report.problems.empty())
    {
        for (const auto& problem : report.problems)
        {
            err << problem << '\n';
        }
        return kContentExitFailure;
    }
    out << "{\"folder\":" << quote(path.filename().string()) << ",\"valid\":true,\"id\":" << quote(report.id) << ",\"definition\":" << quote(report.definition)
        << ",\"civilization\":" << quote(report.civilization) << ",\"leader\":" << quote(report.leader) << ",\"images\":[";
    for (std::size_t index = 0; index < report.images.size(); ++index)
    {
        const auto& image = report.images[index];
        out << (index == 0 ? "" : ",") << "\n{\"slot\":" << quote(CivilizationImageSlotName(image.slot)) << ",\"file\":" << quote(image.file) << ",\"width\":" << image.width
            << ",\"height\":" << image.height << ",\"bytes\":" << image.bytes << '}';
    }
    out << "\n],\"music\":[";
    for (std::size_t index = 0; index < report.music.size(); ++index)
    {
        const auto& music = report.music[index];
        out << (index == 0 ? "\n" : ",\n") << "{\"slot\":" << quote(CivilizationMusicSlotName(music.slot)) << ",\"file\":" << quote(music.file) << ",\"bytes\":" << music.bytes << ',';
        writeMusicFormat(music.format, out);
        out << ",\"mixed\":" << (music.format.mixed ? "true" : "false") << '}';
    }
    out << (report.music.empty() ? "" : "\n") << "]}\n";
    return kContentExitSuccess;
}

int convertImage(std::string_view source, std::string_view slotName, std::string_view destination, std::optional<std::string_view> limitsFile, std::ostream& out, std::ostream& err)
{
    std::optional<CivilizationImageSlot> slot;
    for (const auto candidate : kCivilizationImageSlots)
    {
        if (CivilizationImageSlotName(candidate) == slotName)
        {
            slot = candidate;
        }
    }
    if (!slot)
    {
        err << kUsage;
        return kContentExitUsage;
    }
    const auto limits = chooseLimits(limitsFile, err);
    if (!limits)
    {
        return kContentExitFailure;
    }
    const auto png = readSource(source, kMaximumPngBytes);
    if (!png)
    {
        err << png.error() << '\n';
        return kContentExitFailure;
    }
    const auto encoded = EncodeCivilizationImage(*png, *slot, *limits);
    if (!encoded)
    {
        err << encoded.error() << '\n';
        return kContentExitFailure;
    }
    const std::filesystem::path path(destination);
    if (!writeNewFile(path, { reinterpret_cast<const char*>(encoded->dds.data()), encoded->dds.size() }, err))
    {
        return kContentExitFailure;
    }
    out << "{\"slot\":" << quote(slotName) << ",\"source\":" << quote(std::filesystem::path(source).filename().string()) << ",\"file\":" << quote(path.filename().string())
        << ",\"width\":" << encoded->width << ",\"height\":" << encoded->height << ",\"bytes\":" << encoded->dds.size() << "}\n";
    return kContentExitSuccess;
}

int convertAudio(std::string_view source, std::string_view slotName, std::string_view destination, std::optional<std::string_view> limitsFile, std::ostream& out, std::ostream& err)
{
    std::optional<CivilizationMusicSlot> slot;
    for (const auto candidate : kCivilizationMusicSlots)
    {
        if (CivilizationMusicSlotName(candidate) == slotName)
        {
            slot = candidate;
        }
    }
    if (!slot)
    {
        err << kUsage;
        return kContentExitUsage;
    }
    const auto limits = chooseLimits(limitsFile, err);
    if (!limits)
    {
        return kContentExitFailure;
    }
    const auto mp3 = readSource(source, kMaximumMp3Bytes);
    if (!mp3)
    {
        err << mp3.error() << '\n';
        return kContentExitFailure;
    }
    const auto encoded = EncodeCivilizationMusic(*mp3, *limits);
    if (!encoded)
    {
        err << encoded.error() << '\n';
        return kContentExitFailure;
    }
    const std::filesystem::path path(destination);
    if (!writeNewFile(path, { reinterpret_cast<const char*>(encoded->frames.data()), encoded->frames.size() }, err))
    {
        return kContentExitFailure;
    }
    out << "{\"slot\":" << quote(slotName) << ",\"source\":" << quote(std::filesystem::path(source).filename().string()) << ",\"file\":" << quote(path.filename().string())
        << ",\"suggestedName\":" << quote(limits->musicFiles[static_cast<std::size_t>(*slot)]) << ",\"bytes\":" << encoded->frames.size() << ",\"limit\":" << CivilizationMusicSizeLimit(*limits) << ',';
    writeMusicFormat(encoded->format, out);
    out << ",\"tagBytesRemoved\":" << encoded->tagBytes << ",\"notes\":[";
    for (std::size_t index = 0; index < encoded->notes.size(); ++index)
    {
        out << (index == 0 ? "" : ",") << quote(encoded->notes[index]);
    }
    out << "]}\n";
    return kContentExitSuccess;
}

int previewPackage(std::string_view folder, std::string_view destination, std::optional<std::string_view> limitsFile, std::ostream& out, std::ostream& err)
{
    const auto limits = chooseLimits(limitsFile, err);
    if (!limits)
    {
        return kContentExitFailure;
    }
    const auto package = packagePath(folder);
    const auto preview = RenderCivilizationPreview(package, *limits);
    if (!preview)
    {
        for (const auto& problem : preview.error())
        {
            err << problem << '\n';
        }
        return kContentExitFailure;
    }
    const std::filesystem::path path(destination);
    if (!writeNewFile(path, { reinterpret_cast<const char*>(preview->png.data()), preview->png.size() }, err))
    {
        return kContentExitFailure;
    }
    out << "{\"folder\":" << quote(package.filename().string()) << ",\"file\":" << quote(path.filename().string()) << ",\"width\":" << preview->width << ",\"height\":"
        << preview->height << ",\"bytes\":" << preview->png.size() << ",\"regions\":[";
    for (std::size_t index = 0; index < preview->regions.size(); ++index)
    {
        const auto& region = preview->regions[index];
        out << (index == 0 ? "" : ",") << "\n{\"slot\":" << quote(CivilizationImageSlotName(region.slot)) << ",\"background\":" << quote(region.background) << ",\"x\":" << region.x
            << ",\"y\":" << region.y << ",\"width\":" << region.width << ",\"height\":" << region.height << '}';
    }
    out << "\n]}\n";
    return kContentExitSuccess;
}

} // namespace

int RunCivilizationCommand(std::span<const std::string_view> arguments, std::ostream& out, std::ostream& err)
{
    std::vector<std::string_view>   positional;
    std::optional<std::string_view> slot;
    std::optional<std::string_view> limits;
    bool                            malformed = false;
    for (std::size_t index = 0; index < arguments.size(); ++index)
    {
        const bool isSlot = arguments[index] == kSlotOption;
        if (!isSlot && arguments[index] != kLimitsOption)
        {
            positional.push_back(arguments[index]);
            continue;
        }
        auto& option = isSlot ? slot : limits;
        if (option || index + 1 == arguments.size())
        {
            malformed = true;
            break;
        }
        option = arguments[++index];
    }
    if (!malformed && positional.size() == 3 && positional[0] == "new" && !slot && !limits)
    {
        return newPackage(positional[1], positional[2], out, err);
    }
    if (!malformed && positional.size() == 2 && positional[0] == "validate" && !slot)
    {
        return validatePackage(positional[1], limits, out, err);
    }
    if (!malformed && positional.size() == 3 && positional[0] == "image" && slot)
    {
        return convertImage(positional[1], *slot, positional[2], limits, out, err);
    }
    if (!malformed && positional.size() == 3 && positional[0] == "audio" && slot)
    {
        return convertAudio(positional[1], *slot, positional[2], limits, out, err);
    }
    if (!malformed && positional.size() == 3 && positional[0] == "preview" && !slot)
    {
        return previewPackage(positional[1], positional[2], limits, out, err);
    }
    err << kUsage;
    return kContentExitUsage;
}

} // namespace rerevved::tools
