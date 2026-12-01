#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <string>
#include <vector>

namespace rerevved::tools
{

struct LeaderFile
{
    std::string file;
    bool        inArchive = false;
};

struct LeaderClip
{
    std::string name;
    std::string layer;
    LeaderFile  source;
};

struct LeaderRecord
{
    std::string             manifest;
    std::string             error;
    std::vector<LeaderFile> models;
    std::vector<LeaderClip> clips;
    std::vector<LeaderFile> textures;
};

struct AttachmentRow
{
    std::string manifest;
    std::string civilization;
    std::string bone;
};

// A manifest whose root is Attachments. The game looks for it as <unit>_attachments.xml.
struct AttachmentTable
{
    std::string                manifest;
    std::vector<AttachmentRow> rows;
};

struct LeaderLibrary
{
    std::size_t                  entryCount = 0;
    std::vector<LeaderRecord>    leaders;
    std::vector<AttachmentTable> attachmentTables;
};

[[nodiscard]] std::expected<LeaderLibrary, std::string> ReadLeaderLibrary(const std::filesystem::path& archive);

} // namespace rerevved::tools
