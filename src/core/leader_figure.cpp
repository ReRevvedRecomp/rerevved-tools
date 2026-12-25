#include "leader_figure.h"

#include "asset_manifest.h"
#include "figure_gr2.h"
#include "figure_model.h"
#include "fpk_writer.h"
#include "texture_import.h"
#include "xbox_dds.h"

#include <algorithm>
#include <bit>
#include <format>
#include <fstream>
#include <map>
#include <set>
#include <string_view>

#include <toml++/toml.hpp>

namespace rerevved::tools
{
namespace
{

constexpr std::uint64_t kMaximumGlbBytes         = 256ULL * 1024 * 1024;
constexpr std::uint64_t kMaximumDescriptionBytes = 1024 * 1024;
constexpr std::uint64_t kMaximumPngBytes         = 64ULL * 1024 * 1024;
constexpr std::size_t   kMaximumAnimations       = 2048;
constexpr std::uint64_t kMaximumClipBytes        = 64ULL * 1024 * 1024;
constexpr std::size_t   kMaximumNameLength       = 64;
constexpr std::int64_t  kMaximumEventCode        = 1000000;

using Failure = std::string;

std::string lower(std::string_view text)
{
    std::string folded(text);
    for (auto& ch : folded)
    {
        ch = ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch;
    }
    return folded;
}

bool endsWith(std::string_view text, std::string_view suffix)
{
    return lower(text).ends_with(suffix);
}

// Names that reach the manifest and the archive: ASCII letters, digits, underscore, hyphen, and dots after the first character.
bool plainName(std::string_view text, bool allowDot)
{
    if (text.empty() || text.size() > kMaximumNameLength || text.front() == '.')
    {
        return false;
    }
    return std::ranges::all_of(text, [&](char ch)
                               {
                                   return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || (allowDot && ch == '.');
                               });
}

std::expected<std::vector<std::byte>, Failure> readFile(const std::filesystem::path& path, std::uint64_t limit)
{
    std::error_code error;
    const auto      size = std::filesystem::file_size(path, error);
    if (error)
    {
        return std::unexpected(std::format("The file '{}' cannot be read.", path.filename().string()));
    }
    if (size > limit)
    {
        return std::unexpected(std::format("The file '{}' is larger than {} MiB.", path.filename().string(), limit / (1024 * 1024)));
    }
    std::ifstream          input(path, std::ios::binary);
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
    {
        return std::unexpected(std::format("The file '{}' cannot be read.", path.filename().string()));
    }
    return bytes;
}

// Reads a string key of a table. Missing is an empty optional, a value of another type is an error.
std::expected<std::optional<std::string>, Failure> textKey(const toml::table& table, std::string_view key, std::string_view where)
{
    const auto* node = table.get(key);
    if (node == nullptr)
    {
        return std::optional<std::string>{};
    }
    if (const auto text = node->value_exact<std::string>())
    {
        return std::optional<std::string>{ *text };
    }
    return std::unexpected(std::format("{}: '{}' must be a string.", where, key));
}

std::optional<Failure> checkKeys(const toml::table& table, std::initializer_list<std::string_view> allowed, std::string_view where)
{
    for (const auto& [key, value] : table)
    {
        if (std::ranges::find(allowed, key.str()) == allowed.end())
        {
            return std::format("{}: unknown key '{}'.", where, key.str());
        }
    }
    return std::nullopt;
}

struct Role
{
    std::string_view key;
    std::string FigureTextureNames::* member;
    bool                              mips;
};

const std::array<Role, 6>& roles()
{
    static const std::array<Role, 6> values = { {
        { "base", &FigureTextureNames::base, false },
        { "normal", &FigureTextureNames::normal, true },
        { "sss", &FigureTextureNames::sss, false },
        { "sref", &FigureTextureNames::sref, true },
        { "rim", &FigureTextureNames::rim, false },
        { "env", &FigureTextureNames::env, false },
    } };
    return values;
}

struct Animation
{
    std::string  file;
    std::string  name;
    std::int64_t ec = 0;
    std::string  layer;
    // The glTF animation the file is written from, empty for a row that only names a clip the game supplies.
    std::string clip;
};

struct MaterialSpec
{
    FigureMaterial material;
    // Per role, the PNG to convert, empty when the role names a bare file.
    std::array<std::string, 6> sources;
};

struct Description
{
    std::string               name;
    std::string               glb;
    double                    scale = 1.0;
    std::vector<MaterialSpec> materials;
    std::vector<Animation>    animations;
};

std::expected<Description, Failure> parseDescription(std::string_view text)
{
    toml::table table;
    try
    {
        table = toml::parse(text);
    }
    catch (const toml::parse_error& failure)
    {
        return std::unexpected(std::format("The figure description is not valid TOML at line {}: {}", failure.source().begin.line, failure.description()));
    }
    if (const auto problem = checkKeys(table, { "name", "glb", "scale", "material", "animation" }, "The figure description"))
    {
        return std::unexpected(*problem);
    }
    Description description;
    const auto  name = textKey(table, "name", "The figure description");
    const auto  glb  = textKey(table, "glb", "The figure description");
    if (!name || !glb)
    {
        return std::unexpected(!name ? name.error() : glb.error());
    }
    if (!name->has_value() || !plainName(**name, false))
    {
        return std::unexpected("The figure description needs a name of 1 to 64 letters, digits, underscores and hyphens.");
    }
    if (!glb->has_value() || (*glb)->empty())
    {
        return std::unexpected("The figure description needs a glb, the path of the model file.");
    }
    description.name = **name;
    description.glb  = **glb;
    if (const auto* scale = table.get("scale"))
    {
        const auto value = scale->value<double>();
        if (!value || !(*value > 0.0) || *value > 1.0e6)
        {
            return std::unexpected("The figure description's scale must be a number above 0.");
        }
        description.scale = *value;
    }

    if (const auto* materials = table.get("material"))
    {
        const auto* array = materials->as_array();
        if (array == nullptr)
        {
            return std::unexpected("'material' must be written as [[material]] tables.");
        }
        for (std::size_t index = 0; index < array->size(); ++index)
        {
            const auto  where = std::format("[[material]] {}", index + 1);
            const auto* entry = array->get(index)->as_table();
            if (entry == nullptr)
            {
                return std::unexpected(std::format("{}: must be a table.", where));
            }
            if (const auto problem = checkKeys(*entry, { "name", "technique", "base", "normal", "sss", "sref", "rim", "env" }, where))
            {
                return std::unexpected(*problem);
            }
            MaterialSpec spec;
            const auto   materialName = textKey(*entry, "name", where);
            const auto   technique    = textKey(*entry, "technique", where);
            if (!materialName || !technique)
            {
                return std::unexpected(!materialName ? materialName.error() : technique.error());
            }
            if (!materialName->has_value() || (*materialName)->empty())
            {
                return std::unexpected(std::format("{}: needs a name, the glTF material it describes.", where));
            }
            spec.material.name = **materialName;
            if (!technique->has_value() || (**technique != "skin" && **technique != "eye_overlay" && **technique != "lash"))
            {
                return std::unexpected(std::format("{}: technique must be skin, eye_overlay or lash.", where));
            }
            spec.material.technique = **technique == "skin" ? FigureTechnique::Skin : **technique == "lash" ? FigureTechnique::Lash
                                                                                                            : FigureTechnique::EyeOverlay;
            for (std::size_t role = 0; role < roles().size(); ++role)
            {
                const auto value = textKey(*entry, roles()[role].key, where);
                if (!value)
                {
                    return std::unexpected(value.error());
                }
                if (!value->has_value())
                {
                    continue;
                }
                const auto& file = **value;
                if (endsWith(file, ".png"))
                {
                    spec.sources[role] = file;
                    const auto stem    = std::filesystem::path(file).stem().string();
                    if (!plainName(stem, true))
                    {
                        return std::unexpected(std::format("{}: the file name of {} '{}' needs letters, digits, underscores, hyphens and dots only.", where, roles()[role].key, file));
                    }
                    spec.material.textures.*(roles()[role].member) = stem + ".dds";
                }
                else if (endsWith(file, ".dds") && plainName(file, true))
                {
                    spec.material.textures.*(roles()[role].member) = file;
                }
                else
                {
                    return std::unexpected(std::format("{}: {} '{}' must be a .png file to convert or the bare name of a .dds file the game supplies.", where, roles()[role].key, file));
                }
            }
            if (std::ranges::any_of(description.materials, [&](const MaterialSpec& other)
                                    {
                                        return other.material.name == spec.material.name;
                                    }))
            {
                return std::unexpected(std::format("{}: the material '{}' is described twice.", where, spec.material.name));
            }
            description.materials.push_back(std::move(spec));
        }
    }

    if (const auto* animations = table.get("animation"))
    {
        const auto* array = animations->as_array();
        if (array == nullptr)
        {
            return std::unexpected("'animation' must be written as [[animation]] tables.");
        }
        if (array->size() > kMaximumAnimations)
        {
            return std::unexpected(std::format("The figure description lists more than {} animations.", kMaximumAnimations));
        }
        for (std::size_t index = 0; index < array->size(); ++index)
        {
            const auto  where = std::format("[[animation]] {}", index + 1);
            const auto* entry = array->get(index)->as_table();
            if (entry == nullptr)
            {
                return std::unexpected(std::format("{}: must be a table.", where));
            }
            if (const auto problem = checkKeys(*entry, { "file", "name", "ec", "layer", "clip" }, where))
            {
                return std::unexpected(*problem);
            }
            Animation  animation;
            const auto file  = textKey(*entry, "file", where);
            const auto label = textKey(*entry, "name", where);
            const auto layer = textKey(*entry, "layer", where);
            const auto clip  = textKey(*entry, "clip", where);
            if (!file || !label || !layer || !clip)
            {
                return std::unexpected(!file ? file.error() : !label ? label.error()
                                                          : !layer   ? layer.error()
                                                                     : clip.error());
            }
            if (!file->has_value() || !plainName(**file, true) || !label->has_value() || !plainName(**label, false))
            {
                return std::unexpected(std::format("{}: needs a file and a name of letters, digits, underscores and hyphens.", where));
            }
            const auto ec = entry->get("ec") != nullptr ? (*entry)["ec"].value_exact<std::int64_t>() : std::nullopt;
            if (!ec || *ec < 0 || *ec > kMaximumEventCode)
            {
                return std::unexpected(std::format("{}: needs an integer ec from 0 to {}.", where, kMaximumEventCode));
            }
            animation.file = **file;
            animation.name = **label;
            animation.ec   = *ec;
            if (layer->has_value())
            {
                if (!plainName(**layer, false))
                {
                    return std::unexpected(std::format("{}: layer needs letters, digits, underscores and hyphens.", where));
                }
                animation.layer = **layer;
            }
            if (clip->has_value())
            {
                const auto stem = (**file).substr(0, (**file).size() >= 4 ? (**file).size() - 4 : 0);
                if ((*clip)->empty() || !endsWith(**file, ".gr2") || !plainName(stem, true))
                {
                    return std::unexpected(std::format("{}: a clip needs the name of a glTF animation and a file written as <stem>.gr2.", where));
                }
                animation.clip = **clip;
            }
            description.animations.push_back(std::move(animation));
        }
        const auto modelFile = lower(std::format("{}_model.gr2", description.name));
        for (std::size_t index = 0; index < description.animations.size(); ++index)
        {
            const auto& row = description.animations[index];
            if (row.clip.empty())
            {
                continue;
            }
            const auto key = lower(row.file);
            if (key == modelFile)
            {
                return std::unexpected(std::format("[[animation]] {}: the clip file '{}' is the model's file.", index + 1, row.file));
            }
            for (std::size_t other = 0; other < description.animations.size(); ++other)
            {
                if (other != index && lower(description.animations[other].file) == key)
                {
                    return std::unexpected(std::format("[[animation]] {}: the clip file '{}' is also the file of [[animation]] {}.", index + 1, row.file, other + 1));
                }
            }
        }
    }
    return description;
}

std::expected<std::vector<std::byte>, Failure> convertTexture(const std::filesystem::path& source, bool mips)
{
    const auto bytes = readFile(source, kMaximumPngBytes);
    if (!bytes)
    {
        return std::unexpected(bytes.error());
    }
    auto image = ImportTexture(*bytes, TextureSourceKind::Png);
    if (!image)
    {
        return std::unexpected(std::format("The texture '{}': {}", source.filename().string(), TextureImportErrorMessage(image.error())));
    }
    const XboxDdsSpec       spec{ image->hasAlphaChannel ? XboxTextureFormat::Dxt5 : XboxTextureFormat::Dxt1, DdsPayloadLayout::LinearLittleEndian };
    std::vector<Rgba8Image> levels;
    if (mips && std::has_single_bit(image->width) && std::has_single_bit(image->height) && std::max(image->width, image->height) > 1)
    {
        auto chain = GenerateXboxMipLevels(*image, static_cast<std::uint32_t>(std::bit_width(std::max(image->width, image->height))));
        if (!chain)
        {
            return std::unexpected(std::format("The texture '{}': {}", source.filename().string(), XboxDdsWriteErrorMessage(chain.error())));
        }
        levels = std::move(*chain);
    }
    else
    {
        levels.push_back(std::move(*image));
    }
    auto dds = EncodeXboxDds(levels, spec);
    if (!dds)
    {
        return std::unexpected(std::format("The texture '{}': {}", source.filename().string(), XboxDdsWriteErrorMessage(dds.error())));
    }
    return std::move(*dds);
}

std::string manifestText(const Description& description, const std::vector<std::string>& textures)
{
    std::string text = "<Asset>\r\n";
    text += std::format("<Model file=\"{}_model.gr2\"/>\r\n", description.name);
    for (const auto& animation : description.animations)
    {
        text += std::format("<Animation file=\"{}\" name=\"{}\" ec=\"{}\"", animation.file, animation.name, animation.ec);
        if (!animation.layer.empty())
        {
            text += std::format(" layer=\"{}\"", animation.layer);
        }
        text += "/>\r\n";
    }
    for (const auto& texture : textures)
    {
        text += std::format("<Texture file=\"{}\"/>\r\n", texture);
    }
    text += "</Asset>\r\n";
    return text;
}

std::vector<std::byte> asBytes(const std::string& text)
{
    const auto bytes = std::as_bytes(std::span(text));
    return { bytes.begin(), bytes.end() };
}

} // namespace

std::expected<LeaderFigureResult, std::string> BuildLeaderFigure(const std::filesystem::path& descriptionPath)
{
    const auto text = readFile(descriptionPath, kMaximumDescriptionBytes);
    if (!text)
    {
        return std::unexpected(text.error());
    }
    const auto description = parseDescription({ reinterpret_cast<const char*>(text->data()), text->size() });
    if (!description)
    {
        return std::unexpected(description.error());
    }
    const auto folder   = descriptionPath.parent_path();
    const auto glbPath  = folder / std::filesystem::path(description->glb);
    const auto glbBytes = readFile(glbPath, kMaximumGlbBytes);
    if (!glbBytes)
    {
        return std::unexpected(glbBytes.error());
    }
    const auto figure = ReadGltfFigure(*glbBytes);
    if (!figure)
    {
        return std::unexpected(std::format("The model '{}': {}", glbPath.filename().string(), figure.error()));
    }

    LeaderFigureResult result;
    FigureGr2Request   request;
    request.sourceName = glbPath.filename().string();
    request.scale      = description->scale;

    // Only the materials some triangle uses are built, in the order the model first uses them.
    std::set<std::string> used;
    for (const auto& group : figure->groups)
    {
        if (!used.insert(group.material).second)
        {
            continue;
        }
        const auto found = std::ranges::find(description->materials, group.material, [](const MaterialSpec& spec)
                                             {
                                                 return spec.material.name;
                                             });
        if (found == description->materials.end())
        {
            return std::unexpected(std::format("The model uses the material '{}', which the figure description does not describe.", group.material));
        }
        request.materials.push_back(found->material);
    }
    for (const auto& spec : description->materials)
    {
        if (!used.contains(spec.material.name))
        {
            result.unusedMaterials.push_back(spec.material.name);
        }
    }

    // Converted textures by lower case name. Texture names the model and manifest share, once each.
    struct Converted
    {
        std::string           name;
        std::filesystem::path source;
        bool                  mips = false;
    };

    std::vector<Converted>   converted;
    std::vector<std::string> textures;
    std::set<std::string>    seen;
    for (const auto& spec : description->materials)
    {
        if (!used.contains(spec.material.name))
        {
            continue;
        }
        for (std::size_t role = 0; role < roles().size(); ++role)
        {
            const auto& name = spec.material.textures.*(roles()[role].member);
            if (name.empty())
            {
                continue;
            }
            const auto key = lower(name);
            if (spec.sources[role].empty())
            {
                if (std::ranges::any_of(converted, [&](const Converted& item)
                                        {
                                            return lower(item.name) == key;
                                        }))
                {
                    return std::unexpected(std::format("The texture name '{}' is both a converted PNG and a bare name.", name));
                }
                if (seen.insert(key).second)
                {
                    result.suppliedTextures.push_back(name);
                    textures.push_back(name);
                }
                continue;
            }
            const auto source = folder / std::filesystem::path(spec.sources[role]);
            const auto at     = std::ranges::find(converted, key, [](const Converted& item)
                                                  {
                                                  return lower(item.name);
                                                  });
            if (at != converted.end())
            {
                if (std::filesystem::path(at->source).lexically_normal() != source.lexically_normal())
                {
                    return std::unexpected(std::format("Two different PNG files would both become '{}'.", name));
                }
                at->mips = at->mips || roles()[role].mips;
                continue;
            }
            if (seen.contains(key))
            {
                return std::unexpected(std::format("The texture name '{}' is both a converted PNG and a bare name.", name));
            }
            converted.push_back({ name, source, roles()[role].mips });
            seen.insert(key);
            textures.push_back(name);
        }
    }

    auto model = BuildFigureGr2(*figure, request);
    if (!model)
    {
        return std::unexpected(std::format("The model '{}': {}", glbPath.filename().string(), model.error()));
    }

    std::vector<LeaderFigureFile> clipFiles;
    std::uint64_t                 clipBytes = 0;
    for (std::size_t index = 0; index < description->animations.size(); ++index)
    {
        const auto& row = description->animations[index];
        if (row.clip.empty())
        {
            continue;
        }
        const auto matches = std::ranges::count(figure->animations, row.clip, &FigureAnimation::name);
        if (matches != 1)
        {
            return std::unexpected(std::format("[[animation]] {}: the model '{}' has {} animations named '{}'. It needs exactly one.", index + 1, glbPath.filename().string(), matches, row.clip));
        }
        const auto& animation = *std::ranges::find(figure->animations, row.clip, &FigureAnimation::name);
        auto        clip      = BuildFigureClipGr2(*figure, animation, request);
        if (!clip)
        {
            return std::unexpected(std::format("The clip '{}': {}", row.clip, clip.error()));
        }
        clipBytes += clip->bytes.size();
        if (clipBytes > kMaximumClipBytes)
        {
            return std::unexpected(std::format("The clips are larger than {} MiB in all.", kMaximumClipBytes / (1024 * 1024)));
        }
        result.clips.push_back({ row.file, row.clip, clip->sampleCount, clip->duration, clip->trackCount });
        clipFiles.push_back({ row.file, std::move(clip->bytes) });
    }

    const auto manifest = manifestText(*description, textures);
    const auto parsed   = ParseAssetManifest(asBytes(manifest));
    if (!parsed)
    {
        return std::unexpected(std::format("The manifest does not fit the manifest reader: {}", AssetManifestErrorMessage(parsed.error())));
    }

    result.files.push_back({ std::format("{}_model.gr2", description->name), std::move(model->bytes) });
    result.files.push_back({ std::format("{}.xml", description->name), asBytes(manifest) });
    for (auto& clip : clipFiles)
    {
        result.files.push_back(std::move(clip));
    }
    for (const auto& item : converted)
    {
        auto dds = convertTexture(item.source, item.mips);
        if (!dds)
        {
            return std::unexpected(dds.error());
        }
        result.files.push_back({ item.name, std::move(*dds) });
    }

    FpkArchive archive;
    for (const auto& file : result.files)
    {
        archive.entries.push_back({ lower(file.name), file.bytes });
        result.archiveEntries.push_back(lower(file.name));
    }
    auto fpk = EncodeFpkArchive(archive);
    if (!fpk)
    {
        return std::unexpected(std::format("dlc.fpk cannot be built: {}", FpkWriteErrorMessage(fpk.error())));
    }
    result.files.push_back({ "dlc.fpk", std::move(*fpk) });

    result.addedBones   = std::move(model->addedBones);
    result.boneCount    = model->boneCount;
    result.bindingCount = model->bindingCount;
    result.vertexCount  = static_cast<std::uint32_t>(figure->vertices.size());
    std::size_t indices = 0;
    for (const auto& group : figure->groups)
    {
        indices += group.indices.size();
    }
    result.triangleCount = static_cast<std::uint32_t>(indices / 3);
    result.animationRows = static_cast<std::uint32_t>(description->animations.size());
    return result;
}

} // namespace rerevved::tools
