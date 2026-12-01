#include "workshop/leader_viewer.h"

#include "dds_document.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <string_view>
#include <system_error>
#include <utility>

namespace rerevved::tools
{
namespace
{

constexpr std::uint32_t    kMaximumEntries      = 1U << 20;
constexpr std::uint64_t    kMaximumTableBytes   = 64ULL * 1024 * 1024;
constexpr std::string_view kStringDatabase      = "stringdatabase.gsd";
constexpr std::string_view kStringArchive       = "pregame.fpk";
constexpr float            kPitchLimit          = 1.5F;
constexpr std::uint64_t    kMaximumTextureBytes = 32ULL * 1024 * 1024;
constexpr std::string_view kArchiveExtension    = ".fpk";
constexpr std::string_view kNoTeamColour        = "no_team";
constexpr std::string_view kAttachmentTable     = "_attachments.xml";

std::string foldAscii(std::string_view text)
{
    std::string folded(text);
    for (char& ch : folded)
    {
        ch = ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch;
    }
    return folded;
}

// path::string() throws for a name the Windows code page cannot hold, so a folder scan reads UTF-8 instead.
std::string foldedPart(const std::filesystem::path& part)
{
    const auto text = part.u8string();
    return foldAscii(std::string_view(reinterpret_cast<const char*>(text.data()), text.size()));
}

std::expected<std::vector<FpkTableEntry>, std::string> readTable(const std::filesystem::path& archive)
{
    std::uint64_t budget = kMaximumTableBytes;
    return ReadFpkTable(archive, kMaximumEntries, &budget);
}

const FpkTableEntry* findEntry(std::span<const FpkTableEntry> table, std::string_view name)
{
    const auto folded = foldAscii(name);
    const auto found  = std::ranges::find_if(table, [&](const FpkTableEntry& entry)
                                             {
                                                return foldAscii(entry.name) == folded;
                                             });
    return found == table.end() ? nullptr : &*found;
}

std::expected<std::vector<std::byte>, std::string> readEntry(std::span<const FpkTableEntry> table, std::string_view name)
{
    if (const auto* entry = findEntry(table, name))
    {
        return ReadFpkTableEntry(*entry, kGr2MaximumFileBytes);
    }
    return std::unexpected(std::format("The archive has no entry named {}.", name));
}

void loadStrings(LeaderViewer& viewer)
{
    if (std::exchange(viewer.stringsTried, true))
    {
        return;
    }
    std::error_code error;
    for (std::filesystem::directory_iterator entry(viewer.archive.parent_path(), error), end; !error && entry != end; entry.increment(error))
    {
        if (foldedPart(entry->path().filename()) != kStringArchive)
        {
            continue;
        }
        const auto table = readTable(entry->path());
        const auto bytes = table ? readEntry(*table, kStringDatabase) : std::unexpected(std::string());
        if (auto database = bytes ? ParseGr2StringDatabase(*bytes) : std::unexpected(Gr2Error::NotGr2))
        {
            viewer.strings = std::move(*database);
        }
        return;
    }
}

std::expected<Gr2Document, std::string> readDocument(LeaderViewer& viewer, std::string_view name)
{
    const auto bytes = readEntry(viewer.table, name);
    if (!bytes)
    {
        return std::unexpected(bytes.error());
    }
    auto document = ParseGr2Document(*bytes, viewer.strings ? &*viewer.strings : nullptr);
    if (!document && document.error() == Gr2Error::MissingStringDatabase)
    {
        loadStrings(viewer);
        if (!viewer.strings)
        {
            return std::unexpected(std::format("{} names its strings by index. Its string archive, Pregame.FPK, was not found beside the leader archive.", name));
        }
        document = ParseGr2Document(*bytes, &*viewer.strings);
    }
    if (!document)
    {
        return std::unexpected(std::format("{}: {}", name, Gr2ErrorMessage(document.error())));
    }
    return std::move(*document);
}

void pose(LeaderViewer& viewer)
{
    viewer.poseError.clear();
    viewer.meshError.clear();
    viewer.meshPoints.clear();
    viewer.pose = {};
    if (!viewer.skeleton)
    {
        return;
    }
    const bool  clip   = viewer.clip && !viewer.clip->trackGroups.empty() && !viewer.clip->animations.empty();
    const auto  step   = clip ? viewer.clip->animations[0].timeStep : 0.0F;
    const auto* tracks = clip ? &viewer.clip->trackGroups[0] : nullptr;
    if (auto posed = PoseGr2Skeleton(*viewer.skeleton, tracks, viewer.time, step))
    {
        viewer.pose = std::move(*posed);
    }
    else
    {
        viewer.poseError = Gr2ErrorMessage(posed.error());
        return;
    }
    for (std::size_t index = 0; index < viewer.meshes.size(); ++index)
    {
        const auto& mesh = viewer.meshes[index];
        if (index >= viewer.ownMeshes)
        {
            // A worn mesh is stored around its own origin and stands on one bone of the wearer.
            const auto bone = index - viewer.ownMeshes < viewer.wornBones.size() ? viewer.wornBones[index - viewer.ownMeshes] : viewer.pose.world.size();
            for (const auto& point : mesh.positions)
            {
                if (bone >= viewer.pose.world.size())
                {
                    viewer.meshPoints.push_back(point);
                    continue;
                }
                const auto& world = viewer.pose.world[bone];
                viewer.meshPoints.push_back({ point[0] * world[0] + point[1] * world[4] + point[2] * world[8] + world[12], point[0] * world[1] + point[1] * world[5] + point[2] * world[9] + world[13], point[0] * world[2] + point[1] * world[6] + point[2] * world[10] + world[14] });
            }
            continue;
        }
        const auto skinned = SkinGr2Mesh(mesh, *viewer.skeleton, viewer.pose.world);
        if (!skinned && viewer.meshError.empty())
        {
            viewer.meshError = std::format("The mesh {} names a bone the skeleton does not have.", mesh.name);
        }
        const auto& points = skinned ? *skinned : mesh.positions;
        viewer.meshPoints.insert(viewer.meshPoints.end(), points.begin(), points.end());
    }
}

void loadSiblings(LeaderViewer& viewer)
{
    if (viewer.siblings)
    {
        return;
    }
    viewer.siblings.emplace();
    const auto      own    = foldedPart(viewer.archive.filename());
    auto            budget = viewer.siblingBudget;
    std::error_code error;
    for (std::filesystem::directory_iterator entry(viewer.archive.parent_path(), error), end; !error && entry != end && budget != 0; entry.increment(error))
    {
        const auto name = foldedPart(entry->path().filename());
        if (name == own || foldedPart(entry->path().extension()) != kArchiveExtension)
        {
            continue;
        }
        if (auto table = ReadFpkTable(entry->path(), kMaximumEntries, &budget))
        {
            viewer.siblings->push_back(std::move(*table));
        }
    }
}

std::uint64_t firstLevelBytes(std::span<const std::byte> file)
{
    constexpr std::uint64_t kPixelCap = 1ULL << 27;
    const auto              metadata  = ParseDdsMetadata(file);
    return metadata ? std::min<std::uint64_t>(std::uint64_t(metadata->width) * metadata->height, kPixelCap) * 4 : 0;
}

std::uint64_t decodedBytes(const RasterTexture& image)
{
    std::uint64_t total = 0;
    for (const auto& level : image.levels)
    {
        total += level.rgba.size();
    }
    return total;
}

std::uint64_t retainedBytes(const std::vector<ModelTexture>& textures)
{
    std::uint64_t total = 0;
    for (auto texture = textures.begin(); texture != textures.end(); ++texture)
    {
        if (!texture->image || std::find_if(textures.begin(), texture, [&](const ModelTexture& other)
                                            {
                                                return other.image == texture->image;
                                            }) != texture)
        {
            continue;
        }
        total += decodedBytes(*texture->image);
    }
    return total;
}

void pruneTextures(LeaderViewer& viewer)
{
    std::vector<std::string> wanted;
    for (const auto& mesh : viewer.meshes)
    {
        for (const auto& material : mesh.materials)
        {
            wanted.push_back(foldAscii(Gr2FileNameOf(material.textureSource)));
        }
    }
    std::erase_if(viewer.textures, [&](const ModelTexture& texture)
                  {
                      return !texture.image || std::ranges::find(wanted, texture.name) == wanted.end();
                  });
    viewer.textureBytes = retainedBytes(viewer.textures);
}

std::size_t textureFor(LeaderViewer& viewer, std::string_view name)
{
    if (name.empty())
    {
        return kNoModelTexture;
    }
    const auto folded = foldAscii(name);
    if (const auto found = std::ranges::find(viewer.textures, folded, &ModelTexture::name); found != viewer.textures.end())
    {
        return static_cast<std::size_t>(found - viewer.textures.begin());
    }
    const auto* entry = findEntry(viewer.table, folded);
    if (entry == nullptr)
    {
        loadSiblings(viewer);
        for (std::size_t index = 0; entry == nullptr && index < viewer.siblings->size(); ++index)
        {
            entry = findEntry((*viewer.siblings)[index], folded);
        }
    }
    ModelTexture texture;
    texture.name  = folded;
    texture.error = std::format("The texture {} was not found.", name);
    if (entry != nullptr)
    {
        texture.archive        = entry->archive;
        texture.offset         = entry->offset;
        texture.size           = entry->size;
        texture.error          = std::format("The texture {} could not be read.", name);
        const auto samePayload = [&](const ModelTexture& other)
        {
            return other.image && other.archive == texture.archive && other.offset == texture.offset && other.size == texture.size;
        };
        const auto refused = std::format("The texture {} was not read because it would pass the memory the view allows for textures.", name);
        const auto shared  = std::ranges::find_if(viewer.textures, samePayload);
        if (shared != viewer.textures.end())
        {
            texture.image      = shared->image;
            texture.solidShare = shared->solidShare;
            texture.error.clear();
        }
        else if (viewer.textureBytes >= viewer.textureBudget)
        {
            texture.error = refused;
        }
        else if (const auto bytes = ReadFpkTableEntry(*entry, kMaximumTextureBytes))
        {
            if (firstLevelBytes(*bytes) > viewer.textureBudget - viewer.textureBytes)
            {
                texture.error = refused;
            }
            else if (const auto document = ParseDdsDocument(*bytes); document && !document->mipLevels.empty())
            {
                auto image = std::make_shared<RasterTexture>();
                for (const auto& level : document->mipLevels)
                {
                    RasterImage picture{ level.width, level.height, {} };
                    picture.rgba.resize(level.rgba8.size());
                    std::ranges::transform(level.rgba8, picture.rgba.begin(), [](std::byte value)
                                           {
                                               return std::to_integer<std::uint8_t>(value);
                                           });
                    image->levels.push_back(std::move(picture));
                }
                if (decodedBytes(*image) > viewer.textureBudget - viewer.textureBytes)
                {
                    texture.error = refused;
                }
                else
                {
                    if (!image->levels[0].rgba.empty())
                    {
                        const auto& top   = image->levels[0].rgba;
                        std::size_t solid = 0;
                        for (std::size_t at = 3; at < top.size(); at += 4)
                        {
                            solid += top[at] == 255 ? 1 : 0;
                        }
                        texture.solidShare = static_cast<float>(solid) / static_cast<float>(top.size() / 4);
                    }
                    texture.image = std::move(image);
                    texture.error.clear();
                }
            }
        }
    }
    viewer.textures.push_back(std::move(texture));
    viewer.textureBytes = retainedBytes(viewer.textures);
    return viewer.textures.size() - 1;
}

void listParts(LeaderViewer& viewer)
{
    viewer.parts.clear();
    viewer.textureError.clear();
    pruneTextures(viewer);
    std::uint32_t firstVertex = 0;
    for (std::size_t index = 0; index < viewer.meshes.size(); ++index)
    {
        const auto& mesh = viewer.meshes[index];
        const auto  part = [&](std::uint32_t material, std::uint32_t firstIndex, std::uint32_t indexCount)
        {
            ModelPart item{ index, firstVertex, firstIndex, indexCount };
            if (material < mesh.materials.size())
            {
                item.texture      = textureFor(viewer, Gr2FileNameOf(mesh.materials[material].textureSource));
                item.teamColoured = foldAscii(mesh.materials[material].name).find(kNoTeamColour) == std::string::npos;
                if (item.texture < viewer.textures.size() && !viewer.textures[item.texture].image && viewer.textureError.empty())
                {
                    viewer.textureError = viewer.textures[item.texture].error;
                }
            }
            viewer.parts.push_back(item);
        };
        if (mesh.groups.empty())
        {
            part(0, 0, static_cast<std::uint32_t>(mesh.indices.size()));
        }
        for (const auto& group : mesh.groups)
        {
            part(group.material, group.firstTriangle * 3, group.triangleCount * 3);
        }
        firstVertex += static_cast<std::uint32_t>(mesh.positions.size());
    }
}

void listEdges(LeaderViewer& viewer)
{
    viewer.meshEdges.clear();
    viewer.triangleCount = 0;
    std::uint32_t base   = 0;
    for (const auto& mesh : viewer.meshes)
    {
        viewer.triangleCount += mesh.indices.size() / 3;
        for (std::size_t index = 0; index + 2 < mesh.indices.size(); index += 3)
        {
            for (std::size_t corner = 0; corner < 3; ++corner)
            {
                const auto from = base + mesh.indices[index + corner];
                const auto to   = base + mesh.indices[index + (corner + 1) % 3];
                viewer.meshEdges.push_back({ std::min(from, to), std::max(from, to) });
            }
        }
        base += static_cast<std::uint32_t>(mesh.positions.size());
    }
    std::ranges::sort(viewer.meshEdges);
    const auto repeated = std::ranges::unique(viewer.meshEdges);
    viewer.meshEdges.erase(repeated.begin(), repeated.end());
}

struct Basis
{
    std::array<float, 3> right;
    std::array<float, 3> up;
};

Basis basisOf(const OrbitCamera& camera)
{
    const float sinYaw   = std::sin(camera.yaw);
    const float cosYaw   = std::cos(camera.yaw);
    const float sinPitch = std::sin(camera.pitch);
    const float cosPitch = std::cos(camera.pitch);
    return { { -sinYaw, cosYaw, 0.0F }, { -cosYaw * sinPitch, -sinYaw * sinPitch, cosPitch } };
}

} // namespace

std::array<float, 2> ProjectPoint(const OrbitCamera& camera, const std::array<float, 3>& point, std::array<float, 2> center)
{
    const auto                 basis = basisOf(camera);
    const std::array<float, 3> offset{ point[0] - camera.target[0], point[1] - camera.target[1], point[2] - camera.target[2] };
    const float                along = offset[0] * basis.right[0] + offset[1] * basis.right[1] + offset[2] * basis.right[2];
    const float                above = offset[0] * basis.up[0] + offset[1] * basis.up[1] + offset[2] * basis.up[2];
    return { center[0] + along * camera.scale, center[1] - above * camera.scale };
}

std::array<float, 3> CameraTowardViewer(const OrbitCamera& camera)
{
    const auto basis = basisOf(camera);
    return { basis.right[1] * basis.up[2] - basis.right[2] * basis.up[1], basis.right[2] * basis.up[0] - basis.right[0] * basis.up[2], basis.right[0] * basis.up[1] - basis.right[1] * basis.up[0] };
}

void OrbitCameraBy(OrbitCamera& camera, float deltaX, float deltaY)
{
    camera.yaw   = std::remainder(camera.yaw - deltaX * 0.01F, 6.2831853F);
    camera.pitch = std::clamp(camera.pitch + deltaY * 0.01F, -kPitchLimit, kPitchLimit);
}

void PanCameraBy(OrbitCamera& camera, float deltaX, float deltaY)
{
    if (camera.scale <= 0.0F)
    {
        return;
    }
    const auto basis = basisOf(camera);
    for (std::size_t axis = 0; axis < 3; ++axis)
    {
        camera.target[axis] += (-deltaX * basis.right[axis] + deltaY * basis.up[axis]) / camera.scale;
    }
}

void ZoomCameraBy(OrbitCamera& camera, float wheel)
{
    camera.scale = std::clamp(camera.scale * std::pow(1.1F, wheel), 1e-4F, 1e6F);
}

void FitCamera(OrbitCamera& camera, std::span<const std::array<float, 3>> points, float halfExtent)
{
    if (points.empty())
    {
        return;
    }
    for (std::size_t axis = 0; axis < 3; ++axis)
    {
        std::vector<float> values;
        for (const auto& point : points)
        {
            values.push_back(point[axis]);
        }
        const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
        std::ranges::nth_element(values, middle);
        camera.target[axis] = *middle;
    }
    std::vector<float> distances;
    for (const auto& point : points)
    {
        distances.push_back(std::hypot(point[0] - camera.target[0], point[1] - camera.target[1], point[2] - camera.target[2]));
    }
    const auto reach = distances.begin() + static_cast<std::ptrdiff_t>((distances.size() - 1) * 9 / 10);
    std::ranges::nth_element(distances, reach);
    camera.scale = *reach > 1e-6F ? halfExtent / (*reach * 1.15F) : 1.0F;
}

bool MatchesAssetFilter(std::string_view name, std::string_view filter)
{
    return foldAscii(name).find(foldAscii(filter)) != std::string::npos;
}

void ShowLeader(LeaderViewer& viewer, const std::filesystem::path& archive, const LeaderRecord& record)
{
    if (viewer.archive != archive)
    {
        viewer              = {};
        viewer.archive      = archive;
        auto table          = readTable(archive);
        viewer.table        = table ? std::move(*table) : std::vector<FpkTableEntry>();
        viewer.stringsTried = false;
    }
    viewer.manifest = record.manifest;
    viewer.skeleton.reset();
    viewer.meshes.clear();
    viewer.wornBones.clear();
    viewer.wornError.clear();
    viewer.textures.clear();
    viewer.textureBytes = 0;
    viewer.modelFile.clear();
    viewer.modelError.clear();
    viewer.clip.reset();
    viewer.clipIndex = kNoLeaderClip;
    viewer.clipError.clear();
    viewer.time    = 0.0F;
    viewer.playing = false;
    if (record.models.empty())
    {
        viewer.modelError = "The manifest names no model.";
    }
    else
    {
        viewer.modelFile = record.models[0].file;
        auto document    = readDocument(viewer, viewer.modelFile);
        if (!document)
        {
            viewer.modelError = document.error();
        }
        else if (document->skeletons.empty())
        {
            viewer.modelError = std::format("{} has no skeleton.", viewer.modelFile);
        }
        else
        {
            viewer.skeleton = std::move(document->skeletons[0]);
            viewer.meshes   = std::move(document->meshes);
        }
    }
    viewer.ownMeshes = viewer.meshes.size();
    listEdges(viewer);
    listParts(viewer);

    viewer.fitPending = viewer.skeleton.has_value();
    pose(viewer);
}

std::vector<AttachmentSet> ListAttachmentSets(const LeaderViewer& viewer, const LeaderLibrary& library)
{
    std::vector<AttachmentSet> sets;
    const auto                 wanted = foldAscii(viewer.manifest.substr(0, viewer.manifest.rfind('.'))) + std::string(kAttachmentTable);
    const auto                 table  = std::ranges::find_if(library.attachmentTables, [&](const AttachmentTable& candidate)
                                                             {
                                                return foldAscii(candidate.manifest) == wanted;
                                                             });
    if (table == library.attachmentTables.end())
    {
        return sets;
    }
    for (const auto& row : table->rows)
    {
        const auto piece = std::ranges::find_if(library.leaders, [&](const LeaderRecord& record)
                                                {
                                                    return !record.models.empty() && foldAscii(record.manifest) == foldAscii(row.manifest);
                                                });
        if (piece == library.leaders.end())
        {
            continue;
        }
        const auto name = foldAscii(row.civilization);
        auto       set  = std::ranges::find(sets, name, &AttachmentSet::name);
        if (set == sets.end())
        {
            set = sets.insert(sets.end(), AttachmentSet{ name, {} });
        }
        set->items.push_back({ piece->models[0].file, row.bone });
    }
    std::ranges::sort(sets, {}, &AttachmentSet::name);
    return sets;
}

void WearAttachments(LeaderViewer& viewer, const AttachmentSet* set)
{
    viewer.meshes.resize(std::min(viewer.ownMeshes, viewer.meshes.size()));
    viewer.wornBones.clear();
    viewer.wornError.clear();
    const auto fail = [&](std::string problem)
    {
        if (viewer.wornError.empty())
        {
            viewer.wornError = std::move(problem);
        }
    };
    for (std::size_t index = 0; viewer.skeleton && set != nullptr && index < set->items.size(); ++index)
    {
        const auto& item = set->items[index];
        const auto  bone = std::ranges::find_if(viewer.skeleton->bones, [&](const Gr2Bone& candidate)
                                                {
                                                   return foldAscii(candidate.name) == foldAscii(item.bone);
                                                });
        if (bone == viewer.skeleton->bones.end())
        {
            fail(std::format("The model has no bone named {} to wear {} on.", item.bone, item.file));
            continue;
        }
        auto document = readDocument(viewer, item.file);
        if (!document)
        {
            fail(document.error());
            continue;
        }
        for (auto& mesh : document->meshes)
        {
            viewer.meshes.push_back(std::move(mesh));
            viewer.wornBones.push_back(static_cast<std::size_t>(bone - viewer.skeleton->bones.begin()));
        }
    }
    listEdges(viewer);
    listParts(viewer);
    pose(viewer);
}

void ShowLeaderClip(LeaderViewer& viewer, const LeaderRecord& record, std::size_t index)
{
    viewer.clip.reset();
    viewer.clipError.clear();
    viewer.clipIndex = kNoLeaderClip;
    viewer.time      = 0.0F;
    viewer.playing   = false;
    if (index < record.clips.size())
    {
        viewer.clipIndex = index;
        auto document    = readDocument(viewer, record.clips[index].source.file);
        if (!document)
        {
            viewer.clipError = document.error();
        }
        else if (document->animations.empty() || document->trackGroups.empty())
        {
            viewer.clipError = std::format("{} has no animation.", record.clips[index].source.file);
        }
        else
        {
            viewer.clip       = std::move(*document);
            viewer.playing    = true;
            viewer.fitPending = true;
        }
    }
    pose(viewer);
}

float LeaderClipDuration(const LeaderViewer& viewer)
{
    return viewer.clip && !viewer.clip->animations.empty() ? std::max(0.0F, viewer.clip->animations[0].duration) : 0.0F;
}

void SetLeaderViewerTime(LeaderViewer& viewer, float time)
{
    const float duration = LeaderClipDuration(viewer);
    viewer.time          = duration > 0.0F && std::isfinite(time) ? std::fmod(std::max(0.0F, time), duration) : 0.0F;
    pose(viewer);
}

void AdvanceLeaderViewer(LeaderViewer& viewer, float seconds)
{
    if (viewer.playing && seconds > 0.0F)
    {
        SetLeaderViewerTime(viewer, viewer.time + seconds);
    }
}

std::span<const std::array<float, 3>> LeaderFitPoints(const LeaderViewer& viewer, std::span<const std::array<float, 3>> joints)
{
    std::size_t own = 0;
    for (std::size_t index = 0; index < viewer.ownMeshes && index < viewer.meshes.size(); ++index)
    {
        own += viewer.meshes[index].positions.size();
    }
    return own == 0 || own > viewer.meshPoints.size() ? joints : std::span<const std::array<float, 3>>(viewer.meshPoints).first(own);
}

void RenderLeaderViewer(const LeaderViewer& viewer, RasterTarget& target, float pixelsPerViewPixel, const ModelLook& look)
{
    OrbitCamera camera = viewer.camera;
    camera.scale *= pixelsPerViewPixel;
    const std::array<float, 2>        center{ static_cast<float>(target.width) * 0.5F, static_cast<float>(target.height) * 0.5F };
    const auto                        toward = CameraTowardViewer(camera);
    std::vector<RasterVertex>         vertices(viewer.meshPoints.size());
    std::vector<std::array<float, 3>> normals;
    std::size_t                       firstVertex = 0;
    for (const auto& mesh : viewer.meshes)
    {
        const auto count = mesh.positions.size();
        if (firstVertex + count > viewer.meshPoints.size())
        {
            return;
        }
        const auto points = std::span(viewer.meshPoints).subspan(firstVertex, count);

        normals.assign(count, {});
        for (std::size_t corner = 0; corner + 2 < mesh.indices.size(); corner += 3)
        {
            const auto&                a = points[mesh.indices[corner]];
            const auto&                b = points[mesh.indices[corner + 1]];
            const auto&                c = points[mesh.indices[corner + 2]];
            const std::array<float, 3> first{ b[0] - a[0], b[1] - a[1], b[2] - a[2] };
            const std::array<float, 3> second{ c[0] - a[0], c[1] - a[1], c[2] - a[2] };
            const std::array<float, 3> face{ first[1] * second[2] - first[2] * second[1], first[2] * second[0] - first[0] * second[2], first[0] * second[1] - first[1] * second[0] };
            for (std::size_t each = 0; each < 3; ++each)
            {
                auto& normal = normals[mesh.indices[corner + each]];
                for (std::size_t axis = 0; axis < 3; ++axis)
                {
                    normal[axis] += face[axis];
                }
            }
        }
        for (std::size_t vertex = 0; vertex < count; ++vertex)
        {
            const auto& point  = points[vertex];
            const auto  placed = ProjectPoint(camera, point, center);
            const auto& normal = normals[vertex];
            const float length = std::hypot(normal[0], normal[1], normal[2]);
            const float facing = length > 0.0F ? std::abs(normal[0] * toward[0] + normal[1] * toward[1] + normal[2] * toward[2]) / length : 1.0F;
            auto&       out    = vertices[firstVertex + vertex];
            out.x              = placed[0];
            out.y              = placed[1];
            out.depth          = (point[0] - camera.target[0]) * toward[0] + (point[1] - camera.target[1]) * toward[1] + (point[2] - camera.target[2]) * toward[2];
            out.light          = 0.4F + 0.6F * facing;
            out.u              = vertex < mesh.textureCoordinates.size() ? mesh.textureCoordinates[vertex][0] : 0.0F;
            out.v              = vertex < mesh.textureCoordinates.size() ? mesh.textureCoordinates[vertex][1] : 0.0F;
        }
        firstVertex += count;
    }

    const auto solidShare = [&](const ModelPart& part)
    {
        return look.alpha == RasterAlpha::Cover && part.texture < viewer.textures.size() ? viewer.textures[part.texture].solidShare : 1.0F;
    };
    std::vector<const ModelPart*> order;
    for (const auto& part : viewer.parts)
    {
        order.push_back(&part);
    }
    std::ranges::stable_sort(order, [&](const ModelPart* left, const ModelPart* right)
                             {
                                 return solidShare(*left) > solidShare(*right);
                             });
    for (const auto* part : order)
    {
        if (part->mesh >= viewer.meshes.size())
        {
            continue;
        }
        const auto& mesh = viewer.meshes[part->mesh];
        if (std::uint64_t(part->firstIndex) + part->indexCount > mesh.indices.size() || std::uint64_t(part->firstVertex) + mesh.positions.size() > vertices.size())
        {
            continue;
        }
        const auto* texture = part->texture < viewer.textures.size() ? viewer.textures[part->texture].image.get() : nullptr;
        DrawRasterTriangles(target, std::span(vertices).subspan(part->firstVertex, mesh.positions.size()), std::span(mesh.indices).subspan(part->firstIndex, part->indexCount), texture, look.alpha == RasterAlpha::Tint && !part->teamColoured ? RasterAlpha::Ignore : look.alpha, look.tint);
    }
}

std::vector<std::array<float, 3>> LeaderJointPositions(const LeaderViewer& viewer)
{
    std::vector<std::array<float, 3>> points;
    for (const auto& world : viewer.pose.world)
    {
        points.push_back({ world[12], world[13], world[14] });
    }
    return points;
}

} // namespace rerevved::tools
