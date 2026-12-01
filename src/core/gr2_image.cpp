#include "gr2_image.h"

// Section loading, fixups and type records are ported from blendergranny io_scene_gr2/gr2/file.py, fixup.py and
// types.py, commit aec91bbd8e244d82277d1f5435dc20feff3086f9, under licenses/blendergranny-LICENSE.txt.

#include "oodle1.h"

#include <algorithm>
#include <bit>
#include <cstring>

namespace rerevved::tools::gr2
{
namespace
{

constexpr std::size_t   kMagicBytes            = 32;
constexpr std::size_t   kHeaderBytes           = 72;
constexpr std::size_t   kSectionRecordBytes    = 44;
constexpr std::size_t   kPointerFixupBytes     = 12;
constexpr std::size_t   kMarshallingFixupBytes = 16;
constexpr std::size_t   kTypeMemberBytes       = 32;
constexpr std::uint32_t kVersion               = 7;
constexpr std::uint32_t kCompressionNone       = 0;
constexpr std::uint32_t kCompressionOodle1     = 2;
constexpr std::uint32_t kMaximumMarshalled     = 20000;

using Magic = std::array<std::uint32_t, 4>;
constexpr Magic kMagic32Little{ 0xC06CDE29, 0x2B53A4BA, 0xA5B7F525, 0xEEE266F6 };
constexpr Magic kMagic32Big{ 0xB595110E, 0x4BB5A56A, 0x502828EB, 0x04B37825 };
constexpr Magic kMagic64Little{ 0x5E499BE5, 0x141F636F, 0xA9EB131E, 0xC4EDBE90 };
constexpr Magic kMagic64Big{ 0xE3D49531, 0x624FDC20, 0x3AD036CC, 0x89FF82B1 };
constexpr Magic kMagicOld{ 0xCAB067B8, 0x0FB16DF8, 0x7E8C7284, 0x1E00195E };

[[noreturn]] void fail(Gr2Error error)
{
    throw Failure{ error };
}

std::uint64_t key(Reference at)
{
    return (static_cast<std::uint64_t>(at.section) << 32U) | at.offset;
}

class FileReader
{
public:
    FileReader(std::span<const std::byte> bytes, bool bigEndian)
    : bytes(bytes)
    , bigEndian(bigEndian)
    {
    }

    std::uint32_t U32(std::size_t offset) const
    {
        if (offset > bytes.size() || bytes.size() - offset < 4)
        {
            fail(Gr2Error::Truncated);
        }
        std::uint32_t value = 0;
        std::memcpy(&value, bytes.data() + offset, 4);
        return (std::endian::native == std::endian::big) != bigEndian ? std::byteswap(value) : value;
    }

private:
    std::span<const std::byte> bytes;
    bool                       bigEndian;
};

struct Section
{
    std::uint32_t compression       = 0;
    std::uint32_t dataOffset        = 0;
    std::uint32_t dataSize          = 0;
    std::uint32_t expandedSize      = 0;
    std::uint32_t first16Bit        = 0;
    std::uint32_t first8Bit         = 0;
    std::uint32_t pointerOffset     = 0;
    std::uint32_t pointerCount      = 0;
    std::uint32_t marshallingOffset = 0;
    std::uint32_t marshallingCount  = 0;
};

bool inFile(std::span<const std::byte> bytes, std::uint64_t offset, std::uint64_t size)
{
    return offset <= bytes.size() && size <= bytes.size() - offset;
}

void reverse(std::vector<std::byte>& data, std::size_t begin, std::size_t end, std::size_t width)
{
    for (auto offset = begin; offset < end; offset += width)
    {
        std::reverse(data.begin() + static_cast<std::ptrdiff_t>(offset), data.begin() + static_cast<std::ptrdiff_t>(offset + width));
    }
}

class Marshaller
{
public:
    explicit Marshaller(Image& image)
    : image(image)
    {
    }

