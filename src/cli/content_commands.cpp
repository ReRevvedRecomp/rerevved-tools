#include "cli/content_commands.h"

#include "cli/civilization_commands.h"
#include "core/publish_folder.h"

#include "asset_manifest.h"
#include "dds_document.h"
#include "fpk_table.h"
#include "gr2_document.h"
#include "gr2_pose.h"
#include "gr2_writer.h"
#include "leader_figure.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <ostream>
#include <string>
#include <unordered_map>
#include <vector>

#include <stb_image_write.h>

namespace rerevved::tools
{
namespace
{

constexpr std::uint32_t    kMaximumEntries           = 1U << 20;
constexpr std::uint64_t    kMaximumTableBytes        = 64ULL * 1024 * 1024;
constexpr std::string_view kManifestSuffix           = ".xml";
constexpr std::string_view kStringDatabase           = "stringdatabase.gsd";
constexpr std::string_view kValuesOption             = "--values";
constexpr std::size_t      kMaximumMeshTextBytes     = 16 * 1024 * 1024;
constexpr std::size_t      kMaximumPoseTextBytes     = 16 * 1024 * 1024;
constexpr std::size_t      kMaximumTriangleTextBytes = 16 * 1024 * 1024;
constexpr std::uint64_t    kMaximumTextureBytes      = 32ULL * 1024 * 1024;
constexpr std::string_view kUsage                    = "Usage: rerevved-asset-cli <command> <archive> ...\n"
                                                       "  entries <archive>  List the entries of an FPK version 6 archive.\n"
                                                       "  leaders <archive>  List the asset manifests of a leader archive and the files they name.\n"
                                                       "  skeleton <archive> <entry> [<string archive>]\n"
                                                       "                     Describe the skeletons of a GR2 entry.\n"
                                                       "  clip <archive> <entry> [<string archive>] [--values]\n"
                                                       "                     Describe the animations and tracks of a GR2 entry.\n"
                                                       "                     --values adds every knot and control value.\n"
                                                       "  mesh <archive> <entry> [<string archive>] [--values]\n"
                                                       "                     Describe the meshes of a GR2 entry.\n"
                                                       "                     --values adds every position, normal, texture coordinate and index.\n"
                                                       "  pose <archive> <model entry> <clip entry> <seconds> [<string archive>]\n"
                                                       "                     Place the bones of a model at a time in a clip.\n"
                                                       "  store <archive> <entry> <new file> [<string archive>]\n"
                                                       "                     Write a GR2 entry to a new file with its sections stored uncompressed.\n"
                                                       "                     With a string archive the new file also holds its own strings.\n"
                                                       "  piece <archive> <entry> <string archive> <mesh.obj> <new file> [<from>=<to> ...]\n"
                                                       "                     Write a rigid GR2 piece: the entry with the mesh of an OBJ file in place of its own.\n"
                                                       "                     Each from=to pair renames the strings whose file name is from.\n"
                                                       "  swap <archive> <entry> <string archive> <mesh> <mesh.obj> <new file>\n"
                                                       "                     Write a GR2 model with its weighted mesh of that name swapped for an OBJ mesh.\n"
                                                       "                     Each g line of the OBJ file names the bone its faces follow.\n"
                                                       "  animate <archive> <model entry> <clip entry> <string archive> <poses.json> <new file>\n"
                                                       "                     Write a GR2 clip whose position and orientation tracks follow the world or local matrices of a poses file.\n"
                                                       "                     The clip entry is the template, and the model entry gives the skeleton.\n"
                                                       "  hide <archive> <model entry> <mesh> <triangles.json> <string archive> <new file>\n"
                                                       "                     Write a GR2 model with the listed triangles of a mesh made degenerate, so the game draws nothing for them.\n"
                                                       "                     The triangles file is a JSON array of triangle numbers in the order that mesh lists them.\n"
                                                       "  obj <archive> <entry> <string archive> <new file.obj>\n"
                                                       "                     Write the meshes of a GR2 entry as a Wavefront OBJ file, with a material file beside it.\n"
                                                       "  png <archive> <entry> <new file.png>\n"
                                                       "                     Write the first level of a DDS entry as a PNG file.\n"
                                                       "  figure <figure.toml> <new folder>\n"
                                                       "                     Build a leader figure from a skinned glTF binary: the model, its manifest, DXT textures from PNG files, and dlc.fpk.\n"
                                                       "                     An [[animation]] row with clip = \"<glTF animation>\" also writes that animation as its own GR2 clip file.\n"
                                                       "  civilization <command> ...\n"
                                                       "                     Make and check a custom civilization package. Run it alone for its commands.\n"
                                                       "A string archive holds stringdatabase.gsd, which names the strings of a GR2 entry.\n"
                                                       "Results are JSON on standard output. Sources are only read, and no command replaces a file.\n";

char foldAscii(char ch)
{
    return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch;
}

std::string foldAscii(std::string_view text)
{
    std::string folded(text);
    for (char& ch : folded)
    {
        ch = foldAscii(ch);
    }
    return folded;
}

// Bytes outside printable ASCII become \u00XX escapes of the byte value. No text encoding is implied.
std::string quote(std::string_view text)
{
    constexpr std::string_view digits = "0123456789ABCDEF";
    std::string                quoted = "\"";
    for (const char ch : text)
    {
        const auto byte = static_cast<unsigned char>(ch);
        if (ch == '"' || ch == '\\')
        {
            quoted += '\\';
            quoted += ch;
        }
        else if (byte < 0x20 || byte > 0x7E)
        {
            quoted += "\\u00";
            quoted += digits[byte >> 4U];
            quoted += digits[byte & 0xFU];
        }
        else
        {
            quoted += ch;
        }
    }
    quoted += '"';
    return quoted;
}

std::expected<std::vector<FpkTableEntry>, std::string> readTable(std::string_view archive)
{
    std::uint64_t budget = kMaximumTableBytes;
    return ReadFpkTable(std::filesystem::path(archive), kMaximumEntries, &budget);
}

int listEntries(std::string_view archive, std::ostream& out, std::ostream& err)
{
    const auto table = readTable(archive);
    if (!table)
    {
        err << table.error() << '\n';
        return kContentExitFailure;
    }
    out << "{\"archive\":" << quote(std::filesystem::path(archive).filename().string()) << ",\"entryCount\":" << table->size() << ",\"entries\":[";
    for (std::size_t index = 0; index < table->size(); ++index)
    {
        const auto& entry = (*table)[index];
        out << (index == 0 ? "" : ",") << "\n{\"index\":" << index << ",\"name\":" << quote(entry.name) << ",\"offset\":" << entry.offset << ",\"size\":" << entry.size << '}';
    }
    out << "\n]}\n";
    return kContentExitSuccess;
}

void writeElement(const AssetManifestElement& element, const std::unordered_map<std::string, const FpkTableEntry*>& byFoldedName, std::ostream& out)
{
    out << "{\"element\":" << quote(element.name) << ",\"attributes\":{";
    for (std::size_t index = 0; index < element.attributes.size(); ++index)
    {
        out << (index == 0 ? "" : ",") << quote(element.attributes[index].name) << ':' << quote(element.attributes[index].value);
    }
    out << '}';
    if (const auto* file = FindAssetManifestAttribute(element, "file"))
    {
        const auto found = byFoldedName.find(foldAscii(*file));
        out << ",\"inArchive\":" << (found == byFoldedName.end() ? "false" : "true");
        if (found != byFoldedName.end())
        {
            out << ",\"entrySize\":" << found->second->size;
        }
    }
    out << '}';
}

int listLeaders(std::string_view archive, std::ostream& out, std::ostream& err)
{
    const auto table = readTable(archive);
    if (!table)
    {
        err << table.error() << '\n';
        return kContentExitFailure;
    }
    // The first entry of a folded name wins. The game's own name matching is not established.
    std::unordered_map<std::string, const FpkTableEntry*> byFoldedName;
    for (const auto& entry : *table)
    {
        byFoldedName.try_emplace(foldAscii(entry.name), &entry);
    }

    out << "{\"archive\":" << quote(std::filesystem::path(archive).filename().string()) << ",\"manifests\":[";
    bool first = true;
    for (const auto& entry : *table)
    {
        if (entry.name.size() < kManifestSuffix.size() || foldAscii(std::string_view(entry.name).substr(entry.name.size() - kManifestSuffix.size())) != kManifestSuffix)
        {
            continue;
        }
        out << (first ? "" : ",") << "\n{\"manifest\":" << quote(entry.name);
        first            = false;
        const auto bytes = ReadFpkTableEntry(entry, kAssetManifestMaximumBytes);
        if (!bytes)
        {
            out << ",\"error\":" << quote(bytes.error()) << '}';
            continue;
        }
        const auto manifest = ParseAssetManifest(*bytes);
        if (!manifest)
        {
            out << ",\"error\":" << quote(AssetManifestErrorMessage(manifest.error())) << '}';
            continue;
        }
        out << ",\"elements\":[";
        for (std::size_t index = 0; index < manifest->elements.size(); ++index)
        {
            out << (index == 0 ? "" : ",") << "\n ";
            writeElement(manifest->elements[index], byFoldedName, out);
        }
        out << "\n]}";
    }
    out << "\n]}\n";
    return kContentExitSuccess;
}

std::expected<std::vector<std::byte>, std::string> readEntry(std::string_view archive, std::string_view name)
{
    const auto table = readTable(archive);
    if (!table)
    {
        return std::unexpected(table.error());
    }
    const auto folded = foldAscii(name);
    for (const auto& entry : *table)
    {
        if (foldAscii(entry.name) == folded)
        {
            return ReadFpkTableEntry(entry, kGr2MaximumFileBytes);
        }
    }
    return std::unexpected(std::format("{} has no entry named {}.", std::filesystem::path(archive).filename().string(), name));
}

std::expected<Gr2StringDatabase, std::string> readDatabase(std::string_view stringArchive)
{
    const auto bytes = readEntry(stringArchive, kStringDatabase);
    if (!bytes)
    {
        return std::unexpected(bytes.error());
    }
    auto parsed = ParseGr2StringDatabase(*bytes);
    if (!parsed)
    {
        return std::unexpected(std::format("{}: {}", kStringDatabase, Gr2ErrorMessage(parsed.error())));
    }
    return std::move(*parsed);
}

std::expected<Gr2Document, std::string> readDocument(std::string_view archive, std::string_view entry, std::optional<std::string_view> stringArchive)
{
    std::optional<Gr2StringDatabase> database;
    if (stringArchive)
    {
        auto read = readDatabase(*stringArchive);
        if (!read)
        {
            return std::unexpected(read.error());
        }
        database = std::move(*read);
    }
    const auto bytes = readEntry(archive, entry);
    if (!bytes)
    {
        return std::unexpected(bytes.error());
    }
    auto document = ParseGr2Document(*bytes, database ? &*database : nullptr);
    if (!document)
    {
        return std::unexpected(std::format("{}: {}", entry, Gr2ErrorMessage(document.error())));
    }
    return std::move(*document);
}

void writeNumbers(std::span<const float> values, std::size_t perRow, std::ostream& out)
{
    out << '[';
    for (std::size_t index = 0; index < values.size(); ++index)
    {
        if (perRow != 0 && index % perRow == 0)
        {
            out << (index == 0 ? "[" : "],[");
        }
        else if (index != 0)
        {
            out << ',';
        }
        out << std::format("{}", values[index]);
    }
    out << (perRow != 0 && !values.empty() ? "]]" : "]");
}

void writeHeader(std::string_view archive, std::string_view entry, const Gr2Document& document, std::ostream& out)
{
    out << "{\"archive\":" << quote(std::filesystem::path(archive).filename().string()) << ",\"entry\":" << quote(entry) << ",\"fromFileName\":" << quote(document.fromFileName);
}

int describeSkeleton(std::string_view archive, std::string_view entry, std::optional<std::string_view> stringArchive, std::ostream& out, std::ostream& err)
{
    const auto document = readDocument(archive, entry, stringArchive);
    if (!document)
    {
        err << document.error() << '\n';
        return kContentExitFailure;
    }
    writeHeader(archive, entry, *document, out);
    out << ",\"skeletons\":[";
    for (std::size_t index = 0; index < document->skeletons.size(); ++index)
    {
        const auto& skeleton = document->skeletons[index];
        out << (index == 0 ? "" : ",") << "\n{\"name\":" << quote(skeleton.name) << ",\"lodType\":" << skeleton.lodType << ",\"boneCount\":" << skeleton.bones.size() << ",\"bones\":[";
        for (std::size_t bone = 0; bone < skeleton.bones.size(); ++bone)
        {
            const auto& item = skeleton.bones[bone];
            out << (bone == 0 ? "" : ",") << "\n {\"index\":" << bone << ",\"name\":" << quote(item.name) << ",\"parent\":" << item.parentIndex << ",\"flags\":" << item.transform.flags << ",\"lodError\":" << item.lodError << ",\"position\":";
            writeNumbers(item.transform.position, 0, out);
            out << ",\"orientation\":";
            writeNumbers(item.transform.orientation, 0, out);
            out << ",\"scaleShear\":";
            writeNumbers(item.transform.scaleShear, 0, out);
            out << ",\"inverseWorld\":";
            writeNumbers(item.inverseWorld, 0, out);
            out << '}';
        }
        out << "\n]}";
    }
    out << "\n]}\n";
    return kContentExitSuccess;
}

int describeMesh(std::string_view archive, std::string_view entry, std::optional<std::string_view> stringArchive, bool values, std::ostream& out, std::ostream& err)
{
    const auto document = readDocument(archive, entry, stringArchive);
    if (!document)
    {
        err << document.error() << '\n';
        return kContentExitFailure;
    }
    writeHeader(archive, entry, *document, out);
    out << ",\"meshes\":[";
    for (std::size_t index = 0; index < document->meshes.size(); ++index)
    {
        const auto&          mesh = document->meshes[index];
        std::array<float, 3> minimum{};
        std::array<float, 3> maximum{};
        for (std::size_t vertex = 0; vertex < mesh.positions.size(); ++vertex)
        {
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                minimum[axis] = vertex == 0 ? mesh.positions[vertex][axis] : std::min(minimum[axis], mesh.positions[vertex][axis]);
                maximum[axis] = vertex == 0 ? mesh.positions[vertex][axis] : std::max(maximum[axis], mesh.positions[vertex][axis]);
            }
        }
        out << (index == 0 ? "" : ",") << "\n{\"name\":" << quote(mesh.name) << ",\"vertexCount\":" << mesh.positions.size() << ",\"triangleCount\":" << mesh.indices.size() / 3 << ",\"weighted\":" << (mesh.boneWeights.empty() ? "false" : "true")
            << ",\"minimum\":";
        writeNumbers(minimum, 0, out);
        out << ",\"maximum\":";
        writeNumbers(maximum, 0, out);
        out << ",\"boneBindings\":[";
        for (std::size_t binding = 0; binding < mesh.boneBindings.size(); ++binding)
        {
            out << (binding == 0 ? "" : ",") << quote(mesh.boneBindings[binding]);
        }
        out << "],\"hasNormals\":" << (mesh.normals.empty() ? "false" : "true") << ",\"hasTextureCoordinates\":" << (mesh.textureCoordinates.empty() ? "false" : "true") << ",\"materials\":[";
        for (std::size_t material = 0; material < mesh.materials.size(); ++material)
        {
            const auto& item = mesh.materials[material];
            out << (material == 0 ? "" : ",") << "{\"name\":" << quote(item.name) << ",\"texture\":" << quote(Gr2FileNameOf(item.textureSource)) << ",\"textureSource\":" << quote(item.textureSource) << '}';
        }
        out << "],\"groups\":[";
        for (std::size_t group = 0; group < mesh.groups.size(); ++group)
        {
            const auto& item = mesh.groups[group];
            out << (group == 0 ? "" : ",") << "{\"material\":" << item.material << ",\"firstTriangle\":" << item.firstTriangle << ",\"triangleCount\":" << item.triangleCount << '}';
        }
        out << ']';
        if (values)
        {
            const auto rows = [&](std::string_view name, const auto& items)
            {
                std::vector<float> cells;
                for (const auto& item : items)
                {
                    cells.insert(cells.end(), item.begin(), item.end());
                }
                out << ",\"" << name << "\":";
                writeNumbers(cells, items.empty() ? 0 : items[0].size(), out);
            };
            rows("normals", mesh.normals);
            rows("textureCoordinates", mesh.textureCoordinates);
            std::vector<float> positions;
            for (const auto& position : mesh.positions)
            {
                positions.insert(positions.end(), position.begin(), position.end());
            }
            out << ",\"positions\":";
            writeNumbers(positions, 3, out);
            out << ",\"indices\":[";
            for (std::size_t item = 0; item < mesh.indices.size(); ++item)
            {
                out << (item == 0 ? "" : ",") << mesh.indices[item];
            }
            out << ']';
            rows("boneIndices", mesh.boneIndices);
            rows("boneWeights", mesh.boneWeights);
        }
        out << '}';
    }
    out << "\n]}\n";
    return kContentExitSuccess;
}

void writeCurve(std::string_view name, const Gr2Curve& curve, bool values, std::ostream& out)
{
    out << ",\n  " << quote(name) << ":{\"codec\":" << quote(curve.codec) << ",\"format\":" << int(curve.format) << ",\"degree\":" << int(curve.degree) << ",\"dimension\":" << curve.dimension << ",\"knotCount\":" << curve.knots.size()
        << ",\"controlRows\":" << curve.controls.size() / curve.dimension;
    if (values)
    {
        out << ",\"knots\":";
        writeNumbers(curve.knots, 0, out);
        out << ",\"controls\":";
        writeNumbers(curve.controls, curve.dimension, out);
    }
    out << '}';
}

int describeClip(std::string_view archive, std::string_view entry, std::optional<std::string_view> stringArchive, bool values, std::ostream& out, std::ostream& err)
{
    const auto document = readDocument(archive, entry, stringArchive);
    if (!document)
    {
        err << document.error() << '\n';
        return kContentExitFailure;
    }
    writeHeader(archive, entry, *document, out);
    out << ",\"animations\":[";
    for (std::size_t index = 0; index < document->animations.size(); ++index)
    {
        const auto& animation = document->animations[index];
        out << (index == 0 ? "" : ",") << "\n{\"name\":" << quote(animation.name) << std::format(",\"duration\":{},\"timeStep\":{},\"oversampling\":{}", animation.duration, animation.timeStep, animation.oversampling) << ",\"trackGroups\":[";
        for (std::size_t group = 0; group < animation.trackGroups.size(); ++group)
        {
            out << (group == 0 ? "" : ",") << quote(animation.trackGroups[group]);
        }
        out << "]}";
    }
    out << "\n],\"trackGroups\":[";
    for (std::size_t index = 0; index < document->trackGroups.size(); ++index)
    {
        const auto& group = document->trackGroups[index];
        out << (index == 0 ? "" : ",") << "\n{\"name\":" << quote(group.name) << ",\"vectorTrackCount\":" << group.vectorTrackCount << ",\"textTrackCount\":" << group.textTrackCount << ",\"transformTrackCount\":" << group.transformTracks.size()
            << ",\"transformTracks\":[";
        for (std::size_t track = 0; track < group.transformTracks.size(); ++track)
        {
            const auto& item = group.transformTracks[track];
            out << (track == 0 ? "" : ",") << "\n {\"index\":" << track << ",\"name\":" << quote(item.name) << ",\"flags\":" << item.flags;
            if (track < group.transformLodErrors.size())
            {
                out << ",\"lodError\":" << group.transformLodErrors[track];
            }
            writeCurve("orientation", item.orientation, values, out);
            writeCurve("position", item.position, values, out);
            writeCurve("scaleShear", item.scaleShear, values, out);
            out << '}';
        }
        out << "\n]}";
    }
    out << "\n]}\n";
    return kContentExitSuccess;
}

int describePose(std::string_view archive, std::string_view model, std::string_view clip, std::string_view seconds, std::optional<std::string_view> stringArchive, std::ostream& out, std::ostream& err)
{
    float      time   = 0.0F;
    const auto parsed = std::from_chars(seconds.data(), seconds.data() + seconds.size(), time);
    if (parsed.ec != std::errc{} || parsed.ptr != seconds.data() + seconds.size() || !std::isfinite(time) || time < 0.0F)
    {
        err << seconds << " is not a time in seconds.\n";
        return kContentExitFailure;
    }
    const auto rig    = readDocument(archive, model, stringArchive);
    const auto motion = rig ? readDocument(archive, clip, stringArchive) : rig;
    if (!motion)
    {
        err << motion.error() << '\n';
        return kContentExitFailure;
    }
    if (rig->skeletons.empty())
    {
        err << model << " has no skeleton.\n";
        return kContentExitFailure;
    }
    if (motion->animations.empty() || motion->trackGroups.empty())
    {
        err << clip << " has no animation.\n";
        return kContentExitFailure;
    }
    const auto& skeleton  = rig->skeletons[0];
    const auto& animation = motion->animations[0];
    const auto  pose      = PoseGr2Skeleton(skeleton, &motion->trackGroups[0], time, animation.timeStep);
    if (!pose)
    {
        err << clip << ": " << Gr2ErrorMessage(pose.error()) << '\n';
        return kContentExitFailure;
    }
    out << "{\"archive\":" << quote(std::filesystem::path(archive).filename().string()) << ",\"model\":" << quote(model) << ",\"clip\":" << quote(clip) << ",\"skeleton\":" << quote(skeleton.name) << ",\"animation\":" << quote(animation.name)
        << std::format(",\"duration\":{},\"timeStep\":{},\"time\":{}", animation.duration, animation.timeStep, time) << ",\"boneCount\":" << skeleton.bones.size() << ",\"trackedBones\":" << std::ranges::count(pose->tracked, 1) << ",\"bones\":[";
    for (std::size_t bone = 0; bone < skeleton.bones.size(); ++bone)
    {
        out << (bone == 0 ? "" : ",") << "\n {\"index\":" << bone << ",\"name\":" << quote(skeleton.bones[bone].name) << ",\"parent\":" << skeleton.bones[bone].parentIndex << ",\"tracked\":" << (pose->tracked[bone] != 0 ? "true" : "false") << ",\"position\":";
        writeNumbers(std::span(pose->world[bone]).subspan(12, 3), 0, out);
        out << ",\"world\":";
        writeNumbers(pose->world[bone], 0, out);
        out << '}';
    }
    out << "\n]}\n";
    return kContentExitSuccess;
}

bool writeNewFile(const std::filesystem::path& path, std::span<const std::byte> bytes, std::ostream& err, bool* created = nullptr)
{
    std::ofstream output(path, std::ios::binary | std::ios::noreplace);
    if (!output)
    {
        err << "Could not create " << path.filename().string() << ". The destination must be a new file.\n";
        return false;
    }
    if (created != nullptr)
    {
        *created = true;
    }
    output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    output.close();
    if (!output)
    {
        err << "Could not write " << path.filename().string() << ".\n";
        return false;
    }
    return true;
}

int storeSections(std::string_view archive, std::string_view entry, std::string_view destination, std::optional<std::string_view> stringArchive, std::ostream& out, std::ostream& err)
{
    const auto bytes = readEntry(archive, entry);
    if (!bytes)
    {
        err << bytes.error() << '\n';
        return kContentExitFailure;
    }
    std::optional<Gr2StringDatabase> database;
    if (stringArchive)
    {
        auto read = readDatabase(*stringArchive);
        if (!read)
        {
            err << read.error() << '\n';
            return kContentExitFailure;
        }
        database = std::move(*read);
    }
    const auto stored = database ? EmbedGr2Strings(*bytes, *database) : StoreGr2Sections(*bytes);
    if (!stored)
    {
        err << entry << ": " << Gr2ErrorMessage(stored.error()) << '\n';
        return kContentExitFailure;
    }
    const std::filesystem::path path(destination);
    if (!writeNewFile(path, *stored, err))
    {
        return kContentExitFailure;
    }
    out << "{\"entry\":" << quote(entry) << ",\"file\":" << quote(path.filename().string()) << ",\"sourceBytes\":" << bytes->size() << ",\"storedBytes\":" << stored->size() << ",\"ownStrings\":" << (database ? "true" : "false") << "}\n";
    return kContentExitSuccess;
}

// The text of a file, or nothing when unreadable or over the limit. A file that grows while it is read is refused.
std::optional<std::string> readLimitedText(const std::filesystem::path& path, std::size_t limit)
{
    std::error_code error;
    const auto      size = std::filesystem::file_size(path, error);
    if (error || size > limit)
    {
        return std::nullopt;
    }
    std::ifstream input(path, std::ios::binary);
    if (!input)
    {
        return std::nullopt;
    }
    std::string text(static_cast<std::size_t>(size) + 1, '\0');
    input.read(text.data(), static_cast<std::streamsize>(text.size()));
    if (static_cast<std::uintmax_t>(input.gcount()) > size)
    {
        return std::nullopt;
    }
    text.resize(static_cast<std::size_t>(input.gcount()));
    return text;
}

// names holds from=to pairs.
int makePiece(std::string_view archive, std::string_view entry, std::string_view stringArchive, std::string_view meshFile, std::string_view destination, std::span<const std::string_view> names, std::ostream& out, std::ostream& err)
{
    std::vector<Gr2StringChange> changes;
    for (const auto name : names)
    {
        const auto equals = name.find('=');
        if (equals == std::string_view::npos || equals == 0 || equals + 1 == name.size())
        {
            err << name << " is not a from=to pair.\n";
            return kContentExitFailure;
        }
        changes.push_back({ std::string(name.substr(0, equals)), std::string(name.substr(equals + 1)) });
    }
    const auto bytes = readEntry(archive, entry);
    if (!bytes)
    {
        err << bytes.error() << '\n';
        return kContentExitFailure;
    }
    const auto database = readDatabase(stringArchive);
    if (!database)
    {
        err << database.error() << '\n';
        return kContentExitFailure;
    }
    const std::filesystem::path meshPath(meshFile);
    const auto                  text = readLimitedText(meshPath, kMaximumMeshTextBytes);
    const auto                  mesh = text ? ParseObjRigidMesh(*text) : std::nullopt;
    if (!mesh)
    {
        err << meshPath.filename().string() << " is not an OBJ file of triangles with a position, texture coordinate and normal at every corner.\n";
        return kContentExitFailure;
    }
    const auto own   = EmbedGr2Strings(*bytes, *database);
    const auto piece = own ? ReplaceGr2RigidMesh(*own, *mesh, changes) : std::unexpected(own.error());
    if (!piece)
    {
        err << entry << ": " << Gr2ErrorMessage(piece.error()) << '\n';
        return kContentExitFailure;
    }
    const std::filesystem::path path(destination);
    if (!writeNewFile(path, *piece, err))
    {
        return kContentExitFailure;
    }
    out << "{\"template\":" << quote(entry) << ",\"file\":" << quote(path.filename().string()) << ",\"vertexCount\":" << mesh->vertices.size() << ",\"triangleCount\":" << mesh->indices.size() / 3 << ",\"bytes\":" << piece->size() << "}\n";
    return kContentExitSuccess;
}

int swapMesh(std::string_view archive, std::string_view entry, std::string_view stringArchive, std::string_view meshName, std::string_view meshFile, std::string_view destination, std::ostream& out, std::ostream& err)
{
    const auto bytes = readEntry(archive, entry);
    if (!bytes)
    {
        err << bytes.error() << '\n';
        return kContentExitFailure;
    }
    const auto database = readDatabase(stringArchive);
    if (!database)
    {
        err << database.error() << '\n';
        return kContentExitFailure;
    }
    const std::filesystem::path meshPath(meshFile);
    const auto                  text = readLimitedText(meshPath, kMaximumMeshTextBytes);
    const auto                  mesh = text ? ReadObjWeightedMesh(*text) : std::unexpected(Gr2ObjProblem::Faces);
    if (!mesh)
    {
        switch (mesh.error())
        {
            case Gr2ObjProblem::Faces:
                err << meshPath.filename().string() << " is not an OBJ file of triangles in named groups with a position, texture coordinate and normal at every corner.\n";
                break;
            case Gr2ObjProblem::BoneLine:
                err << meshPath.filename().string() << " has a #bone line that is not \"#bone\", a position number and a bone name.\n";
                break;
            case Gr2ObjProblem::BoneVertex:
                err << meshPath.filename().string() << " has a #bone line that names a position the file does not have.\n";
                break;
            case Gr2ObjProblem::BoneRepeated:
                err << meshPath.filename().string() << " has more than one #bone line for a position.\n";
                break;
        }
        return kContentExitFailure;
    }
    const auto own = EmbedGr2Strings(*bytes, *database);
    if (!own)
    {
        err << entry << ": " << Gr2ErrorMessage(own.error()) << '\n';
        return kContentExitFailure;
    }
    // Names a missing mesh or an unbound bone, which the writer reports only as an invalid mesh.
    if (const auto document = ParseGr2Document(*own))
    {
        const auto found = std::ranges::find(document->meshes, meshName, &Gr2Mesh::name);
        if (found == document->meshes.end())
        {
            err << entry << " has no mesh named " << meshName << ".\n";
            return kContentExitFailure;
        }
        for (const auto& bone : mesh->bones)
        {
            if (std::ranges::find(found->boneBindings, bone) == found->boneBindings.end())
            {
                err << meshName << " is not bound to the bone " << bone << " that " << meshPath.filename().string() << " names.\n";
                return kContentExitFailure;
            }
        }
    }
    const auto model = ReplaceGr2WeightedMesh(*own, meshName, *mesh);
    if (!model)
    {
        err << entry << ": " << Gr2ErrorMessage(model.error()) << '\n';
        return kContentExitFailure;
    }
    const std::filesystem::path path(destination);
    if (!writeNewFile(path, *model, err))
    {
        return kContentExitFailure;
    }
    out << "{\"template\":" << quote(entry) << ",\"mesh\":" << quote(meshName) << ",\"file\":" << quote(path.filename().string()) << ",\"vertexCount\":" << mesh->vertices.size() << ",\"triangleCount\":" << mesh->indices.size() / 3 << ",\"vertexBones\":" << mesh->overriddenVertices << ",\"bones\":[";
    for (std::size_t index = 0; index < mesh->bones.size(); ++index)
    {
        out << (index == 0 ? "" : ",") << quote(mesh->bones[index]);
    }
    out << "],\"bytes\":" << model->size() << "}\n";
    return kContentExitSuccess;
}

int hideTriangles(std::string_view archive, std::string_view entry, std::string_view meshName, std::string_view trianglesFile, std::string_view stringArchive, std::string_view destination, std::ostream& out, std::ostream& err)
{
    const auto bytes = readEntry(archive, entry);
    if (!bytes)
    {
        err << bytes.error() << '\n';
        return kContentExitFailure;
    }
    const auto database = readDatabase(stringArchive);
    if (!database)
    {
        err << database.error() << '\n';
        return kContentExitFailure;
    }
    const std::filesystem::path listPath(trianglesFile);
    const auto                  text      = readLimitedText(listPath, kMaximumTriangleTextBytes);
    const auto                  triangles = text ? ParseGr2TriangleList(*text) : std::nullopt;
    if (!triangles)
    {
        err << listPath.filename().string() << " is not a JSON array of triangle numbers.\n";
        return kContentExitFailure;
    }
    const auto own = EmbedGr2Strings(*bytes, *database);
    if (!own)
    {
        err << entry << ": " << Gr2ErrorMessage(own.error()) << '\n';
        return kContentExitFailure;
    }
    const auto model = HideGr2Triangles(*own, meshName, *triangles);
    if (!model)
    {
        if (model.error().problem == Gr2HideProblem::UnknownMesh)
        {
            err << entry << " has no mesh named " << meshName << ".\n";
        }
        else
        {
            err << entry << ": " << Gr2HideErrorMessage(model.error()) << '\n';
        }
        return kContentExitFailure;
    }
    const std::filesystem::path path(destination);
    if (!writeNewFile(path, *model, err))
    {
        return kContentExitFailure;
    }
    out << "{\"template\":" << quote(entry) << ",\"mesh\":" << quote(meshName) << ",\"file\":" << quote(path.filename().string()) << ",\"hiddenTriangles\":" << triangles->size() << ",\"bytes\":" << model->size() << "}\n";
    return kContentExitSuccess;
}

int animateClip(std::string_view archive, std::string_view model, std::string_view clip, std::string_view stringArchive, std::string_view posesFile, std::string_view destination, std::ostream& out, std::ostream& err)
{
    const auto rig = readDocument(archive, model, stringArchive);
    if (!rig)
    {
        err << rig.error() << '\n';
        return kContentExitFailure;
    }
    if (rig->skeletons.empty())
    {
        err << model << " has no skeleton.\n";
        return kContentExitFailure;
    }
    const auto bytes = readEntry(archive, clip);
    if (!bytes)
    {
        err << bytes.error() << '\n';
        return kContentExitFailure;
    }
    const auto database = readDatabase(stringArchive);
    if (!database)
    {
        err << database.error() << '\n';
        return kContentExitFailure;
    }
    const std::filesystem::path posesPath(posesFile);
    const auto                  text   = readLimitedText(posesPath, kMaximumPoseTextBytes);
    const auto                  frames = text ? ParseGr2PoseFrames(*text) : std::nullopt;
    if (!frames)
    {
        err << posesPath.filename().string() << " is not a JSON file of frames, each with a time in seconds and bones of a name and a world or local matrix of 16 numbers.\n";
        return kContentExitFailure;
    }
    const auto own = EmbedGr2Strings(*bytes, *database);
    if (!own)
    {
        err << clip << ": " << Gr2ErrorMessage(own.error()) << '\n';
        return kContentExitFailure;
    }
    const auto written = ReplaceGr2ClipPoses(*own, rig->skeletons[0], *frames);
    if (!written)
    {
        err << clip << ": " << Gr2ClipErrorMessage(written.error()) << '\n';
        return kContentExitFailure;
    }
    const std::filesystem::path path(destination);
    if (!writeNewFile(path, *written, err))
    {
        return kContentExitFailure;
    }
    out << "{\"template\":" << quote(clip) << ",\"file\":" << quote(path.filename().string()) << ",\"frameCount\":" << frames->size() << ",\"replacedTracks\":" << frames->front().bones.size() << ",\"bytes\":" << written->size() << "}\n";
    return kContentExitSuccess;
}

std::string stemOf(std::string_view fileName)
{
    return std::filesystem::path(fileName).stem().string();
}

std::string objName(std::string_view name)
{
    std::string text(name.empty() ? std::string_view("unnamed") : name);
    std::ranges::replace_if(text, [](char ch)
                            {
                                return static_cast<unsigned char>(ch) <= 0x20 || static_cast<unsigned char>(ch) > 0x7E;
                            },
                            '_');
    return text;
}

bool writeNewText(const std::filesystem::path& path, std::string_view text, std::ostream& err)
{
    return writeNewFile(path, std::as_bytes(std::span(text)), err);
}

// The V coordinate is flipped, from an origin at the top of the image to one at the bottom, which the piece command reverses.
int exportObj(std::string_view archive, std::string_view entry, std::string_view stringArchive, std::string_view destination, std::ostream& out, std::ostream& err)
{
    const auto document = readDocument(archive, entry, stringArchive);
    if (!document)
    {
        err << document.error() << '\n';
        return kContentExitFailure;
    }
    const std::filesystem::path path(destination);
    auto                        materialPath = path;
    materialPath.replace_extension(".mtl");
    if (document->meshes.empty())
    {
        err << entry << " has no mesh.\n";
        return kContentExitFailure;
    }
    std::error_code error;
    for (const auto& file : { path, materialPath })
    {
        if (materialPath == path || std::filesystem::exists(file, error))
        {
            err << "Could not create " << file.filename().string() << ". The destination must be a new file.\n";
            return kContentExitFailure;
        }
    }

    std::string text = std::format("mtllib {}\n", materialPath.filename().string());
    std::string materialText;
    std::string report;

    // OBJ never unsets a material, so triangles without one name a material of their own, written without an image.
    struct Written
    {
        const Gr2Material* source = nullptr;
        std::string        name;
    };

    std::vector<Written>       written;
    std::optional<std::string> noMaterial;
    const auto                 unused = [&](const std::string& name)
    {
        return name != noMaterial && std::ranges::none_of(written, [&](const Written& item)
                                                          {
                                                              return item.name == name;
                                                          });
    };
    std::vector<std::pair<std::string, std::string>> images;
    const auto                                       imageOf = [&](std::string_view texture)
    {
        const auto same = std::ranges::find(images, foldAscii(texture), [](const auto& item)
                                            {
                                                return item.first;
                                            });
        if (same != images.end())
        {
            return same->second;
        }
        const auto base = objName(stemOf(texture));
        auto       name = base;
        for (std::size_t suffix = 2; std::ranges::any_of(images, [&](const auto& item)
                                                         {
                                                             return foldAscii(item.second) == foldAscii(name);
                                                         });
             ++suffix)
        {
            name = std::format("{}_{}", base, suffix);
        }
        images.emplace_back(foldAscii(texture), name);
        return name;
    };
    const auto nameOf = [&](const Gr2Material* material)
    {
        if (material == nullptr)
        {
            if (!noMaterial)
            {
                std::string name = "None";
                for (std::size_t suffix = 2; !unused(name); ++suffix)
                {
                    name = std::format("None_{}", suffix);
                }
                noMaterial = name;
                materialText += std::format("newmtl {}\n", name);
            }
            return *noMaterial;
        }
        const auto same = std::ranges::find_if(written, [&](const Written& item)
                                               {
                                                   return item.source->name == material->name && item.source->textureSource == material->textureSource;
                                               });
        if (same != written.end())
        {
            return same->name;
        }
        const auto base = objName(material->name);
        auto       name = base;
        for (std::size_t suffix = 2; !unused(name); ++suffix)
        {
            name = std::format("{}_{}", base, suffix);
        }
        written.push_back({ material, name });
        const auto texture = Gr2FileNameOf(material->textureSource);
        materialText += std::format("newmtl {}\n", name);
        if (!texture.empty())
        {
            materialText += std::format("map_Kd {}.png\n", imageOf(texture));
        }
        report += std::format("{}{{\"name\":{},\"texture\":{}}}", report.empty() ? "" : ",", quote(name), quote(texture));
        return name;
    };
    std::size_t positionBase   = 1;
    std::size_t coordinateBase = 1;
    std::size_t normalBase     = 1;
    std::size_t triangles      = 0;
    for (const auto& mesh : document->meshes)
    {
        text += std::format("o {}\n", objName(mesh.name));
        const bool hasCoords  = mesh.textureCoordinates.size() == mesh.positions.size();
        const bool hasNormals = mesh.normals.size() == mesh.positions.size();
        for (const auto& position : mesh.positions)
        {
            text += std::format("v {} {} {}\n", position[0], position[1], position[2]);
        }
        for (std::size_t vertex = 0; hasCoords && vertex < mesh.positions.size(); ++vertex)
        {
            text += std::format("vt {} {}\n", mesh.textureCoordinates[vertex][0], 1.0F - mesh.textureCoordinates[vertex][1]);
        }
        for (std::size_t vertex = 0; hasNormals && vertex < mesh.positions.size(); ++vertex)
        {
            text += std::format("vn {} {} {}\n", mesh.normals[vertex][0], mesh.normals[vertex][1], mesh.normals[vertex][2]);
        }
        const auto corner = [&](std::uint32_t index)
        {
            const auto position = positionBase + index;
            if (hasCoords)
            {
                return hasNormals ? std::format("{}/{}/{}", position, coordinateBase + index, normalBase + index) : std::format("{}/{}", position, coordinateBase + index);
            }
            return hasNormals ? std::format("{}//{}", position, normalBase + index) : std::format("{}", position);
        };
        const std::size_t meshTriangles = mesh.indices.size() / 3;
        std::vector<bool> done(meshTriangles, false);
        const auto        faces = [&](std::size_t first, std::size_t count)
        {
            for (std::size_t triangle = first; triangle < first + count && triangle < meshTriangles; ++triangle)
            {
                if (!done[triangle])
                {
                    done[triangle] = true;
                    text += std::format("f {} {} {}\n", corner(mesh.indices[triangle * 3]), corner(mesh.indices[triangle * 3 + 1]), corner(mesh.indices[triangle * 3 + 2]));
                }
            }
        };
        for (const auto& group : mesh.groups)
        {
            text += std::format("usemtl {}\n", nameOf(group.material < mesh.materials.size() ? &mesh.materials[group.material] : nullptr));
            faces(group.firstTriangle, group.triangleCount);
        }
        if (!std::ranges::all_of(done, [](bool covered)
                                 {
                                     return covered;
                                 }))
        {
            text += std::format("usemtl {}\n", nameOf(nullptr));
            faces(0, meshTriangles);
        }
        positionBase += mesh.positions.size();
        coordinateBase += hasCoords ? mesh.positions.size() : 0;
        normalBase += hasNormals ? mesh.positions.size() : 0;
        triangles += meshTriangles;
    }
    if (!writeNewText(materialPath, materialText, err) || !writeNewText(path, text, err))
    {
        return kContentExitFailure;
    }
    out << "{\"entry\":" << quote(entry) << ",\"file\":" << quote(path.filename().string()) << ",\"materialFile\":" << quote(materialPath.filename().string()) << ",\"meshCount\":" << document->meshes.size() << ",\"vertexCount\":" << positionBase - 1
        << ",\"triangleCount\":" << triangles << ",\"materials\":[" << report << "]}\n";
    return kContentExitSuccess;
}

void appendPng(void* context, void* data, int size)
{
    auto*       target = static_cast<std::vector<std::byte>*>(context);
    const auto* first  = static_cast<const std::byte*>(data);
    target->insert(target->end(), first, first + size);
}

int exportPng(std::string_view archive, std::string_view entry, std::string_view destination, std::ostream& out, std::ostream& err)
{
    const auto table = readTable(archive);
    if (!table)
    {
        err << table.error() << '\n';
        return kContentExitFailure;
    }
    const auto folded = foldAscii(entry);
    const auto found  = std::ranges::find_if(*table, [&](const FpkTableEntry& item)
                                             {
                                                return foldAscii(item.name) == folded;
                                             });
    if (found == table->end())
    {
        err << std::format("{} has no entry named {}.\n", std::filesystem::path(archive).filename().string(), entry);
        return kContentExitFailure;
    }
    const auto bytes = ReadFpkTableEntry(*found, kMaximumTextureBytes);
    if (!bytes)
    {
        err << bytes.error() << '\n';
        return kContentExitFailure;
    }
    const auto document = ParseDdsDocument(*bytes);
    if (!document)
    {
        err << entry << ": " << DdsDocumentErrorMessage(document.error()) << '\n';
        return kContentExitFailure;
    }
    const auto width  = document->metadata.width;
    const auto height = document->metadata.height;
    if (document->rgba8.empty() || document->rgba8.size() != static_cast<std::size_t>(width) * height * 4)
    {
        err << entry << ": The DDS file has no pixels this reader can show.\n";
        return kContentExitFailure;
    }
    std::vector<std::byte> png;
    if (stbi_write_png_to_func(appendPng, &png, static_cast<int>(width), static_cast<int>(height), 4, document->rgba8.data(), static_cast<int>(width * 4)) == 0)
    {
        err << entry << ": The PNG file could not be encoded.\n";
        return kContentExitFailure;
    }
    const std::filesystem::path path(destination);
    if (!writeNewFile(path, png, err))
    {
        return kContentExitFailure;
    }
    out << "{\"entry\":" << quote(entry) << ",\"file\":" << quote(path.filename().string()) << ",\"width\":" << width << ",\"height\":" << height << ",\"bytes\":" << png.size() << "}\n";
    return kContentExitSuccess;
}

int makeFigure(std::string_view description, std::string_view destination, std::ostream& out, std::ostream& err)
{
    const auto built = BuildLeaderFigure(std::filesystem::path(description));
    if (!built)
    {
        err << built.error() << '\n';
        return kContentExitFailure;
    }
    std::filesystem::path folder(destination);
    if (!folder.has_filename())
    {
        folder = folder.parent_path();
    }
    const auto name = folder.filename().string();
    const auto free = [&folder]
    {
        std::error_code status;
        return std::filesystem::symlink_status(folder, status).type() == std::filesystem::file_type::not_found;
    };
    std::error_code status;
    if (name.empty() || name == "." || name == ".." || !free())
    {
        err << "Could not create " << name << ". The destination must be a new folder.\n";
        return kContentExitFailure;
    }
    // The files are written into a staging folder beside the destination, so a failure leaves no partial destination.
    const auto parent = folder.has_parent_path() ? folder.parent_path() : std::filesystem::path(".");
    std::filesystem::create_directories(parent, status);
    const auto staging = parent / std::format(".figure-{}.staging", std::chrono::steady_clock::now().time_since_epoch().count());
    if (status || !std::filesystem::create_directory(staging, status) || status)
    {
        err << "Could not create " << name << ".\n";
        return kContentExitFailure;
    }
    std::vector<std::filesystem::path> written;
    const auto                         discard = [&]
    {
        std::error_code ignored;
        for (const auto& path : written)
        {
            std::filesystem::remove(path, ignored);
        }
        std::filesystem::remove(staging, ignored);
    };
    for (const auto& file : built->files)
    {
        const auto path    = staging / file.name;
        bool       created = false;
        const bool ok      = writeNewFile(path, file.bytes, err, &created);
        if (created)
        {
            written.push_back(path);
        }
        if (!ok)
        {
            discard();
            return kContentExitFailure;
        }
    }
    if (!free())
    {
        discard();
        err << "Could not create " << name << ". The destination must be a new folder.\n";
        return kContentExitFailure;
    }
    if (!PublishNewFolder(staging, folder))
    {
        discard();
        err << "Could not create " << name << ".\n";
        return kContentExitFailure;
    }
    const auto list = [&out](const std::vector<std::string>& names)
    {
        out << '[';
        for (std::size_t index = 0; index < names.size(); ++index)
        {
            out << (index == 0 ? "" : ",") << quote(names[index]);
        }
        out << ']';
    };
    out << "{\"folder\":" << quote(folder.filename().string()) << ",\"files\":[";
    for (std::size_t index = 0; index < built->files.size(); ++index)
    {
        out << (index == 0 ? "" : ",") << "{\"file\":" << quote(built->files[index].name) << ",\"bytes\":" << built->files[index].bytes.size() << '}';
    }
    out << "],\"archive\":";
    list(built->archiveEntries);
    out << ",\"bones\":" << built->boneCount << ",\"addedBones\":";
    list(built->addedBones);
    out << ",\"bindings\":" << built->bindingCount << ",\"vertices\":" << built->vertexCount << ",\"triangles\":" << built->triangleCount << ",\"animations\":" << built->animationRows << ",\"clips\":[";
    for (std::size_t index = 0; index < built->clips.size(); ++index)
    {
        const auto& clip = built->clips[index];
        out << (index == 0 ? "" : ",") << "{\"file\":" << quote(clip.file) << ",\"animation\":" << quote(clip.animation) << ",\"samples\":" << clip.samples << std::format(",\"duration\":{}", clip.duration) << ",\"tracks\":" << clip.tracks << '}';
    }
    out << "],\"suppliedTextures\":";
    list(built->suppliedTextures);
    out << ",\"unusedMaterials\":";
    list(built->unusedMaterials);
    out << "}\n";
    return kContentExitSuccess;
}

} // namespace

