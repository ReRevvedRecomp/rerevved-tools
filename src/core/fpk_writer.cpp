#include "fpk_writer.h"

#include <algorithm>
#include <ios>
#include <limits>
#include <map>
#include <utility>

namespace rerevved::tools
{
namespace
{

// Research: RVA-F-0074, manifests/fpk-v6-authoring-boundary.json,
// revision 99d0b9f, /grammar and /nameLookup (unique ASCII names only).
constexpr std::uint64_t kMaximumNameLength = 0x7FFFFFFC;
constexpr std::uint64_t kMaximumSize       = std::numeric_limits<std::uint32_t>::max();
constexpr std::uint32_t kHeaderSize        = 14;

bool checkedAdd(std::uint32_t& value, std::uint64_t increment)
{
    if (increment > kMaximumSize - value)
    {
        return false;
    }
    value += static_cast<std::uint32_t>(increment);
    return true;
}

void writeU32Le(std::span<std::byte> bytes, std::size_t offset, std::uint32_t value)
{
    for (unsigned shift = 0; shift < 32; shift += 8)
    {
        bytes[offset + shift / 8] = static_cast<std::byte>((value >> shift) & 0xFFU);
    }
}

std::expected<void, FpkWriteError> validateNames(const FpkArchive& archive)
{
    std::map<std::uint32_t, std::string> indexedNames;
    for (const auto& entry : archive.entries)
    {
        std::string folded;
        folded.reserve(entry.name.size());
        std::uint32_t crc = 0xFFFFFFFFU;
        for (const auto ch : entry.name)
        {
            auto value = static_cast<unsigned char>(ch);
            if (value == 0 || value > 0x7F || value == '/' || value == '\\')
            {
                return std::unexpected(FpkWriteError::InvalidName);
            }
            if (value >= 'A' && value <= 'Z')
            {
                value = static_cast<unsigned char>(value + ('a' - 'A'));
            }
            folded.push_back(static_cast<char>(value));
            crc ^= value;
            for (unsigned bit = 0; bit < 8; ++bit)
            {
                crc = (crc >> 1U) ^ ((crc & 1U) != 0 ? 0xEDB88320U : 0U);
            }
        }
        const auto [found, inserted] = indexedNames.try_emplace(crc, std::move(folded));
        if (!inserted)
        {
            return std::unexpected(found->second == folded ? FpkWriteError::DuplicateName : FpkWriteError::LookupCollision);
        }
    }
    return {};
}

} // namespace

std::string_view FpkWriteErrorMessage(FpkWriteError error)
{
    switch (error)
    {
        case FpkWriteError::EmptyName:
            return "FPK entry names must not be empty.";
        case FpkWriteError::InvalidName:
            return "FPK entry names must be ASCII without separators or zero bytes.";
        case FpkWriteError::NameTooLong:
            return "FPK entry names must not exceed 0x7FFFFFFC bytes.";
        case FpkWriteError::DuplicateName:
            return "FPK entry names must be unique after ASCII case folding.";
        case FpkWriteError::LookupCollision:
            return "Distinct FPK entry names have the same registered lookup CRC.";
        case FpkWriteError::SizeOverflow:
            return "The FPK entry count, table, payload, or archive size exceeds its supported range.";
    }
    return "The FPK file could not be written.";
}

std::expected<FpkArchiveLayout, FpkWriteError>
CalculateFpkArchiveLayout(std::span<const FpkEntrySize> entries)
{
    FpkArchiveLayout layout;
    if (entries.size() > kMaximumSize || entries.size() > layout.payloadOffsets.max_size())
    {
        return std::unexpected(FpkWriteError::SizeOverflow);
    }
    for (const auto& entry : entries)
    {
        if (entry.nameLength == 0)
        {
            return std::unexpected(FpkWriteError::EmptyName);
        }
        if (entry.nameLength > kMaximumNameLength)
        {
            return std::unexpected(FpkWriteError::NameTooLong);
        }
        const auto alignedName = (entry.nameLength + 3) & ~std::uint64_t{ 3 };
        if (entry.payloadSize > kMaximumSize || !checkedAdd(layout.tableEnd, 20 + alignedName))
        {
            return std::unexpected(FpkWriteError::SizeOverflow);
        }
    }
    layout.archiveSize = layout.tableEnd;
    layout.payloadOffsets.reserve(entries.size());
    for (const auto& entry : entries)
    {
        layout.payloadOffsets.push_back(layout.archiveSize);
        if (!checkedAdd(layout.archiveSize, entry.payloadSize))
        {
            return std::unexpected(FpkWriteError::SizeOverflow);
        }
    }
    if (layout.archiveSize > std::vector<std::byte>{}.max_size() ||
        static_cast<std::uint64_t>(layout.archiveSize) > static_cast<std::uint64_t>(std::numeric_limits<std::streamsize>::max()))
    {
        return std::unexpected(FpkWriteError::SizeOverflow);
    }
    return layout;
}

std::expected<std::vector<std::byte>, FpkWriteError>
EncodeFpkArchive(const FpkArchive& archive)
{
    std::vector<FpkEntrySize> sizes;
    if (archive.entries.size() > kMaximumSize || archive.entries.size() > sizes.max_size())
    {
        return std::unexpected(FpkWriteError::SizeOverflow);
    }
    sizes.reserve(archive.entries.size());
    for (const auto& entry : archive.entries)
    {
        sizes.push_back({ entry.name.size(), entry.bytes.size() });
    }
    const auto layout = CalculateFpkArchiveLayout(sizes);
    if (!layout)
    {
        return std::unexpected(layout.error());
    }
    if (const auto names = validateNames(archive); !names)
    {
        return std::unexpected(names.error());
    }

    std::vector<std::byte> bytes(layout->archiveSize);
    writeU32Le(bytes, 0, 6);
    bytes[4] = std::byte{ 'F' };
    bytes[5] = std::byte{ 'P' };
    bytes[6] = std::byte{ 'K' };
    bytes[7] = std::byte{ '_' };
    writeU32Le(bytes, 10, static_cast<std::uint32_t>(archive.entries.size()));
    std::size_t cursor = kHeaderSize;
    for (std::size_t i = 0; i < archive.entries.size(); ++i)
    {
        const auto& entry = archive.entries[i];
        writeU32Le(bytes, cursor, static_cast<std::uint32_t>(entry.name.size()));
        cursor += 4;
        for (const auto ch : entry.name)
        {
            bytes[cursor++] = static_cast<std::byte>(ch);
        }
        // Alignment applies to the name length, not the absolute table cursor.
        cursor += (4 - entry.name.size() % 4) % 4;
        cursor += 8;
        writeU32Le(bytes, cursor, static_cast<std::uint32_t>(entry.bytes.size()));
        cursor += 4;
        writeU32Le(bytes, cursor, layout->payloadOffsets[i]);
        cursor += 4;
        std::ranges::copy(entry.bytes, bytes.begin() + layout->payloadOffsets[i]);
    }
    return bytes;
}

} // namespace rerevved::tools