    void Object(std::uint32_t section, std::uint64_t& offset, Reference type, std::uint32_t depth)
    {
        if (depth >= kMaximumInlineDepth)
        {
            fail(Gr2Error::InvalidMarshalling);
        }
        const auto& members = membersOf(type);
        if (members.empty())
        {
            fail(Gr2Error::InvalidMarshalling);
        }
        for (const auto& member : members)
        {
            if (member.type == kMemberInline)
            {
                if (!member.referenceType)
                {
                    fail(Gr2Error::InvalidMarshalling);
                }
                for (std::uint32_t index = 0; index < member.arrayWidth; ++index)
                {
                    Object(section, offset, *member.referenceType, depth + 1);
                }
                continue;
            }
            const auto unit = MemberUnitBytes(member.type);
            if (!unit)
            {
                fail(Gr2Error::InvalidMarshalling);
            }
            // Scalars reverse at their own width. Pointers, counts and transforms are runs of 32 bit values.
            const auto width = std::min(*unit, 4U);
            for (std::uint32_t index = 0; index < (*unit / width) * member.arrayWidth; ++index, offset += width)
            {
                swap(section, offset, width);
            }
        }
    }

private:
    const std::vector<Member>& membersOf(Reference type)
    {
        const auto found = types.find(key(type));
        return found != types.end() ? found->second : types.emplace(key(type), ParseType(image, type)).first->second;
    }

    void swap(std::uint32_t section, std::uint64_t offset, std::uint32_t width)
    {
        auto& data = image.sections[section];
        if (offset > data.size() || data.size() - offset < width)
        {
            fail(Gr2Error::InvalidMarshalling);
        }
        if (width == 1)
        {
            return;
        }
        auto& marks = swapped[section];
        marks.resize(data.size());
        for (std::uint32_t index = 0; index < width; ++index)
        {
            if (marks[offset + index])
            {
                fail(Gr2Error::InvalidMarshalling);
            }
            marks[offset + index] = true;
        }
        reverse(data, offset, offset + width, width);
    }