int RunContentCommand(std::span<const std::string_view> arguments, std::ostream& out, std::ostream& err)
{
    if (arguments.size() == 2 && arguments[0] == "entries")
    {
        return listEntries(arguments[1], out, err);
    }
    if (arguments.size() == 2 && arguments[0] == "leaders")
    {
        return listLeaders(arguments[1], out, err);
    }
    if (!arguments.empty() && (arguments[0] == "skeleton" || arguments[0] == "clip" || arguments[0] == "mesh"))
    {
        const bool clip   = arguments[0] == "clip";
        const bool mesh   = arguments[0] == "mesh";
        const bool values = (clip || mesh) && arguments.back() == kValuesOption;
        const auto count  = arguments.size() - (values ? 1 : 0);
        if (count == 3 || count == 4)
        {
            const auto stringArchive = count == 4 ? std::optional(arguments[3]) : std::nullopt;
            if (mesh)
            {
                return describeMesh(arguments[1], arguments[2], stringArchive, values, out, err);
            }
            return clip ? describeClip(arguments[1], arguments[2], stringArchive, values, out, err) : describeSkeleton(arguments[1], arguments[2], stringArchive, out, err);
        }
    }
    if ((arguments.size() == 4 || arguments.size() == 5) && arguments[0] == "store")
    {
        return storeSections(arguments[1], arguments[2], arguments[3], arguments.size() == 5 ? std::optional(arguments[4]) : std::nullopt, out, err);
    }
    if (arguments.size() == 7 && arguments[0] == "swap")
    {
        return swapMesh(arguments[1], arguments[2], arguments[3], arguments[4], arguments[5], arguments[6], out, err);
    }
    if (arguments.size() == 7 && arguments[0] == "hide")
    {
        return hideTriangles(arguments[1], arguments[2], arguments[3], arguments[4], arguments[5], arguments[6], out, err);
    }
    if (arguments.size() == 7 && arguments[0] == "animate")
    {
        return animateClip(arguments[1], arguments[2], arguments[3], arguments[4], arguments[5], arguments[6], out, err);
    }
    if (arguments.size() == 5 && arguments[0] == "obj")
    {
        return exportObj(arguments[1], arguments[2], arguments[3], arguments[4], out, err);
    }
    if (arguments.size() == 3 && arguments[0] == "figure")
    {
        return makeFigure(arguments[1], arguments[2], out, err);
    }
    if (arguments.size() == 4 && arguments[0] == "png")
    {
        return exportPng(arguments[1], arguments[2], arguments[3], out, err);
    }
    if (arguments.size() >= 6 && arguments[0] == "piece")
    {
        return makePiece(arguments[1], arguments[2], arguments[3], arguments[4], arguments[5], arguments.subspan(6), out, err);
    }
    if ((arguments.size() == 5 || arguments.size() == 6) && arguments[0] == "pose")
    {
        return describePose(arguments[1], arguments[2], arguments[3], arguments[4], arguments.size() == 6 ? std::optional(arguments[5]) : std::nullopt, out, err);
    }
    if (!arguments.empty() && arguments[0] == "civilization")
    {
        return RunCivilizationCommand(arguments.subspan(1), out, err);
    }
    err << kUsage;
    return kContentExitUsage;
}

std::string detail::QuoteContentText(std::string_view text)
{
    return quote(text);
}

} // namespace rerevved::tools
