#include "civilization_package.h"
#include "cli/content_commands.h"
#include "texture_import.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace
{

using namespace rerevved::tools;

int failures = 0;

void expect(bool condition, std::string_view message)
{
    if (!condition)
    {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

struct Result
{
    int         exitCode = 0;
    std::string out;
    std::string err;
};

Result run(std::initializer_list<std::string> arguments)
{
    const std::vector<std::string_view> views(arguments.begin(), arguments.end());
    std::ostringstream                  out;
    std::ostringstream                  err;
    const int                           exitCode = RunContentCommand(views, out, err);
    return { exitCode, out.str(), err.str() };
}

void appendU32Be(std::vector<std::byte>& bytes, std::uint32_t value)
{
    for (int shift = 24; shift >= 0; shift -= 8)
    {
        bytes.push_back(static_cast<std::byte>((value >> shift) & 0xFFU));
    }
}

void appendChunk(std::vector<std::byte>& bytes, std::string_view type, std::span<const std::byte> payload)
{
    appendU32Be(bytes, static_cast<std::uint32_t>(payload.size()));
    const auto start = bytes.size();
    for (const auto ch : type)
    {
        bytes.push_back(static_cast<std::byte>(ch));
    }
    bytes.insert(bytes.end(), payload.begin(), payload.end());
    std::uint32_t crc = 0xFFFFFFFFU;
    for (auto at = start; at < bytes.size(); ++at)
    {
        crc ^= std::to_integer<std::uint32_t>(bytes[at]);
        for (unsigned bit = 0; bit < 8; ++bit)
        {
            crc = (crc >> 1U) ^ ((crc & 1U) != 0 ? 0xEDB88320U : 0U);
        }
    }
    appendU32Be(bytes, ~crc);
}

// An 8 bit RGBA PNG in stored deflate blocks. The pixel at x, y is red x, green y, blue 7, alpha x + y.
std::vector<std::byte> makePng(std::uint32_t width, std::uint32_t height)
{
    std::vector<std::byte> raw;
    for (std::uint32_t y = 0; y < height; ++y)
    {
        raw.push_back(std::byte{ 0 });
        for (std::uint32_t x = 0; x < width; ++x)
        {
            raw.insert(raw.end(), { static_cast<std::byte>(x & 0xFFU), static_cast<std::byte>(y & 0xFFU), std::byte{ 7 }, static_cast<std::byte>((x + y) & 0xFFU) });
        }
    }
    std::vector<std::byte> zlib{ std::byte{ 0x78 }, std::byte{ 0x01 } };
    std::uint32_t          a = 1;
    std::uint32_t          b = 0;
    for (std::size_t offset = 0; offset < raw.size();)
    {
        const auto length = std::min<std::size_t>(65535, raw.size() - offset);
        zlib.push_back(static_cast<std::byte>(offset + length == raw.size() ? 1 : 0));
        zlib.push_back(static_cast<std::byte>(length & 0xFFU));
        zlib.push_back(static_cast<std::byte>(length >> 8U));
        zlib.push_back(static_cast<std::byte>(~length & 0xFFU));
        zlib.push_back(static_cast<std::byte>((~length >> 8U) & 0xFFU));
        for (std::size_t index = 0; index < length; ++index)
        {
            a = (a + std::to_integer<std::uint32_t>(raw[offset + index])) % 65521U;
            b = (b + a) % 65521U;
            zlib.push_back(raw[offset + index]);
        }
        offset += length;
    }
    appendU32Be(zlib, (b << 16U) | a);

    std::vector<std::byte> png{ std::byte{ 137 }, std::byte{ 80 }, std::byte{ 78 }, std::byte{ 71 }, std::byte{ 13 }, std::byte{ 10 }, std::byte{ 26 }, std::byte{ 10 } };
    std::vector<std::byte> header;
    appendU32Be(header, width);
    appendU32Be(header, height);
    header.insert(header.end(), { std::byte{ 8 }, std::byte{ 6 }, std::byte{ 0 }, std::byte{ 0 }, std::byte{ 0 } });
    appendChunk(png, "IHDR", header);
    appendChunk(png, "IDAT", zlib);
    appendChunk(png, "IEND", {});
    return png;
}

void writeFile(const std::filesystem::path& path, std::span<const std::byte> bytes)
{
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void writeText(const std::filesystem::path& path, std::string_view text)
{
    writeFile(path, std::as_bytes(std::span(text)));
}

std::vector<std::byte> readFile(const std::filesystem::path& path)
{
    std::ifstream     input(path, std::ios::binary);
    const std::string text{ std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>() };
    const auto        bytes = std::as_bytes(std::span(text));
    return { bytes.begin(), bytes.end() };
}

std::uint32_t readU32Le(std::span<const std::byte> bytes, std::size_t offset)
{
    std::uint32_t value = 0;
    for (unsigned shift = 0; shift < 32; shift += 8)
    {
        value |= std::to_integer<std::uint32_t>(bytes[offset + shift / 8]) << shift;
    }
    return value;
}

constexpr std::string_view kLimits = "table_version = 1\n"
                                     "[text]\n"
                                     "forbidden_characters = \"@%\"\n"
                                     "name_limit = 6\n"
                                     "line_limit = 120\n"
                                     "era_bonus_limit = 80\n"
                                     "city_count = 16\n"
                                     "[files]\n"
                                     "size_limit = 1048576\n"
                                     "icon = \"icon.dds\"\n"
                                     "leader = \"leader.dds\"\n"
                                     "leader_large = \"leader_large.dds\"\n"
                                     "music = \"music.mp3\"\n"
                                     "music_short = \"music_short.mp3\"\n"
                                     "[images]\n"
                                     "small_side = 128\n"
                                     "large_height = 348\n"
                                     "large_max_width = 512\n"
                                     "[music]\n"
                                     "size_limit = 71136\n";

// MPEG-2 Layer 3 at 22050 Hz, stereo, 64 kbit/s, no padding: a 208 byte frame of a header and zeros.
std::vector<std::byte> gameFrames(std::size_t count)
{
    std::vector<std::byte> frames(count * 208);
    for (std::size_t index = 0; index < count; ++index)
    {
        frames[index * 208]     = std::byte{ 0xFF };
        frames[index * 208 + 1] = std::byte{ 0xF3 };
        frames[index * 208 + 2] = std::byte{ 0x80 };
    }
    return frames;
}

void append(std::vector<std::byte>& bytes, const std::vector<std::byte>& more)
{
    bytes.insert(bytes.end(), more.begin(), more.end());
}

std::vector<std::byte> id3v2Tag()
{
    std::vector<std::byte> tag(30);
    const std::string_view start = "ID3";
    for (std::size_t index = 0; index < start.size(); ++index)
    {
        tag[index] = static_cast<std::byte>(start[index]);
    }
    tag[3] = std::byte{ 3 };
    tag[9] = std::byte{ 20 };
    return tag;
}

std::vector<std::byte> id3v1Tag()
{
    std::vector<std::byte> tag(128);
    tag[0] = static_cast<std::byte>('T');
    tag[1] = static_cast<std::byte>('A');
    tag[2] = static_cast<std::byte>('G');
    return tag;
}

void testLimits()
{
    const auto& limits = ShippedCivilizationLimits();
    expect(limits.forbiddenCharacters == "@%" && limits.nameLimit == 63 && limits.lineLimit == 120 && limits.eraBonusLimit == 80 && limits.cityCount == 16,
           "the built-in table holds the text limits");
    expect(limits.fileSizeLimit == 1048576 && limits.smallImageSide == 128 && limits.largeImageHeight == 348 && limits.largeImageMaxWidth == 512,
           "the built-in table holds the file and image limits");
    expect(limits.imageFiles[0] == "icon.dds" && limits.imageFiles[1] == "leader.dds" && limits.imageFiles[2] == "leader_large.dds", "the built-in table names the three images");
    expect(limits.musicSizeLimit == 71136 && limits.musicFiles[0] == "music.mp3" && limits.musicFiles[1] == "music_short.mp3", "the built-in table holds the music limit and files");

    const auto other = ParseCivilizationLimits(kLimits);
    expect(other.has_value() && other->nameLimit == 6, "another table is read");
    std::string text(kLimits);
    text.replace(text.find("table_version = 1"), 17, "table_version = 2");
    const auto newer = ParseCivilizationLimits(text);
    expect(!newer && newer.error() == "The limits table is not table_version 1.", "a table of another version is refused");
    text = kLimits;
    text.erase(text.find("large_height = 348\n"), 19);
    const auto partial = ParseCivilizationLimits(text);
    expect(!partial && partial.error() == "The limits table's [images] large_height is missing.", "a table without a limit is refused, naming it");
    text = kLimits;
    text.erase(text.find("[music]\nsize_limit = 71136\n"), 27);
    const auto noMusic = ParseCivilizationLimits(text);
    expect(!noMusic && noMusic.error() == "The limits table's [music] size_limit is missing.", "a table without the music limit is refused, naming it");
    text = kLimits;
    text.replace(text.find("large_height = 348"), 18, "large_height = 0");
    const auto outOfRange = ParseCivilizationLimits(text);
    expect(!outOfRange && outOfRange.error() == "The limits table's [images] large_height is out of range.", "a limit out of range is named");

    auto escaping          = ShippedCivilizationLimits();
    escaping.imageFiles[1] = "..\\outside.dds";
    escaping.musicFiles[0] = "sub/music.mp3";
    const auto refused     = ValidateCivilizationPackage(std::filesystem::path("unused"), escaping);
    expect(refused.problems.size() == 2 && refused.problems[0].starts_with("..\\outside.dds: the limits name a file") && refused.problems[1].starts_with("sub/music.mp3: the limits name a file"),
           "limits that name a file outside the package folder are refused");
}

void testCommands(const std::filesystem::path& scratch)
{
    const auto      token = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto      root  = scratch / ("rerevved-civilization-test-" + std::to_string(token));
    std::error_code error;
    expect(std::filesystem::create_directory(root, error) && !error, "create the owned civilization test directory");
    const auto rootText = root.string();
    const auto package  = root / "northmen";

    const auto usage = run({ "civilization" });
    expect(usage.exitCode == kContentExitUsage && usage.out.empty() && usage.err.starts_with("Usage: rerevved-asset-cli civilization <command> ...\n"), "civilization alone prints its usage");
    const auto badId = run({ "civilization", "new", "North Men", rootText });
    expect(badId.exitCode == kContentExitFailure && badId.out.empty() &&
               badId.err == "The id must be 1 to 63 lowercase letters, digits and single hyphens, with no hyphen at either end.\n" && std::filesystem::is_empty(root),
           "new refuses an id the game would refuse and writes nothing");

    const auto made = run({ "civilization", "new", "northmen", rootText });
    expect(made.exitCode == kContentExitSuccess && made.err.empty() &&
               made.out == "{\"id\":\"northmen\",\"folder\":\"northmen\",\"files\":[\"mod.toml\",\"civilization.toml\"],\"missingImages\":[\n"
                           "{\"slot\":\"icon\",\"file\":\"icon.dds\",\"width\":128,\"height\":128},\n"
                           "{\"slot\":\"leader\",\"file\":\"leader.dds\",\"width\":128,\"height\":128},\n"
                           "{\"slot\":\"leader-large\",\"file\":\"leader_large.dds\",\"height\":348,\"maximumWidth\":512}\n"
                           "]}\n",
           "new writes a package and lists the images it still needs");
    const auto manifest = readFile(package / "mod.toml");
    const auto again    = run({ "civilization", "new", "northmen", rootText });
    expect(again.exitCode == kContentExitFailure && again.out.empty() && again.err == "Could not create the folder northmen. It must be new, inside a folder that exists.\n" &&
               readFile(package / "mod.toml") == manifest,
           "new refuses a folder that exists and leaves it alone");

    const auto packageText = package.string();
    const auto bare        = run({ "civilization", "validate", packageText });
    expect(bare.exitCode == kContentExitFailure && bare.out.empty() &&
               bare.err == "icon.dds: is not a file in the package\nleader.dds: is not a file in the package\nleader_large.dds: is not a file in the package\n",
           "a new package lacks only its images");

    const auto small  = root / "small.png";
    const auto large  = root / "large.png";
    const auto short_ = root / "short.png";
    const auto wide   = root / "wide.png";
    writeFile(small, makePng(128, 128));
    writeFile(large, makePng(512, 348));
    writeFile(short_, makePng(300, 296));
    writeFile(wide, makePng(513, 348));

    const auto icon = run({ "civilization", "image", small.string(), "--slot", "icon", (package / "icon.dds").string() });
    expect(icon.exitCode == kContentExitSuccess && icon.err.empty() &&
               icon.out == "{\"slot\":\"icon\",\"source\":\"small.png\",\"file\":\"icon.dds\",\"width\":128,\"height\":128,\"bytes\":65664}\n",
           "image writes the icon and reports it");
    const auto dds = readFile(package / "icon.dds");
    expect(dds.size() == 65664 && readU32Le(dds, 0) == 0x20534444 && readU32Le(dds, 4) == 124 && readU32Le(dds, 8) == 0x81007 && readU32Le(dds, 12) == 128 &&
               readU32Le(dds, 16) == 128 && readU32Le(dds, 20) == 65536 && readU32Le(dds, 76) == 32 && readU32Le(dds, 80) == 0x41 && readU32Le(dds, 88) == 32 &&
               readU32Le(dds, 92) == 0x00FF0000 && readU32Le(dds, 96) == 0x0000FF00 && readU32Le(dds, 100) == 0x000000FF && readU32Le(dds, 104) == 0xFF000000 &&
               readU32Le(dds, 108) == 0x1000,
           "the image is an uncompressed A8R8G8B8 DDS file with a linear size");
    // The pixel at x 3, y 2 is stored blue, green, red, alpha.
    expect(dds.size() == 65664 && readU32Le(dds, 128 + (2 * 128 + 3) * 4) == 0x05030207, "pixels keep their place with red and blue exchanged");

    const auto replaced = run({ "civilization", "image", small.string(), "--slot", "icon", (package / "icon.dds").string() });
    expect(replaced.exitCode == kContentExitFailure && replaced.out.empty() && replaced.err == "Could not create icon.dds. The destination must be a new file.\n" &&
               readFile(package / "icon.dds") == dds,
           "image never replaces a file");
    const auto wrongSlot = run({ "civilization", "image", small.string(), "--slot", "leader-large", (package / "leader_large.dds").string() });
    expect(wrongSlot.exitCode == kContentExitFailure && wrongSlot.err == "The image is 128 by 128. The leader-large slot takes a height of 348 and a width up to 512.\n" &&
               !std::filesystem::exists(package / "leader_large.dds"),
           "image refuses a size the slot does not take and writes nothing");
    const auto tooShort = run({ "civilization", "image", short_.string(), "--slot", "leader-large", (package / "leader_large.dds").string() });
    const auto tooWide  = run({ "civilization", "image", wide.string(), "--slot", "leader-large", (package / "leader_large.dds").string() });
    expect(tooShort.exitCode == kContentExitFailure && tooWide.exitCode == kContentExitFailure &&
               tooWide.err == "The image is 513 by 348. The leader-large slot takes a height of 348 and a width up to 512.\n",
           "the large portrait must be 348 high and no wider than 512");
    const auto unknownSlot = run({ "civilization", "image", small.string(), "--slot", "banner", (root / "banner.dds").string() });
    expect(unknownSlot.exitCode == kContentExitUsage && !std::filesystem::exists(root / "banner.dds"), "an unknown slot is a usage error");
    const auto notPng = run({ "civilization", "image", (package / "mod.toml").string(), "--slot", "leader", (package / "leader.dds").string() });
    expect(notPng.exitCode == kContentExitFailure && notPng.out.empty() && !notPng.err.empty() && !std::filesystem::exists(package / "leader.dds"), "image refuses a file that is not a PNG");

    expect(run({ "civilization", "image", small.string(), "--slot", "leader", (package / "leader.dds").string() }).exitCode == kContentExitSuccess, "image writes the small portrait");
    expect(run({ "civilization", "image", large.string(), "--slot", "leader-large", (package / "leader_large.dds").string() }).exitCode == kContentExitSuccess,
           "image writes the widest large portrait");

    const auto valid = run({ "civilization", "validate", packageText });
    expect(valid.exitCode == kContentExitSuccess && valid.err.empty() &&
               valid.out == "{\"folder\":\"northmen\",\"valid\":true,\"id\":\"northmen\",\"definition\":\"civilization.toml\",\"civilization\":\"Civilization\",\"leader\":\"Leader\",\"images\":[\n"
                            "{\"slot\":\"icon\",\"file\":\"icon.dds\",\"width\":128,\"height\":128,\"bytes\":65664},\n"
                            "{\"slot\":\"leader\",\"file\":\"leader.dds\",\"width\":128,\"height\":128,\"bytes\":65664},\n"
                            "{\"slot\":\"leader-large\",\"file\":\"leader_large.dds\",\"width\":512,\"height\":348,\"bytes\":712832}\n"
                            "],\"music\":[]}\n",
           "a package made by new and image is valid");

    const auto definition = readFile(package / "civilization.toml");
    expect(std::string_view(reinterpret_cast<const char*>(definition.data()), definition.size())
               .contains("#   music.mp3  the greeting music, and music_short.mp3  a short one the game ignores without it\n"),
           "new lists the optional music files in the definition comment");

    const auto frames = gameFrames(3);
    writeFile(package / "music_short.mp3", frames);
    const auto shortAlone = run({ "civilization", "validate", packageText });
    expect(shortAlone.exitCode == kContentExitFailure && shortAlone.out.empty() && shortAlone.err == "music_short.mp3: the game ignores music_short.mp3 without music.mp3\n",
           "validate refuses the short music without the music");
    writeFile(package / "music.mp3", frames);
    const auto withMusic = run({ "civilization", "validate", packageText });
    expect(withMusic.exitCode == kContentExitSuccess && withMusic.err.empty() &&
               withMusic.out.ends_with("],\"music\":[\n"
                                       "{\"slot\":\"greet\",\"file\":\"music.mp3\",\"bytes\":624,\"frames\":3,\"sampleRate\":22050,\"channelMode\":\"stereo\",\"bitrateKbit\":64,\"durationMs\":78,\"mixed\":false},\n"
                                       "{\"slot\":\"greet-short\",\"file\":\"music_short.mp3\",\"bytes\":624,\"frames\":3,\"sampleRate\":22050,\"channelMode\":\"stereo\",\"bitrateKbit\":64,\"durationMs\":78,\"mixed\":false}\n"
                                       "]}\n"),
           "validate reports each music file");
    auto tagged = id3v2Tag();
    append(tagged, frames);
    std::filesystem::remove(package / "music.mp3", error);
    writeFile(package / "music.mp3", tagged);
    const auto oversize = gameFrames(343);
    std::filesystem::remove(package / "music_short.mp3", error);
    writeFile(package / "music_short.mp3", oversize);
    const auto musicFaults = run({ "civilization", "validate", packageText });
    expect(musicFaults.exitCode == kContentExitFailure && musicFaults.out.empty() &&
               musicFaults.err == "music.mp3: has an ID3v2 tag, which must be removed\n"
                                  "music_short.mp3: is 71344 bytes, over the limit of 71136 bytes, which allows 8892 ms at 64 kbit/s\n",
           "validate refuses a tag and a file over the limit");
    std::filesystem::remove(package / "music_short.mp3", error);

    auto withV1 = frames;
    append(withV1, id3v1Tag());
    std::filesystem::remove(package / "music.mp3", error);
    writeFile(package / "music.mp3", withV1);
    const auto v1Fault = run({ "civilization", "validate", packageText });
    expect(v1Fault.exitCode == kContentExitFailure && v1Fault.err == "music.mp3: has an ID3v1 tag, which must be removed\n", "validate refuses a trailing ID3v1 tag");
    auto tagLike           = frames;
    tagLike[624 - 128]     = static_cast<std::byte>('T');
    tagLike[624 - 128 + 1] = static_cast<std::byte>('A');
    tagLike[624 - 128 + 2] = static_cast<std::byte>('G');
    std::filesystem::remove(package / "music.mp3", error);
    writeFile(package / "music.mp3", tagLike);
    expect(run({ "civilization", "validate", packageText }).exitCode == kContentExitSuccess, "validate accepts a last frame that holds TAG where an ID3v1 tag would start");

    auto                   mixedFrames = gameFrames(1);
    std::vector<std::byte> mixedSecond(192);
    mixedSecond[0] = std::byte{ 0xFF };
    mixedSecond[1] = std::byte{ 0xF3 };
    mixedSecond[2] = std::byte{ 0x84 };
    append(mixedFrames, mixedSecond);
    std::filesystem::remove(package / "music.mp3", error);
    writeFile(package / "music.mp3", mixedFrames);
    const auto mixed = run({ "civilization", "validate", packageText });
    expect(mixed.exitCode == kContentExitSuccess && mixed.out.ends_with("\"durationMs\":50,\"mixed\":true}\n]}\n"), "validate says when frames differ in sample rate");

    std::string smallFileTable(kLimits);
    smallFileTable.replace(smallFileTable.find("name_limit = 6\n"), 15, "name_limit = 63\n");
    smallFileTable.replace(smallFileTable.find("size_limit = 1048576"), 20, "size_limit = 720000");
    smallFileTable.replace(smallFileTable.find("size_limit = 71136"), 18, "size_limit = 800000");
    const auto tableFile = root / "files.toml";
    writeText(tableFile, smallFileTable);
    const auto bigSource = root / "big.mp3";
    auto       big       = id3v2Tag();
    append(big, gameFrames(3461));
    writeFile(bigSource, big);
    std::filesystem::remove(package / "music.mp3", error);
    const auto bigAudio = run({ "civilization", "audio", bigSource.string(), "--slot", "greet", (package / "music.mp3").string(), "--limits", tableFile.string() });
    expect(bigAudio.exitCode == kContentExitSuccess && bigAudio.out.contains("\"bytes\":719888,\"limit\":720000,"), "audio applies the smaller of the music limit and the file limit");
    const auto bigValid = run({ "civilization", "validate", packageText, "--limits", tableFile.string() });
    expect(bigValid.exitCode == kContentExitSuccess && bigValid.out.contains("\"file\":\"music.mp3\",\"bytes\":719888,"), "validate accepts what audio wrote under the same table");
    auto bigger = gameFrames(3462);
    writeFile(bigSource, bigger);
    std::filesystem::remove(package / "music.mp3", error);
    const auto tooBig = run({ "civilization", "audio", bigSource.string(), "--slot", "greet", (package / "music.mp3").string(), "--limits", tableFile.string() });
    expect(tooBig.exitCode == kContentExitFailure && tooBig.err == "The MP3 frames are 720096 bytes. The limit is 720000 bytes, which allows 90000 ms at 64 kbit/s.\n" && !std::filesystem::exists(package / "music.mp3"),
           "audio refuses a file over the smaller limit");
    std::filesystem::remove(bigSource, error);
    std::filesystem::remove(tableFile, error);

    const auto sheet    = root / "sheet.png";
    const auto preview  = run({ "civilization", "preview", packageText, sheet.string() });
    const auto sheetPng = readFile(sheet);
    expect(preview.exitCode == kContentExitSuccess && preview.err.empty() &&
               preview.out == "{\"folder\":\"northmen\",\"file\":\"sheet.png\",\"width\":976,\"height\":380,\"bytes\":" + std::to_string(sheetPng.size()) +
                                  ",\"regions\":[\n"
                                  "{\"slot\":\"icon\",\"background\":\"dark\",\"x\":544,\"y\":16,\"width\":128,\"height\":128},\n"
                                  "{\"slot\":\"icon\",\"background\":\"light\",\"x\":688,\"y\":16,\"width\":128,\"height\":128},\n"
                                  "{\"slot\":\"icon\",\"background\":\"team\",\"x\":832,\"y\":16,\"width\":128,\"height\":128},\n"
                                  "{\"slot\":\"leader\",\"background\":\"dark\",\"x\":544,\"y\":160,\"width\":128,\"height\":128},\n"
                                  "{\"slot\":\"leader\",\"background\":\"light\",\"x\":688,\"y\":160,\"width\":128,\"height\":128},\n"
                                  "{\"slot\":\"leader\",\"background\":\"team\",\"x\":832,\"y\":160,\"width\":128,\"height\":128},\n"
                                  "{\"slot\":\"leader-large\",\"background\":\"dark\",\"x\":16,\"y\":16,\"width\":512,\"height\":348}\n"
                                  "]}\n",
           "preview writes the sheet and reports where each image is");
    const auto decoded = ImportTexture(sheetPng, TextureSourceKind::Png);
    const auto pixelAt = [&](std::uint32_t x, std::uint32_t y)
    {
        return decoded && decoded->width == 976 && decoded->height == 380 ? readU32Le(decoded->rgba8, (std::size_t{ y } * 976 + x) * 4) : 0U;
    };
    // The source pixel at 0, 0 is clear, and the one at 127, 127 is red 127, green 127, blue 7 at alpha 254.
    expect(pixelAt(0, 0) == 0xFF383030 && pixelAt(832, 16) == 0xFF808080 && pixelAt(688, 160) == 0xFFE8E8E8 && pixelAt(16, 16) == 0xFF141010,
           "a clear pixel shows the sheet, team, light and dark colours");
    expect(pixelAt(544 + 127, 16 + 127) == 0xFF077F7F && pixelAt(16 + 127, 16 + 127) == 0xFF077F7F, "an opaque pixel shows the image");
    const auto sheetAgain = run({ "civilization", "preview", packageText, sheet.string() });
    expect(sheetAgain.exitCode == kContentExitFailure && sheetAgain.err == "Could not create sheet.png. The destination must be a new file.\n" && readFile(sheet) == sheetPng,
           "preview never replaces a file");
    std::filesystem::remove(sheet, error);

    const auto limitsFile = root / "limits.toml";
    writeText(limitsFile, kLimits);
    const auto stricter = run({ "civilization", "validate", packageText, "--limits", limitsFile.string() });
    expect(stricter.exitCode == kContentExitFailure && stricter.out.empty() &&
               stricter.err == "civilization.toml: civilization: expected 1 to 6 printable ASCII characters, none of \"@%\"\n"
                               "civilization.toml: cities: entry 10: expected 1 to 6 printable ASCII characters, none of \"@%\"\n"
                               "civilization.toml: cities: entry 11: expected 1 to 6 printable ASCII characters, none of \"@%\"\n"
                               "civilization.toml: cities: entry 12: expected 1 to 6 printable ASCII characters, none of \"@%\"\n"
                               "civilization.toml: cities: entry 13: expected 1 to 6 printable ASCII characters, none of \"@%\"\n"
                               "civilization.toml: cities: entry 14: expected 1 to 6 printable ASCII characters, none of \"@%\"\n"
                               "civilization.toml: cities: entry 15: expected 1 to 6 printable ASCII characters, none of \"@%\"\n"
                               "civilization.toml: cities: entry 16: expected 1 to 6 printable ASCII characters, none of \"@%\"\n",
           "validate applies the limits table it is given");

    const std::string name63(63, 'n');
    writeText(package / "civilization.toml", "civilization = \"" + name63 + "\"\n"
                                                                            "leader = \"" +
                                                 name63 + "n\"\n"
                                                          "colour = \"8C1024\"\n"
                                                          "cities = [\"One\"]\n"
                                                          "starting_bonus = \"50% off\"\n"
                                                          "[era_bonuses]\n"
                                                          "ancient = \"A\"\n"
                                                          "medieval = \"\"\n"
                                                          "industrial = \"I\"\n");
    auto trailing = dds;
    trailing.push_back(std::byte{ 0 });
    std::filesystem::remove(package / "leader.dds", error);
    writeFile(package / "leader.dds", trailing);
    const auto faults = run({ "civilization", "validate", packageText + "/" });
    expect(faults.exitCode == kContentExitFailure && faults.out.empty() &&
               faults.err == "civilization.toml: leader: expected 1 to 63 printable ASCII characters, none of \"@%\"\n"
                             "civilization.toml: colour: expected \"#RRGGBB\"\n"
                             "civilization.toml: cities: expected 16 names\n"
                             "civilization.toml: starting_bonus: expected 0 to 120 printable ASCII characters, none of \"@%\"\n"
                             "civilization.toml: era_bonuses.medieval: expected 1 to 80 printable ASCII characters, none of \"@%\"\n"
                             "civilization.toml: era_bonuses.modern: expected a string\n"
                             "leader.dds: expected exactly its pixels after the header\n",
           "validate names every key and file at fault");

    writeText(package / "mod.toml", "manifest_version = 2.0\n[mod]\nid = \"southmen\"\nname = \"\"\nversion = \"1\"\n[content]\nkind = \"unit\"\nart = \"x\"\ndefinition = \"../civilization.toml\"\n");
    const auto badManifest = run({ "civilization", "validate", packageText });
    expect(badManifest.exitCode == kContentExitFailure &&
               badManifest.err.starts_with("mod.toml: manifest_version: expected 2\n"
                                           "mod.toml: [mod].id: \"southmen\" is not the folder name\n"
                                           "mod.toml: [mod].name: expected a name\n"
                                           "mod.toml: [mod].version: expected two numbers as major.minor\n"
                                           "mod.toml: [content].art: the game knows only kind and definition\n"
                                           "mod.toml: [content].kind: expected \"civilization\"\n"
                                           "mod.toml: [content].definition: expected a lowercase file name with one extension\n"
                                           "leader.dds: "),
           "validate names every manifest fault and reads no definition outside the package");
    const auto noSheet = run({ "civilization", "preview", packageText, sheet.string() });
    expect(noSheet.exitCode == kContentExitFailure && noSheet.out.empty() && noSheet.err == badManifest.err && !std::filesystem::exists(sheet),
           "preview of a package with faults names them and writes nothing");
    const auto missing = run({ "civilization", "validate", (root / "nobody").string() });
    expect(missing.exitCode == kContentExitFailure && missing.err == "The package is not a folder.\n", "validate refuses a path that is not a folder");

    for (const auto* name : { "mod.toml", "civilization.toml", "icon.dds", "leader.dds", "leader_large.dds" })
    {
        std::filesystem::remove(package / name, error);
    }
    for (const auto& path : { small, large, short_, wide, limitsFile })
    {
        std::filesystem::remove(path, error);
    }
    expect(std::filesystem::remove(package, error) && !error && std::filesystem::remove(root, error) && !error, "remove only the named civilization test outputs and empty owned directories");
}

void testMusic(const std::filesystem::path& scratch)
{
    const auto      token = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto      root  = scratch / ("rerevved-civilization-music-test-" + std::to_string(token));
    std::error_code error;
    expect(std::filesystem::create_directory(root, error) && !error, "create the owned civilization music test directory");
    const auto source = root / "in.mp3";
    const auto output = root / "out.mp3";
    const auto audio  = [&](std::string_view slot, const std::vector<std::byte>& mp3, std::string_view limitsFile = {})
    {
        std::filesystem::remove(source, error);
        std::filesystem::remove(output, error);
        writeFile(source, mp3);
        return limitsFile.empty() ? run({ "civilization", "audio", source.string(), "--slot", std::string(slot), output.string() })
                                  : run({ "civilization", "audio", source.string(), "--slot", std::string(slot), output.string(), "--limits", std::string(limitsFile) });
    };

    const auto frames = gameFrames(3);
    auto       tagged = id3v2Tag();
    append(tagged, frames);
    append(tagged, id3v1Tag());
    const auto good = audio("greet", tagged);
    expect(good.exitCode == kContentExitSuccess && good.err.empty() &&
               good.out == "{\"slot\":\"greet\",\"source\":\"in.mp3\",\"file\":\"out.mp3\",\"suggestedName\":\"music.mp3\",\"bytes\":624,\"limit\":71136,\"frames\":3,\"sampleRate\":22050,"
                           "\"channelMode\":\"stereo\",\"bitrateKbit\":64,\"durationMs\":78,\"tagBytesRemoved\":158,\"notes\":[]}\n" &&
               readFile(output) == frames && readFile(source) == tagged,
           "audio writes the frames of a tagged MP3, reports them and leaves the source alone");
    const auto shortSlot = audio("greet-short", frames);
    expect(shortSlot.exitCode == kContentExitSuccess && shortSlot.out.contains("\"slot\":\"greet-short\"") && shortSlot.out.contains("\"suggestedName\":\"music_short.mp3\"") &&
               shortSlot.out.contains("\"tagBytesRemoved\":0"),
           "the slot names the suggested file");
    const auto replaced = run({ "civilization", "audio", source.string(), "--slot", "greet", output.string() });
    expect(replaced.exitCode == kContentExitFailure && replaced.out.empty() && replaced.err == "Could not create out.mp3. The destination must be a new file.\n" && readFile(output) == frames,
           "audio never replaces a file");

    std::vector<std::byte> other(417);
    other[0] = std::byte{ 0xFF };
    other[1] = std::byte{ 0xFB };
    other[2] = std::byte{ 0x90 };
    other[3] = std::byte{ 0xC0 };
    for (std::size_t index = 0; index < 4; ++index)
    {
        other[21 + index] = static_cast<std::byte>("Xing"[index]);
    }
    std::vector<std::byte> second(522);
    second[0] = std::byte{ 0xFF };
    second[1] = std::byte{ 0xFB };
    second[2] = std::byte{ 0xA0 };
    second[3] = std::byte{ 0xC0 };
    append(other, second);
    const auto notes = audio("greet", other);
    expect(notes.exitCode == kContentExitSuccess && notes.err.empty() &&
               notes.out == "{\"slot\":\"greet\",\"source\":\"in.mp3\",\"file\":\"out.mp3\",\"suggestedName\":\"music.mp3\",\"bytes\":939,\"limit\":71136,\"frames\":2,\"sampleRate\":44100,"
                            "\"channelMode\":\"mono\",\"bitrateKbit\":\"variable\",\"durationMs\":52,\"tagBytesRemoved\":0,\"notes\":["
                            "\"The game's own greeting music is 22050 Hz stereo at 64 kbit/s. This file is 44100 Hz mono at a variable bitrate.\","
                            "\"The first frame carries its Xing header, which is kept.\"]}\n" &&
               readFile(output) == other,
           "audio notes another format and keeps an Xing header");

    const auto crcFrame = [&](std::size_t at, std::string_view tag)
    {
        auto frame = gameFrames(1);
        frame[1]   = std::byte{ 0xF2 };
        for (std::size_t index = 0; index < tag.size(); ++index)
        {
            frame[at + index] = static_cast<std::byte>(tag[index]);
        }
        return frame;
    };
    const auto withCrc = audio("greet", crcFrame(23, "Info"));
    expect(withCrc.exitCode == kContentExitSuccess && withCrc.out.ends_with("\"notes\":[\"The first frame carries its Info header, which is kept.\"]}\n"),
           "audio finds the Info header after the CRC");
    const auto noCrcOffset = audio("greet", crcFrame(21, "Xing"));
    expect(noCrcOffset.exitCode == kContentExitSuccess && noCrcOffset.out.ends_with("\"notes\":[]}\n"), "audio looks for the header only where the frame puts it");

    // Frames of 22050 and 24000 Hz, and eight frames that sum to 208.98 ms.
    auto                   mixedFrames = gameFrames(1);
    std::vector<std::byte> mixedSecond(192);
    mixedSecond[0] = std::byte{ 0xFF };
    mixedSecond[1] = std::byte{ 0xF3 };
    mixedSecond[2] = std::byte{ 0x84 };
    append(mixedFrames, mixedSecond);
    const auto mixed = audio("greet", mixedFrames);
    expect(mixed.exitCode == kContentExitSuccess && mixed.out.contains("\"frames\":2,\"sampleRate\":22050,") && mixed.out.contains("\"durationMs\":50,") &&
               mixed.out.ends_with("\"notes\":[\"The game's own greeting music is 22050 Hz stereo at 64 kbit/s. This file is 22050 Hz stereo at 64 kbit/s.\","
                                   "\"The frames differ in sample rate or channel mode, and the values reported are the first frame's.\"]}\n"),
           "audio notes frames that differ in sample rate");
    expect(audio("greet", gameFrames(8)).out.contains("\"durationMs\":209,"), "the duration is rounded once over all frames");

    auto tagLike           = frames;
    tagLike[624 - 128]     = static_cast<std::byte>('T');
    tagLike[624 - 128 + 1] = static_cast<std::byte>('A');
    tagLike[624 - 128 + 2] = static_cast<std::byte>('G');
    const auto inFrame     = audio("greet", tagLike);
    expect(inFrame.exitCode == kContentExitSuccess && inFrame.out.contains("\"bytes\":624,") && inFrame.out.contains("\"tagBytesRemoved\":0,") && readFile(output) == tagLike,
           "audio keeps TAG bytes inside a frame");
    auto footed                   = id3v2Tag();
    footed[5]                     = std::byte{ 0x10 };
    const std::string_view footer = "3DI";
    footed.resize(40);
    for (std::size_t index = 0; index < footer.size(); ++index)
    {
        footed[30 + index] = static_cast<std::byte>(footer[index]);
    }
    for (const std::size_t index : { 3U, 4U, 5U, 6U, 7U, 8U, 9U })
    {
        footed[30 + index] = footed[index];
    }
    auto goodFooter = footed;
    append(goodFooter, frames);
    const auto withFooter = audio("greet", goodFooter);
    expect(withFooter.exitCode == kContentExitSuccess && withFooter.out.contains("\"tagBytesRemoved\":40,") && readFile(output) == frames, "audio removes an ID3v2 tag and its footer");
    footed[30] = static_cast<std::byte>('X');
    append(footed, frames);
    const auto badFooter = audio("greet", footed);
    expect(badFooter.exitCode == kContentExitFailure && badFooter.err == "The MP3 has an ID3v2 tag with a damaged footer.\n" && !std::filesystem::exists(output),
           "audio refuses a footer flag without a footer");

    // The limit is 342 frames of 208 bytes and 343 are the first refused.
    const auto atLimit = audio("greet", gameFrames(342));
    expect(atLimit.exitCode == kContentExitSuccess && atLimit.out.contains("\"bytes\":71136,\"limit\":71136,"), "audio accepts a file of exactly the limit");
    const auto overLimit = audio("greet", gameFrames(343));
    expect(overLimit.exitCode == kContentExitFailure && overLimit.out.empty() &&
               overLimit.err == "The MP3 frames are 71344 bytes. The limit is 71136 bytes, which allows 8892 ms at 64 kbit/s.\n" && !std::filesystem::exists(output),
           "audio refuses a file over the limit and writes nothing");
    const auto  limitsFile = root / "limits.toml";
    std::string text(kLimits);
    text.replace(text.find("size_limit = 71136"), 18, "size_limit = 400");
    writeText(limitsFile, text);
    const auto smaller = audio("greet", frames, limitsFile.string());
    expect(smaller.exitCode == kContentExitFailure && smaller.err == "The MP3 frames are 624 bytes. The limit is 400 bytes, which allows 50 ms at 64 kbit/s.\n",
           "audio applies the limits table it is given");
    std::filesystem::remove(limitsFile, error);

    const auto refusal = [&](std::vector<std::byte> mp3, std::string_view message)
    {
        const auto result = audio("greet", mp3);
        expect(result.exitCode == kContentExitFailure && result.out.empty() && result.err == std::string(message) + "\n" && !std::filesystem::exists(output), message);
    };
    auto trailing = frames;
    trailing.resize(trailing.size() + 4);
    refusal(trailing, "The MP3 has no Layer 3 frame at byte 624 (no frame sync).");
    auto truncated = frames;
    truncated.pop_back();
    refusal(truncated, "The MP3 ends inside the frame at byte 416.");
    auto offBoundary = frames;
    offBoundary.push_back(std::byte{ 0 });
    append(offBoundary, id3v1Tag());
    refusal(offBoundary, "The MP3 has no Layer 3 frame at byte 624 (no frame sync).");
    refusal(id3v1Tag(), "The MP3 holds no MPEG audio Layer 3 frames.");
    const auto header = [&](std::size_t index, unsigned value)
    {
        auto changed   = frames;
        changed[index] = static_cast<std::byte>(value);
        return changed;
    };
    refusal(header(2, 0x00), "The MP3 has no Layer 3 frame at byte 0 (free-format bitrate).");
    refusal(header(2, 0xF0), "The MP3 has no Layer 3 frame at byte 0 (reserved bitrate).");
    refusal(header(2, 0x8C), "The MP3 has no Layer 3 frame at byte 0 (reserved sample rate).");
    refusal(header(1, 0xEB), "The MP3 has no Layer 3 frame at byte 0 (reserved version).");
    refusal(header(1, 0xFD), "The MP3 has no Layer 3 frame at byte 0 (not Layer 3).");
    const auto unknownSlot = run({ "civilization", "audio", source.string(), "--slot", "banner", output.string() });
    expect(unknownSlot.exitCode == kContentExitUsage && !std::filesystem::exists(output), "an unknown music slot is a usage error");

    for (const auto& path : { source, output })
    {
        std::filesystem::remove(path, error);
    }
    expect(std::filesystem::remove(root, error) && !error, "remove only the named civilization music test outputs and the empty owned directory");
}

} // namespace

int main(int argc, char** argv)
{
    const auto scratch = argc == 3 && std::string_view(argv[1]) == "--scratch-root"
                             ? std::filesystem::path(argv[2])
                             : std::filesystem::temp_directory_path();
    testLimits();
    testCommands(scratch);
    testMusic(scratch);
    return failures == 0 ? 0 : 1;
}