    Image&                                                 image;
    std::unordered_map<std::uint64_t, std::vector<Member>> types;
    std::array<std::vector<bool>, kSectionCount>           swapped;
};

Reference checkedReference(const Image& image, std::uint32_t section, std::uint32_t offset, Gr2Error error)
{
    if (section >= kSectionCount || offset >= image.sections[section].size())
    {
        fail(error);
    }
    return { section, offset };
}

} // namespace

std::span<const std::byte> Image::Bytes(Reference at, std::size_t size) const
{
    if (at.section >= kSectionCount || at.offset > sections[at.section].size() || sections[at.section].size() - at.offset < size)
    {
        fail(Gr2Error::InvalidReference);
    }
    return std::span(sections[at.section]).subspan(at.offset, size);
}

std::uint8_t Image::U8(Reference at) const
{
    return std::to_integer<std::uint8_t>(Bytes(at, 1)[0]);
}

std::uint16_t Image::U16(Reference at) const
{
    const auto bytes = Bytes(at, 2);
    return static_cast<std::uint16_t>(std::to_integer<std::uint16_t>(bytes[0]) | (std::to_integer<std::uint16_t>(bytes[1]) << 8U));
}

std::uint32_t Image::U32(Reference at) const
{
    const auto    bytes = Bytes(at, 4);
    std::uint32_t value = 0;
    for (std::size_t index = 0; index < 4; ++index)
    {
        value |= std::to_integer<std::uint32_t>(bytes[index]) << (index * 8);
    }
    return value;
}

float Image::F32(Reference at) const
{
    return std::bit_cast<float>(U32(at));
}

std::optional<Reference> Image::Pointer(Reference slot) const
{
    static_cast<void>(Bytes(slot, 4));
    const auto found = pointers.find(key(slot));
    return found == pointers.end() ? std::nullopt : std::optional(found->second);
}

std::optional<std::uint32_t> MemberUnitBytes(std::uint32_t type)
{
    switch (type)
    {
        case 11:
        case 12:
        case 13:
        case 14:
            return 1;
        case 15:
        case 16:
        case 17:
        case 18:
        case 21:
            return 2;
        case kMemberReal32:
        case kMemberInt32:
        case kMemberUInt32:
        case kMemberReference:
        case kMemberString:
        case kMemberEmptyReference:
            return 4;
        case kMemberReferenceToArray:
        case kMemberArrayOfReferences:
        case kMemberVariantReference:
            return 8;
        case kMemberReferenceToVariantArray:
            return 12;
        case kMemberTransform:
            return 68;
        default:
            return std::nullopt;
    }
}

std::vector<Member> ParseType(const Image& image, Reference type)
{
    std::vector<Member> members;
    for (std::uint32_t index = 0; index <= kMaximumTypeMembers; ++index)
    {
        const Reference at{ type.section, type.offset + index * static_cast<std::uint32_t>(kTypeMemberBytes) };
        if (type.section >= kSectionCount || at.offset < type.offset || at.offset > image.sections[type.section].size() || image.sections[type.section].size() - at.offset < kTypeMemberBytes)
        {
            fail(Gr2Error::InvalidType);
        }
        Member member;
        member.type = image.U32(at);
        if (member.type == 0)
        {
            return members;
        }
        member.nameSlot      = { at.section, at.offset + 4 };
        member.referenceType = image.Pointer({ at.section, at.offset + 8 });
        member.arrayWidth    = std::max<std::uint32_t>(image.U32({ at.section, at.offset + 12 }), 1);
        if (member.arrayWidth > kMaximumArrayWidth)
        {
            fail(Gr2Error::InvalidType);
        }
        members.push_back(member);
    }
    fail(Gr2Error::InvalidType);
}

Image ParseImage(std::span<const std::byte> bytes)
{
    if (bytes.size() > kGr2MaximumFileBytes)
    {
        fail(Gr2Error::TooLarge);
    }
    if (bytes.size() < kMagicBytes)
    {
        fail(Gr2Error::NotGr2);
    }
    const FileReader little(bytes, false);
    const FileReader big(bytes, true);
    const Magic      littleWords{ little.U32(0), little.U32(4), little.U32(8), little.U32(12) };
    const Magic      bigWords{ big.U32(0), big.U32(4), big.U32(8), big.U32(12) };
    const bool       bigEndian = bigWords == kMagic32Big;
    if (!bigEndian && littleWords != kMagic32Little)
    {
        const bool other = littleWords == kMagic64Little || littleWords == kMagicOld || bigWords == kMagic64Big || bigWords == kMagicOld;
        fail(other ? Gr2Error::UnsupportedProfile : Gr2Error::NotGr2);
    }

    const FileReader reader(bytes, bigEndian);
    if (bytes.size() < kMagicBytes + kHeaderBytes)
    {
        fail(Gr2Error::Truncated);
    }
    if (reader.U32(kMagicBytes) != kVersion || reader.U32(kMagicBytes + 12) != kHeaderBytes || reader.U32(kMagicBytes + 16) != kSectionCount)
    {
        fail(Gr2Error::UnsupportedProfile);
    }
    if (reader.U32(kMagicBytes + 4) != bytes.size())
    {
        fail(Gr2Error::Truncated);
    }

    std::array<Section, kSectionCount> sections;
    std::uint64_t                      expandedTotal = 0;
    for (std::size_t index = 0; index < kSectionCount; ++index)
    {
        const auto at   = kMagicBytes + kHeaderBytes + index * kSectionRecordBytes;
        auto&      item = sections[index];
        item            = { reader.U32(at), reader.U32(at + 4), reader.U32(at + 8), reader.U32(at + 12), reader.U32(at + 20), reader.U32(at + 24), reader.U32(at + 28), reader.U32(at + 32), reader.U32(at + 36), reader.U32(at + 40) };
        if (item.compression != kCompressionNone && !(bigEndian && item.compression == kCompressionOodle1))
        {
            fail(Gr2Error::UnsupportedProfile);
        }
        if (!inFile(bytes, item.dataOffset, item.dataSize) || !inFile(bytes, item.pointerOffset, std::uint64_t(item.pointerCount) * kPointerFixupBytes) || !inFile(bytes, item.marshallingOffset, std::uint64_t(item.marshallingCount) * kMarshallingFixupBytes))
        {
            fail(Gr2Error::Truncated);
        }
        if (item.first16Bit > item.first8Bit || item.first8Bit > item.expandedSize || item.first16Bit % 4 != 0 || (item.first8Bit - item.first16Bit) % 2 != 0 || (item.compression == kCompressionNone && item.dataSize != item.expandedSize))
        {
            fail(Gr2Error::InvalidSection);
        }
        expandedTotal += item.expandedSize;
    }
    if (expandedTotal > kGr2MaximumExpandedBytes)
    {
        fail(Gr2Error::TooLarge);
    }

    Image image;
    image.stringDatabaseCrc = reader.U32(kMagicBytes + 56);
    for (std::uint32_t index = 0; index < kSectionCount; ++index)
    {
        const auto& item = sections[index];
        const auto  data = bytes.subspan(item.dataOffset, item.dataSize);
        if (item.compression == kCompressionNone)
        {
            image.sections[index].assign(data.begin(), data.end());
        }
        else
        {
            auto expanded = DecodeOodle1(data, { item.first16Bit, item.first8Bit, item.expandedSize, true });
            if (!expanded)
            {
                fail(Gr2Error::InvalidCompression);
            }
            image.sections[index] = std::move(*expanded);
        }
        if (bigEndian)
        {
            reverse(image.sections[index], 0, item.first16Bit, 4);
            reverse(image.sections[index], item.first16Bit, item.first8Bit, 2);
        }
    }

    for (std::uint32_t index = 0; index < kSectionCount; ++index)
    {
        for (std::uint32_t fixup = 0; fixup < sections[index].pointerCount; ++fixup)
        {
            const auto at     = sections[index].pointerOffset + fixup * kPointerFixupBytes;
            const auto source = reader.U32(at);
            if (source > image.sections[index].size() || image.sections[index].size() - source < 4)
            {
                fail(Gr2Error::InvalidFixup);
            }
            image.pointers.insert_or_assign(key({ index, source }), checkedReference(image, reader.U32(at + 4), reader.U32(at + 8), Gr2Error::InvalidFixup));
        }
    }
    image.rootType   = checkedReference(image, reader.U32(kMagicBytes + 20), reader.U32(kMagicBytes + 24), Gr2Error::InvalidReference);
    image.rootObject = checkedReference(image, reader.U32(kMagicBytes + 28), reader.U32(kMagicBytes + 32), Gr2Error::InvalidReference);

    Marshaller marshaller(image);
    for (std::uint32_t index = 0; bigEndian && index < kSectionCount; ++index)
    {
        for (std::uint32_t fixup = 0; fixup < sections[index].marshallingCount; ++fixup)
        {
            const auto    at     = sections[index].marshallingOffset + fixup * kMarshallingFixupBytes;
            const auto    count  = reader.U32(at);
            std::uint64_t offset = reader.U32(at + 4);
            if (count > kMaximumMarshalled || offset < sections[index].first8Bit)
            {
                fail(Gr2Error::InvalidMarshalling);
            }
            const auto type = checkedReference(image, reader.U32(at + 8), reader.U32(at + 12), Gr2Error::InvalidMarshalling);
            for (std::uint32_t object = 0; object < count; ++object)
            {
                marshaller.Object(index, offset, type, 0);
            }
        }
    }
    return image;
}

} // namespace rerevved::tools::gr2
