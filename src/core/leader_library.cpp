#include "leader_library.h"

#include "asset_manifest.h"
#include "fpk_table.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace rerevved::tools
{
namespace
{

constexpr std::uint32_t    kMaximumEntries    = 1U << 20;
constexpr std::uint64_t    kMaximumTableBytes = 64ULL * 1024 * 1024;
constexpr std::string_view kManifestSuffix    = ".xml";
constexpr std::string_view kAttachmentRoot    = "Attachments";

std::string foldAscii(std::string_view text)
{
    std::string folded(text);
    for (char& ch : folded)
    {
        ch = ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch;
    }
    return folded;
}

} // namespace

std::expected<LeaderLibrary, std::string> ReadLeaderLibrary(const std::filesystem::path& archive)
{
    std::uint64_t budget = kMaximumTableBytes;
    const auto    table  = ReadFpkTable(archive, kMaximumEntries, &budget);
    if (!table)
    {
        return std::unexpected(table.error());
    }
    std::unordered_set<std::string> names;
    for (const auto& entry : *table)
    {
        names.insert(foldAscii(entry.name));
    }
    LeaderLibrary library;
    library.entryCount = table->size();

    struct Parsed
    {
        std::string                  error;
        std::optional<AssetManifest> manifest;
    };

    std::map<std::pair<std::uint64_t, std::uint64_t>, std::shared_ptr<const Parsed>> loaded;
    for (const auto& entry : *table)
    {
        if (!foldAscii(entry.name).ends_with(kManifestSuffix))
        {
            continue;
        }
        const auto key    = std::pair{ entry.offset, entry.size };
        auto       shared = entry.size != 0 ? loaded[key] : nullptr;
        if (!shared)
        {
            auto parsed = std::make_shared<Parsed>();
            if (const auto bytes = ReadFpkTableEntry(entry, kAssetManifestMaximumBytes); !bytes)
            {
                parsed->error = bytes.error();
            }
            else if (auto manifest = ParseAssetManifest(*bytes); !manifest)
            {
                parsed->error = AssetManifestErrorMessage(manifest.error());
            }
            else
            {
                parsed->manifest = std::move(*manifest);
            }
            shared = parsed;
            if (entry.size != 0)
            {
                loaded[key] = shared;
            }
        }
        const auto& manifest = shared->manifest;
        const auto  text     = [](const AssetManifestElement& element, std::string_view name)
        {
            const auto* value = FindAssetManifestAttribute(element, name);
            return value != nullptr ? *value : std::string();
        };
        if (manifest && manifest->root == kAttachmentRoot)
        {
            auto& table    = library.attachmentTables.emplace_back();
            table.manifest = entry.name;
            for (const auto& element : manifest->elements)
            {
                if (element.name == "Attachment")
                {
                    table.rows.push_back({ text(element, "file"), text(element, "civ"), text(element, "bone") });
                }
            }
            continue;
        }
        auto& record    = library.leaders.emplace_back();
        record.manifest = entry.name;
        if (!manifest)
        {
            record.error = shared->error;
            continue;
        }
        for (const auto& element : manifest->elements)
        {
            LeaderFile source{ text(element, "file"), false };
            source.inArchive = names.contains(foldAscii(source.file));
            if (element.name == "Model")
            {
                record.models.push_back(std::move(source));
            }
            else if (element.name == "Animation")
            {
                record.clips.push_back({ text(element, "name"), text(element, "layer"), std::move(source) });
            }
            else if (element.name == "Texture")
            {
                record.textures.push_back(std::move(source));
            }
        }
    }
    return library;
}

} // namespace rerevved::tools
