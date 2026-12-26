#include "gr2_writer.h"

#include "gr2_image.h"
#include "gr2_pose.h"
#include "oodle1.h"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <format>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace rerevved::tools
{
namespace
{

using namespace gr2;

constexpr std::size_t   kHeaderOffset          = 32;
constexpr std::size_t   kSectionTableOffset    = 104;
constexpr std::size_t   kSectionRecordBytes    = 44;
constexpr std::size_t   kPointerFixupBytes     = 12;
constexpr std::size_t   kMarshallingFixupBytes = 16;
constexpr std::uint32_t kCompressionOodle1     = 2;
constexpr std::uint32_t kBigEndianFirstWord    = 0xB595110E;
constexpr std::uint32_t kStringSection         = 0;
constexpr std::uint32_t kMaximumObjectDepth    = 64;
constexpr std::uint64_t kMaximumWalkSteps      = 4 * 1024 * 1024;

[[noreturn]] void fail(Gr2Error error)
{
    throw Failure{ error };
}

std::uint32_t get32(std::span<const std::byte> bytes, std::size_t offset, bool bigEndian)
{
    std::uint32_t value = 0;
    for (std::size_t byte = 0; byte < 4; ++byte)
    {
        value |= std::to_integer<std::uint32_t>(bytes[offset + byte]) << ((bigEndian ? 3 - byte : byte) * 8);
    }
    return value;
}

void put32(std::vector<std::byte>& bytes, std::size_t offset, std::uint32_t value, bool bigEndian)
{
    for (std::size_t byte = 0; byte < 4; ++byte)
    {
        bytes[offset + byte] = static_cast<std::byte>((value >> ((bigEndian ? 3 - byte : byte) * 8)) & 0xFFU);
    }
}

// The reflected CRC-32 of polynomial 0xEDB88320, as zlib computes it.
std::uint32_t crc32(std::span<const std::byte> bytes)
{
    std::uint32_t crc = 0xFFFFFFFFU;
    for (const auto byte : bytes)
    {
        crc ^= std::to_integer<std::uint32_t>(byte);
        for (int bit = 0; bit < 8; ++bit)
        {
            crc = (crc >> 1U) ^ ((crc & 1U) != 0 ? 0xEDB88320U : 0U);
        }
    }
    return ~crc;
}

struct Pieces
{
    struct Section
    {
        std::vector<std::byte> pointers;
        std::vector<std::byte> marshalling;
        std::vector<std::byte> data;
    };

    bool                               bigEndian = false;
    std::vector<std::byte>             header;
    std::array<Section, kSectionCount> sections;
};

// The caller has passed the file through ParseImage, which checks the header, every table range and every stream.
Pieces takeApart(std::span<const std::byte> bytes)
{
    Pieces pieces;
    pieces.bigEndian = get32(bytes, 0, true) == kBigEndianFirstWord;
    pieces.header.assign(bytes.begin(), bytes.begin() + kSectionTableOffset + kSectionCount * kSectionRecordBytes);
    for (std::uint32_t index = 0; index < kSectionCount; ++index)
    {
        const auto word = [&](std::size_t field)
        {
            return get32(bytes, kSectionTableOffset + index * kSectionRecordBytes + field, pieces.bigEndian);
        };
        const auto copy = [&](std::size_t offset, std::size_t size)
        {
            const auto run = bytes.subspan(offset, size);
            return std::vector<std::byte>(run.begin(), run.end());
        };
        auto& section       = pieces.sections[index];
        section.pointers    = copy(word(28), std::size_t{ word(32) } * kPointerFixupBytes);
        section.marshalling = copy(word(36), std::size_t{ word(40) } * kMarshallingFixupBytes);
        if (word(0) != kCompressionOodle1)
        {
            section.data = copy(word(4), word(8));
            continue;
        }
        auto expanded = DecodeOodle1(bytes.subspan(word(4), word(8)), { word(20), word(24), word(12), pieces.bigEndian });
        if (!expanded)
        {
            fail(Gr2Error::InvalidCompression);
        }
        section.data = std::move(*expanded);
    }
    return pieces;
}

std::vector<std::byte> assemble(const Pieces& pieces)
{
    auto       out    = pieces.header;
    const auto append = [&](const std::vector<std::byte>& run)
    {
        const auto at = static_cast<std::uint32_t>(out.size());
        out.insert(out.end(), run.begin(), run.end());
        return at;
    };
    for (std::uint32_t index = 0; index < kSectionCount; ++index)
    {
        const auto& section     = pieces.sections[index];
        const auto  record      = kSectionTableOffset + index * kSectionRecordBytes;
        const auto  pointers    = append(section.pointers);
        const auto  marshalling = append(section.marshalling);
        const auto  data        = append(section.data);
        out.resize((out.size() + 3) & ~std::size_t{ 3 });
        put32(out, record, 0, pieces.bigEndian);
        put32(out, record + 4, data, pieces.bigEndian);
        put32(out, record + 8, static_cast<std::uint32_t>(section.data.size()), pieces.bigEndian);
        put32(out, record + 12, static_cast<std::uint32_t>(section.data.size()), pieces.bigEndian);
        put32(out, record + 28, pointers, pieces.bigEndian);
        put32(out, record + 32, static_cast<std::uint32_t>(section.pointers.size() / kPointerFixupBytes), pieces.bigEndian);
        put32(out, record + 36, marshalling, pieces.bigEndian);
        put32(out, record + 40, static_cast<std::uint32_t>(section.marshalling.size() / kMarshallingFixupBytes), pieces.bigEndian);
    }
    put32(out, kHeaderOffset + 4, static_cast<std::uint32_t>(out.size()), pieces.bigEndian);
    put32(out, kHeaderOffset + 8, crc32(std::span(out).subspan(kSectionTableOffset)), pieces.bigEndian);
    return out;
}

std::uint64_t key(Reference at)
{
    return (static_cast<std::uint64_t>(at.section) << 32U) | at.offset;
}

class StringSlots
{
public:
    explicit StringSlots(const Image& image)
    : image(image)
    {
        type(image.rootType, 0);
        object(image.rootType, image.rootObject, 0);
    }

    std::vector<Reference> found;

private:
    struct Shape
    {
        std::vector<Member> members;
        std::uint32_t       size   = 0;
        bool                refers = false;
    };

    const Shape& type(Reference at, std::uint32_t depth)
    {
        if (const auto known = shapes.find(key(at)); known != shapes.end())
        {
            return known->second;
        }
        if (depth >= kMaximumObjectDepth)
        {
            fail(Gr2Error::InvalidType);
        }
        Shape shape;
        shape.members = ParseType(image, at);
        // Registered before its members are followed, so a type that refers to itself ends the walk.
        shapes.emplace(key(at), shape);
        std::uint64_t size = 0;
        for (const auto& member : shape.members)
        {
            slot(member.nameSlot);
            std::uint32_t unit = 0;
            if (member.type == kMemberInline)
            {
                if (!member.referenceType)
                {
                    fail(Gr2Error::InvalidType);
                }
                const auto& inner = type(*member.referenceType, depth + 1);
                if (inner.size == 0)
                {
                    fail(Gr2Error::InvalidType);
                }
                unit         = inner.size;
                shape.refers = shape.refers || inner.refers;
            }
            else if (const auto bytes = MemberUnitBytes(member.type))
            {
                unit         = *bytes;
                shape.refers = shape.refers || member.type == kMemberString || member.type == kMemberReference || member.type == kMemberReferenceToArray || member.type == kMemberArrayOfReferences ||
                               member.type == kMemberVariantReference || member.type == kMemberReferenceToVariantArray;
                if (member.referenceType)
                {
                    static_cast<void>(type(*member.referenceType, depth + 1));
                }
            }
            else
            {
                fail(Gr2Error::InvalidType);
            }
            size += std::uint64_t{ unit } * member.arrayWidth;
            if (size > kGr2MaximumExpandedBytes)
            {
                fail(Gr2Error::InvalidType);
            }
        }
        shape.size = static_cast<std::uint32_t>(size);
        return shapes.insert_or_assign(key(at), std::move(shape)).first->second;
    }

    void slot(Reference at)
    {
        static_cast<void>(image.Bytes(at, 4));
        if (seenSlots.insert(key(at)).second)
        {
            found.push_back(at);
        }
    }

    Reference shifted(Reference base, std::uint64_t offset) const
    {
        if (offset > UINT32_MAX - base.offset)
        {
            fail(Gr2Error::InvalidReference);
        }
        return { base.section, base.offset + static_cast<std::uint32_t>(offset) };
    }

    void array(Reference elementType, std::uint32_t count, std::optional<Reference> first, std::uint32_t depth)
    {
        const auto& shape = type(elementType, depth);
        if (count == 0 || !shape.refers)
        {
            return;
        }
        if (!first || shape.size == 0)
        {
            fail(Gr2Error::InvalidReference);
        }
        for (std::uint32_t index = 0; index < count; ++index)
        {
            object(elementType, shifted(*first, std::uint64_t{ index } * shape.size), depth + 1);
        }
    }

    void object(Reference typeAt, Reference at, std::uint32_t depth)
    {
        if (depth >= kMaximumObjectDepth || ++steps > kMaximumWalkSteps)
        {
            fail(Gr2Error::TooManyItems);
        }
        const auto& shape = type(typeAt, depth);
        if (!shape.refers || !seenObjects[key(typeAt)].insert(key(at)).second)
        {
            return;
        }
        std::uint64_t offset = 0;
        for (const auto& member : shape.members)
        {
            const auto unit = member.type == kMemberInline ? type(*member.referenceType, depth).size : *MemberUnitBytes(member.type);
            for (std::uint32_t index = 0; index < member.arrayWidth; ++index, offset += unit)
            {
                const auto here = shifted(at, offset);
                switch (member.type)
                {
                    case kMemberInline:
                        object(*member.referenceType, here, depth + 1);
                        break;
                    case kMemberString:
                        slot(here);
                        break;
                    case kMemberReference:
                        if (const auto target = image.Pointer(here); target && member.referenceType)
                        {
                            object(*member.referenceType, *target, depth + 1);
                        }
                        break;
                    case kMemberReferenceToArray:
                        if (member.referenceType)
                        {
                            array(*member.referenceType, image.U32(here), image.Pointer(shifted(here, 4)), depth);
                        }
                        break;
                    case kMemberArrayOfReferences:
                    {
                        const auto count = image.U32(here);
                        const auto first = image.Pointer(shifted(here, 4));
                        for (std::uint32_t item = 0; member.referenceType && first && item < count; ++item)
                        {
                            if (const auto target = image.Pointer(shifted(*first, std::uint64_t{ item } * 4)))
                            {
                                object(*member.referenceType, *target, depth + 1);
                            }
                        }
                        break;
                    }
                    case kMemberVariantReference:
                        if (const auto variant = image.Pointer(here))
                        {
                            static_cast<void>(type(*variant, depth));
                            if (const auto target = image.Pointer(shifted(here, 4)))
                            {
                                object(*variant, *target, depth + 1);
                            }
                        }
                        break;
                    case kMemberReferenceToVariantArray:
                        if (const auto variant = image.Pointer(here))
                        {
                            array(*variant, image.U32(shifted(here, 4)), image.Pointer(shifted(here, 8)), depth);
                        }
                        break;
                    default:
                        break;
                }
            }
        }
    }

    const Image&                                                         image;
    std::unordered_map<std::uint64_t, Shape>                             shapes;
    std::unordered_set<std::uint64_t>                                    seenSlots;
    std::unordered_map<std::uint64_t, std::unordered_set<std::uint64_t>> seenObjects;
    std::uint64_t                                                        steps = 0;
};

std::expected<std::vector<std::byte>, Gr2Error> finished(std::vector<std::byte> out)
{
    if (out.size() > kGr2MaximumFileBytes)
    {
        return std::unexpected(Gr2Error::TooLarge);
    }
    return out;
}

} // namespace

std::expected<std::vector<std::byte>, Gr2Error> StoreGr2Sections(std::span<const std::byte> bytes)
try
{
    static_cast<void>(ParseImage(bytes));
    return finished(assemble(takeApart(bytes)));
}
catch (const Failure& failure)
{
    return std::unexpected(failure.error);
}

std::expected<std::vector<std::byte>, Gr2Error> EmbedGr2Strings(std::span<const std::byte> bytes, const Gr2StringDatabase& strings)
try
{
    const auto image  = ParseImage(bytes);
    auto       pieces = takeApart(bytes);
    if (image.stringDatabaseCrc == 0)
    {
        return finished(assemble(pieces));
    }
    if (strings.crc != image.stringDatabaseCrc)
    {
        return std::unexpected(Gr2Error::StringDatabaseMismatch);
    }

    auto&                                                             text = pieces.sections[kStringSection].data;
    std::map<std::string, std::uint32_t>                              placed;
    std::array<std::map<std::uint32_t, std::uint32_t>, kSectionCount> added;
    for (const auto slot : StringSlots(image).found)
    {
        const auto index = image.U32(slot);
        if (index >= strings.strings.size() || image.Pointer(slot))
        {
            return std::unexpected(Gr2Error::InvalidString);
        }
        const auto& value = strings.strings[index];
        auto        at    = placed.find(value);
        if (at == placed.end())
        {
            at = placed.emplace(value, static_cast<std::uint32_t>(text.size())).first;
            std::ranges::transform(value, std::back_inserter(text), [](char ch)
                                   {
                                       return static_cast<std::byte>(ch);
                                   });
            text.push_back(std::byte{ 0 });
        }
        put32(pieces.sections[slot.section].data, slot.offset, 0, pieces.bigEndian);
        added[slot.section].emplace(slot.offset, at->second);
    }
    text.resize((text.size() + 3) & ~std::size_t{ 3 });
    if (text.size() > kGr2MaximumExpandedBytes)
    {
        return std::unexpected(Gr2Error::TooLarge);
    }

    for (std::uint32_t index = 0; index < kSectionCount; ++index)
    {
        auto& table = pieces.sections[index].pointers;
        auto  all   = added[index];
        for (std::size_t at = 0; at < table.size(); at += kPointerFixupBytes)
        {
            all.emplace(get32(table, at, pieces.bigEndian), static_cast<std::uint32_t>(at) | 0x80000000U);
        }
        std::vector<std::byte> merged;
        merged.reserve(all.size() * kPointerFixupBytes);
        for (const auto& [source, target] : all)
        {
            if ((target & 0x80000000U) != 0)
            {
                const auto old = std::span(table).subspan(target & 0x7FFFFFFFU, kPointerFixupBytes);
                merged.insert(merged.end(), old.begin(), old.end());
                continue;
            }
            const auto base = merged.size();
            merged.resize(base + kPointerFixupBytes);
            put32(merged, base, source, pieces.bigEndian);
            put32(merged, base + 4, kStringSection, pieces.bigEndian);
            put32(merged, base + 8, target, pieces.bigEndian);
        }
        table = std::move(merged);
    }
    put32(pieces.header, kHeaderOffset + 56, 0, pieces.bigEndian);
    auto out = assemble(pieces);
    if (out.size() > kGr2MaximumFileBytes)
    {
        return std::unexpected(Gr2Error::TooLarge);
    }
    return out;
}
catch (const Failure& failure)
{
    return std::unexpected(failure.error);
}

namespace
{

constexpr std::size_t      kRigidVertexBytes = 60;
constexpr std::string_view kRigidMembers[]   = { "Position", "Normal", "Tangent", "Binormal", "TextureCoordinates0" };

class Objects
{
public:
    struct Field
    {
        std::uint32_t            type   = 0;
        std::uint32_t            offset = 0;
        std::uint32_t            width  = 1;
        std::optional<Reference> referenceType;
    };

    explicit Objects(const Image& image)
    : image(image)
    {
    }

    std::string Text(Reference slot) const
    {
        const auto target = image.Pointer(slot);
        if (!target)
        {
            return {};
        }
        const auto& section = image.sections[target->section];
        std::string text;
        for (auto at = target->offset; at < section.size() && section[at] != std::byte{ 0 }; ++at)
        {
            text.push_back(std::to_integer<char>(section[at]));
        }
        return text;
    }

    std::uint32_t SizeOf(Reference type, std::uint32_t depth = 0) const
    {
        if (depth >= kMaximumInlineDepth)
        {
            fail(Gr2Error::InvalidType);
        }
        std::uint64_t size = 0;
        for (const auto& member : ParseType(image, type))
        {
            size += std::uint64_t{ unit(member, depth) } * member.arrayWidth;
        }
        if (size > kGr2MaximumExpandedBytes)
        {
            fail(Gr2Error::InvalidType);
        }
        return static_cast<std::uint32_t>(size);
    }

    Field Find(Reference type, std::string_view name, std::uint32_t memberType) const
    {
        const auto field = Optional(type, name, memberType);
        if (!field)
        {
            fail(Gr2Error::MissingMember);
        }
        return *field;
    }

    std::optional<Field> Optional(Reference type, std::string_view name, std::uint32_t memberType) const
    {
        std::uint64_t offset = 0;
        for (const auto& member : ParseType(image, type))
        {
            if (Text(member.nameSlot) == name)
            {
                if (member.type != memberType)
                {
                    fail(Gr2Error::MissingMember);
                }
                return Field{ member.type, static_cast<std::uint32_t>(offset), member.arrayWidth, member.referenceType };
            }
            offset += std::uint64_t{ unit(member, 0) } * member.arrayWidth;
        }
        return std::nullopt;
    }

    Reference Follow(Reference slot) const
    {
        const auto target = image.Pointer(slot);
        if (!target)
        {
            fail(Gr2Error::InvalidMesh);
        }
        return *target;
    }

    Reference TypeOf(const Field& field) const
    {
        if (!field.referenceType)
        {
            fail(Gr2Error::InvalidType);
        }
        return *field.referenceType;
    }

private:
    std::uint32_t unit(const Member& member, std::uint32_t depth) const
    {
        if (member.type == kMemberInline)
        {
            if (!member.referenceType)
            {
                fail(Gr2Error::InvalidType);
            }
            return SizeOf(*member.referenceType, depth + 1);
        }
        const auto bytes = MemberUnitBytes(member.type);
        if (!bytes)
        {
            fail(Gr2Error::InvalidType);
        }
        return *bytes;
    }

    const Image& image;
};

Reference plus(Reference base, std::uint32_t offset)
{
    return { base.section, base.offset + offset };
}

using Vector = std::array<float, 3>;

Vector minus(const Vector& a, const Vector& b)
{
    return { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
}

float dot(const Vector& a, const Vector& b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

Vector acrossFrom(const Vector& normal, Vector direction)
{
    const auto along = dot(normal, direction);
    for (std::size_t axis = 0; axis < 3; ++axis)
    {
        direction[axis] -= normal[axis] * along;
    }
    auto length = std::sqrt(dot(direction, direction));
    if (!(length > 1e-12F))
    {
        const std::size_t least = std::abs(normal[0]) <= std::abs(normal[1]) && std::abs(normal[0]) <= std::abs(normal[2]) ? 0 : std::abs(normal[1]) <= std::abs(normal[2]) ? 1
                                                                                                                                                                            : 2;
        direction               = {};
        direction[least]        = 1.0F;
        return acrossFrom(normal, direction);
    }
    return { direction[0] / length, direction[1] / length, direction[2] / length };
}

template <typename Vertex>
std::vector<Vector> checkedNormals(const std::vector<Vertex>& vertices, const std::vector<std::uint16_t>& indices)
{
    if (vertices.empty() || vertices.size() > 65535 || indices.empty() || indices.size() % 3 != 0 || indices.size() > kGr2MaximumIndices)
    {
        fail(Gr2Error::InvalidMesh);
    }
    for (const auto index : indices)
    {
        if (index >= vertices.size())
        {
            fail(Gr2Error::InvalidMesh);
        }
    }
    std::vector<Vector> normals;
    for (const auto& vertex : vertices)
    {
        const auto length = std::sqrt(dot(vertex.normal, vertex.normal));
        for (const auto value : { vertex.position[0], vertex.position[1], vertex.position[2], vertex.textureCoordinate[0], vertex.textureCoordinate[1], length })
        {
            if (!std::isfinite(value))
            {
                fail(Gr2Error::NonFiniteValue);
            }
        }
        if (!(length > 1e-6F))
        {
            fail(Gr2Error::InvalidMesh);
        }
        normals.push_back({ vertex.normal[0] / length, vertex.normal[1] / length, vertex.normal[2] / length });
    }
    return normals;
}

struct Frame
{
    Vector tangent;
    Vector binormal;
};

template <typename Vertex>
std::vector<Frame> surfaceFrames(const std::vector<Vertex>& vertices, const std::vector<std::uint16_t>& indices, const std::vector<Vector>& normals)
{
    std::vector<Frame> frames(vertices.size());
    for (std::size_t at = 0; at < indices.size(); at += 3)
    {
        const auto& a     = vertices[indices[at]];
        const auto& b     = vertices[indices[at + 1]];
        const auto& c     = vertices[indices[at + 2]];
        const auto  edge1 = minus(b.position, a.position);
        const auto  edge2 = minus(c.position, a.position);
        const auto  du1   = b.textureCoordinate[0] - a.textureCoordinate[0];
        const auto  dv1   = b.textureCoordinate[1] - a.textureCoordinate[1];
        const auto  du2   = c.textureCoordinate[0] - a.textureCoordinate[0];
        const auto  dv2   = c.textureCoordinate[1] - a.textureCoordinate[1];
        const auto  det   = du1 * dv2 - du2 * dv1;
        if (std::abs(det) < 1e-12F)
        {
            continue;
        }
        for (std::size_t corner = 0; corner < 3; ++corner)
        {
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                frames[indices[at + corner]].tangent[axis] -= (edge1[axis] * dv2 - edge2[axis] * dv1) / det;
                frames[indices[at + corner]].binormal[axis] -= (edge2[axis] * du1 - edge1[axis] * du2) / det;
            }
        }
    }
    for (std::size_t index = 0; index < frames.size(); ++index)
    {
        frames[index] = { acrossFrom(normals[index], frames[index].tangent), acrossFrom(normals[index], frames[index].binormal) };
    }
    return frames;
}

} // namespace

std::expected<std::vector<std::byte>, Gr2Error> ReplaceGr2RigidMesh(std::span<const std::byte> bytes, const Gr2RigidMesh& mesh, std::span<const Gr2StringChange> changes)
try
{
    const auto image = ParseImage(bytes);
    if (image.stringDatabaseCrc != 0)
    {
        return std::unexpected(Gr2Error::MissingStringDatabase);
    }
    const auto normals = checkedNormals(mesh.vertices, mesh.indices);

    const Objects objects(image);
    const auto    meshes = objects.Find(image.rootType, "Meshes", kMemberArrayOfReferences);
    if (image.U32(plus(image.rootObject, meshes.offset)) != 1)
    {
        return std::unexpected(Gr2Error::InvalidMesh);
    }
    const auto meshType   = objects.TypeOf(meshes);
    const auto meshAt     = objects.Follow(objects.Follow(plus(image.rootObject, meshes.offset + 4)));
    const auto vertexData = objects.Find(meshType, "PrimaryVertexData", kMemberReference);
    const auto topology   = objects.Find(meshType, "PrimaryTopology", kMemberReference);
    const auto bindings   = objects.Find(meshType, "BoneBindings", kMemberReferenceToArray);
    const auto vertices   = objects.Find(objects.TypeOf(vertexData), "Vertices", kMemberReferenceToVariantArray);
    const auto verticesAt = plus(objects.Follow(plus(meshAt, vertexData.offset)), vertices.offset);
    const auto vertexType = objects.Follow(verticesAt);
    const auto members    = ParseType(image, vertexType);
    bool       rigid      = members.size() == std::size(kRigidMembers);
    for (std::size_t index = 0; rigid && index < members.size(); ++index)
    {
        rigid = members[index].type == kMemberReal32 && members[index].arrayWidth == 3 && objects.Text(members[index].nameSlot) == kRigidMembers[index];
    }
    const auto oldVertices = objects.Follow(plus(verticesAt, 8));
    auto       pieces      = takeApart(bytes);
    if (!rigid || oldVertices.offset != 0 || std::uint64_t{ image.U32(plus(verticesAt, 4)) } * kRigidVertexBytes != image.sections[oldVertices.section].size() || !pieces.sections[oldVertices.section].pointers.empty())
    {
        return std::unexpected(Gr2Error::InvalidMesh);
    }
    const auto topologyType = objects.TypeOf(topology);
    const auto topologyAt   = objects.Follow(plus(meshAt, topology.offset));
    const auto groups       = objects.Find(topologyType, "Groups", kMemberReferenceToArray);
    const auto indices32    = objects.Find(topologyType, "Indices", kMemberReferenceToArray);
    const auto indices16    = objects.Find(topologyType, "Indices16", kMemberReferenceToArray);
    const auto oldIndices   = objects.Follow(plus(topologyAt, indices16.offset + 4));
    const auto indexSection = oldIndices.section;
    const auto record       = kSectionTableOffset + indexSection * kSectionRecordBytes;
    const auto first16      = get32(pieces.header, record + 20, pieces.bigEndian);
    const auto first8       = get32(pieces.header, record + 24, pieces.bigEndian);
    // A run this writer wrote is padded to four bytes, so the padded length also fits, but only when nothing
    // refers to the two bytes after the indices: they would otherwise be a value of the template's.
    const std::uint64_t oldIndexBytes = std::uint64_t{ image.U32(plus(topologyAt, indices16.offset)) } * 2;
    const std::uint64_t padStart      = std::uint64_t{ first16 } + oldIndexBytes;
    const auto          inPadding     = [&](std::uint32_t section, std::uint64_t offset, std::uint64_t width)
    {
        return section == indexSection && offset + width > padStart && offset < first8;
    };
    bool padReferenced = false;
    for (std::uint32_t section = 0; section < kSectionCount && oldIndexBytes != first8 - first16; ++section)
    {
        const auto& pointers = pieces.sections[section].pointers;
        for (std::size_t at = 0; at < pointers.size(); at += kPointerFixupBytes)
        {
            padReferenced = padReferenced || inPadding(section, get32(pointers, at, pieces.bigEndian), 4) || inPadding(get32(pointers, at + 4, pieces.bigEndian), get32(pointers, at + 8, pieces.bigEndian), 1);
        }
    }
    for (const std::size_t reference : { kHeaderOffset + 20, kHeaderOffset + 28 })
    {
        padReferenced = padReferenced || (oldIndexBytes != first8 - first16 && inPadding(get32(pieces.header, reference, pieces.bigEndian), get32(pieces.header, reference + 4, pieces.bigEndian), 1));
    }
    if (image.U32(plus(topologyAt, groups.offset)) != 1 || image.U32(plus(topologyAt, indices32.offset)) != 0 || image.U32(plus(meshAt, bindings.offset)) != 1 || indexSection == oldVertices.section || oldIndices.offset != first16 ||
        padReferenced || (oldIndexBytes != first8 - first16 && ((oldIndexBytes + 3) & ~std::uint64_t{ 3 }) != first8 - first16))
    {
        return std::unexpected(Gr2Error::InvalidMesh);
    }
    const auto groupType   = objects.TypeOf(groups);
    const auto groupAt     = objects.Follow(plus(topologyAt, groups.offset + 4));
    const auto bindingType = objects.TypeOf(bindings);
    const auto bindingAt   = objects.Follow(plus(meshAt, bindings.offset + 4));
    const auto boxMinimum  = objects.Find(bindingType, "OBBMin", kMemberReal32);
    const auto boxMaximum  = objects.Find(bindingType, "OBBMax", kMemberReal32);
    const auto triFirst    = objects.Find(groupType, "TriFirst", kMemberInt32);
    const auto triCount    = objects.Find(groupType, "TriCount", kMemberInt32);
    if (boxMinimum.width != 3 || boxMaximum.width != 3)
    {
        return std::unexpected(Gr2Error::InvalidMesh);
    }

    auto& text = pieces.sections[kStringSection].data;
    for (const auto slot : StringSlots(image).found)
    {
        const auto value  = objects.Text(slot);
        const auto change = std::ranges::find(changes, Gr2FileNameOf(value), &Gr2StringChange::from);
        if (!image.Pointer(slot) || change == changes.end())
        {
            continue;
        }
        if (change->to.empty() || change->to.find('\0') != std::string::npos)
        {
            return std::unexpected(Gr2Error::InvalidString);
        }
        // The section of vertices is replaced whole below, which would drop the text added to it.
        if (oldVertices.section == kStringSection)
        {
            return std::unexpected(Gr2Error::InvalidMesh);
        }
        auto& table = pieces.sections[slot.section].pointers;
        for (std::size_t at = 0; at < table.size(); at += kPointerFixupBytes)
        {
            if (get32(table, at, pieces.bigEndian) == slot.offset)
            {
                put32(table, at + 4, kStringSection, pieces.bigEndian);
                put32(table, at + 8, static_cast<std::uint32_t>(text.size()), pieces.bigEndian);
            }
        }
        std::ranges::transform(change->to, std::back_inserter(text), [](char ch)
                               {
                                   return static_cast<std::byte>(ch);
                               });
        text.push_back(std::byte{ 0 });
    }
    text.resize((text.size() + 3) & ~std::size_t{ 3 });

    const auto             frames = surfaceFrames(mesh.vertices, mesh.indices, normals);
    std::vector<std::byte> vertexBytes(mesh.vertices.size() * kRigidVertexBytes);
    Vector                 minimum = mesh.vertices[0].position;
    Vector                 maximum = minimum;
    for (std::size_t index = 0; index < mesh.vertices.size(); ++index)
    {
        const auto&                 vertex   = mesh.vertices[index];
        const auto&                 tangent  = frames[index].tangent;
        const auto&                 binormal = frames[index].binormal;
        const std::array<float, 15> values{ vertex.position[0], vertex.position[1], vertex.position[2], normals[index][0], normals[index][1], normals[index][2], tangent[0], tangent[1], tangent[2], binormal[0], binormal[1], binormal[2], vertex.textureCoordinate[0], vertex.textureCoordinate[1], 0.0F };
        for (std::size_t value = 0; value < values.size(); ++value)
        {
            put32(vertexBytes, index * kRigidVertexBytes + value * 4, std::bit_cast<std::uint32_t>(values[value]), pieces.bigEndian);
        }
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            minimum[axis] = std::min(minimum[axis], vertex.position[axis]);
            maximum[axis] = std::max(maximum[axis], vertex.position[axis]);
        }
    }
    const auto vertexRecord = kSectionTableOffset + oldVertices.section * kSectionRecordBytes;
    put32(pieces.header, vertexRecord + 20, static_cast<std::uint32_t>(vertexBytes.size()), pieces.bigEndian);
    put32(pieces.header, vertexRecord + 24, static_cast<std::uint32_t>(vertexBytes.size()), pieces.bigEndian);
    pieces.sections[oldVertices.section].data = std::move(vertexBytes);
    // The vertices now fill the 32 bit run, which a big-endian reader reverses whole. A marshalling fixup left
    // in this section would name an object before the byte run and make the file unreadable.
    pieces.sections[oldVertices.section].marshalling.clear();

    std::vector<std::byte> indexBytes(((mesh.indices.size() * 2) + 3) & ~std::size_t{ 3 });
    for (std::size_t index = 0; index < mesh.indices.size(); ++index)
    {
        indexBytes[index * 2 + (pieces.bigEndian ? 0 : 1)] = static_cast<std::byte>(mesh.indices[index] >> 8U);
        indexBytes[index * 2 + (pieces.bigEndian ? 1 : 0)] = static_cast<std::byte>(mesh.indices[index] & 0xFFU);
    }
    const auto shift = static_cast<std::uint32_t>(indexBytes.size()) - (first8 - first16);
    auto&      data  = pieces.sections[indexSection].data;
    data.erase(data.begin() + first16, data.begin() + first8);
    data.insert(data.begin() + first16, indexBytes.begin(), indexBytes.end());
    data.resize((data.size() + 3) & ~std::size_t{ 3 });
    put32(pieces.header, record + 24, first8 + shift, pieces.bigEndian);
    const auto moved = [&](std::uint32_t section, std::uint32_t offset)
    {
        return section == indexSection && offset >= first8 ? offset + shift : offset;
    };
    for (std::uint32_t section = 0; section < kSectionCount; ++section)
    {
        auto& pointers = pieces.sections[section].pointers;
        for (std::size_t at = 0; at < pointers.size(); at += kPointerFixupBytes)
        {
            put32(pointers, at, moved(section, get32(pointers, at, pieces.bigEndian)), pieces.bigEndian);
            put32(pointers, at + 8, moved(get32(pointers, at + 4, pieces.bigEndian), get32(pointers, at + 8, pieces.bigEndian)), pieces.bigEndian);
        }
        auto& marshalling = pieces.sections[section].marshalling;
        for (std::size_t at = 0; at < marshalling.size(); at += kMarshallingFixupBytes)
        {
            put32(marshalling, at + 4, moved(section, get32(marshalling, at + 4, pieces.bigEndian)), pieces.bigEndian);
            put32(marshalling, at + 12, moved(get32(marshalling, at + 8, pieces.bigEndian), get32(marshalling, at + 12, pieces.bigEndian)), pieces.bigEndian);
        }
    }
    for (const std::size_t reference : { kHeaderOffset + 20, kHeaderOffset + 28 })
    {
        put32(pieces.header, reference + 4, moved(get32(pieces.header, reference, pieces.bigEndian), get32(pieces.header, reference + 4, pieces.bigEndian)), pieces.bigEndian);
    }

    // A field the template names may sit anywhere its fixups reach, so it must be in bytes this function kept.
    const auto write = [&](Reference at, std::uint32_t value)
    {
        auto&      data   = pieces.sections[at.section].data;
        const auto offset = moved(at.section, at.offset);
        const bool inNew  = at.section == oldVertices.section || (at.section == indexSection && at.offset < first8 && std::uint64_t{ at.offset } + 4 > first16);
        if (inNew || std::uint64_t{ offset } + 4 > moved(at.section, static_cast<std::uint32_t>(image.sections[at.section].size())))
        {
            fail(Gr2Error::InvalidMesh);
        }
        put32(data, offset, value, pieces.bigEndian);
    };
    write(plus(verticesAt, 4), static_cast<std::uint32_t>(mesh.vertices.size()));
    write(plus(topologyAt, indices16.offset), static_cast<std::uint32_t>(mesh.indices.size()));
    write(plus(groupAt, triFirst.offset), 0);
    write(plus(groupAt, triCount.offset), static_cast<std::uint32_t>(mesh.indices.size() / 3));
    for (std::uint32_t axis = 0; axis < 3; ++axis)
    {
        write(plus(bindingAt, boxMinimum.offset + axis * 4), std::bit_cast<std::uint32_t>(minimum[axis]));
        write(plus(bindingAt, boxMaximum.offset + axis * 4), std::bit_cast<std::uint32_t>(maximum[axis]));
    }
    auto out = assemble(pieces);
    if (out.size() > kGr2MaximumFileBytes)
    {
        return std::unexpected(Gr2Error::TooLarge);
    }
    return out;
}
catch (const Failure& failure)
{
    return std::unexpected(failure.error);
}

namespace
{

constexpr std::size_t   kWeightedVertexBytes = 68;
constexpr std::uint32_t kMemberNormalUInt8   = 14;

struct VertexMember
{
    std::string_view name;
    std::uint32_t    type  = 0;
    std::uint32_t    width = 0;
};

constexpr VertexMember kWeightedMembers[] = { { "Position", kMemberReal32, 3 }, { "BoneWeights", kMemberNormalUInt8, 4 }, { "BoneIndices", kMemberUInt8, 4 }, { "Normal", kMemberReal32, 3 }, { "Tangent", kMemberReal32, 3 }, { "Binormal", kMemberReal32, 3 }, { "TextureCoordinates0", kMemberReal32, 3 } };

struct Splice
{
    std::uint32_t          section = 0;
    std::uint32_t          start   = 0;
    std::uint32_t          end     = 0;
    std::vector<std::byte> bytes;
};

std::uint32_t spliced(std::span<const Splice> splices, std::uint32_t section, std::uint32_t offset)
{
    std::int64_t moved = offset;
    for (const auto& run : splices)
    {
        if (run.section == section && offset >= run.end)
        {
            moved += static_cast<std::int64_t>(run.bytes.size()) - (run.end - run.start);
        }
    }
    if (moved < 0 || moved > UINT32_MAX)
    {
        fail(Gr2Error::TooLarge);
    }
    return static_cast<std::uint32_t>(moved);
}

void splice(Pieces& pieces, std::span<const Splice> splices)
{
    const auto inside = [&](std::uint32_t section, std::uint32_t offset, bool atStart)
    {
        return std::ranges::any_of(splices, [&](const Splice& run)
                                   {
                                       return run.section == section && offset < run.end && (offset > run.start || (atStart && offset == run.start));
                                   });
    };
    const auto big = pieces.bigEndian;
    for (std::uint32_t section = 0; section < kSectionCount; ++section)
    {
        auto& pointers = pieces.sections[section].pointers;
        for (std::size_t at = 0; at < pointers.size(); at += kPointerFixupBytes)
        {
            const auto source        = get32(pointers, at, big);
            const auto targetSection = get32(pointers, at + 4, big);
            const auto target        = get32(pointers, at + 8, big);
            if (inside(section, source, true) || inside(targetSection, target, false))
            {
                fail(Gr2Error::InvalidMesh);
            }
            put32(pointers, at, spliced(splices, section, source), big);
            put32(pointers, at + 8, spliced(splices, targetSection, target), big);
        }
        auto& marshalling = pieces.sections[section].marshalling;
        for (std::size_t at = 0; at < marshalling.size(); at += kMarshallingFixupBytes)
        {
            const auto object      = get32(marshalling, at + 4, big);
            const auto typeSection = get32(marshalling, at + 8, big);
            const auto type        = get32(marshalling, at + 12, big);
            if (inside(section, object, false) || inside(typeSection, type, true))
            {
                fail(Gr2Error::InvalidMesh);
            }
            put32(marshalling, at + 4, spliced(splices, section, object), big);
            put32(marshalling, at + 12, spliced(splices, typeSection, type), big);
        }
        const auto record = kSectionTableOffset + section * kSectionRecordBytes;
        for (const std::size_t boundary : { record + 20, record + 24 })
        {
            put32(pieces.header, boundary, spliced(splices, section, get32(pieces.header, boundary, big)), big);
        }
    }
    for (const std::size_t reference : { kHeaderOffset + 20, kHeaderOffset + 28 })
    {
        const auto section = get32(pieces.header, reference, big);
        const auto offset  = get32(pieces.header, reference + 4, big);
        if (inside(section, offset, false))
        {
            fail(Gr2Error::InvalidMesh);
        }
        put32(pieces.header, reference + 4, spliced(splices, section, offset), big);
    }

    std::vector<const Splice*> order;
    for (const auto& run : splices)
    {
        order.push_back(&run);
    }
    std::ranges::sort(order, [](const Splice* a, const Splice* b)
                      {
                          return std::pair(a->section, a->start) > std::pair(b->section, b->start);
                      });
    for (std::size_t index = 0; index < order.size(); ++index)
    {
        const auto& run = *order[index];
        if (run.section >= kSectionCount || run.start > run.end || run.end > pieces.sections[run.section].data.size() || (index > 0 && order[index - 1]->section == run.section && order[index - 1]->start < run.end))
        {
            fail(Gr2Error::InvalidMesh);
        }
        auto& data = pieces.sections[run.section].data;
        data.erase(data.begin() + run.start, data.begin() + run.end);
        data.insert(data.begin() + run.start, run.bytes.begin(), run.bytes.end());
    }
}

bool emptyOrAbsent(const Objects& objects, const Image& image, Reference type, Reference at, std::string_view name)
{
    const auto field = objects.Optional(type, name, kMemberReferenceToArray);
    return !field || image.U32(plus(at, field->offset)) == 0;
}

std::uint32_t roundUp4(std::uint64_t value)
{
    const auto rounded = (value + 3) & ~std::uint64_t{ 3 };
    if (rounded > UINT32_MAX)
    {
        fail(Gr2Error::TooLarge);
    }
    return static_cast<std::uint32_t>(rounded);
}

} // namespace

std::expected<std::vector<std::byte>, Gr2Error> ReplaceGr2WeightedMesh(std::span<const std::byte> bytes, std::string_view name, const Gr2WeightedMesh& mesh)
try
{
    const auto image = ParseImage(bytes);
    if (image.stringDatabaseCrc != 0)
    {
        return std::unexpected(Gr2Error::MissingStringDatabase);
    }
    const auto normals = checkedNormals(mesh.vertices, mesh.indices);
    if (mesh.bones.empty() || mesh.bones.size() > kGr2MaximumBoneBindings)
    {
        return std::unexpected(Gr2Error::InvalidMesh);
    }
    for (const auto& vertex : mesh.vertices)
    {
        std::uint32_t sum = 0;
        for (std::size_t slot = 0; slot < 4; ++slot)
        {
            sum += vertex.weights[slot];
            if (vertex.weights[slot] != 0 && vertex.bones[slot] >= mesh.bones.size())
            {
                return std::unexpected(Gr2Error::InvalidMesh);
            }
        }
        if (sum != 255)
        {
            return std::unexpected(Gr2Error::InvalidMesh);
        }
    }

    const Objects objects(image);
    const auto    meshes     = objects.Find(image.rootType, "Meshes", kMemberArrayOfReferences);
    const auto    meshType   = objects.TypeOf(meshes);
    const auto    meshName   = objects.Find(meshType, "Name", kMemberString);
    const auto    vertexData = objects.Find(meshType, "PrimaryVertexData", kMemberReference);
    const auto    topology   = objects.Find(meshType, "PrimaryTopology", kMemberReference);
    const auto    meshCount  = image.U32(plus(image.rootObject, meshes.offset));
    if (meshCount > kGr2MaximumMeshes)
    {
        return std::unexpected(Gr2Error::TooManyItems);
    }
    std::optional<Reference>                     meshAt;
    std::vector<std::pair<Reference, Reference>> uses;
    for (std::uint32_t index = 0; index < meshCount; ++index)
    {
        const auto at = objects.Follow(plus(objects.Follow(plus(image.rootObject, meshes.offset + 4)), index * 4));
        if (objects.Text(plus(at, meshName.offset)) == name)
        {
            if (meshAt)
            {
                return std::unexpected(Gr2Error::InvalidMesh);
            }
            meshAt = at;
        }
        uses.emplace_back(objects.Follow(plus(at, vertexData.offset)), objects.Follow(plus(at, topology.offset)));
    }
    if (!meshAt)
    {
        return std::unexpected(Gr2Error::InvalidMesh);
    }
    const auto dataAt     = objects.Follow(plus(*meshAt, vertexData.offset));
    const auto topologyAt = objects.Follow(plus(*meshAt, topology.offset));
    if (std::ranges::count(uses, dataAt, &std::pair<Reference, Reference>::first) != 1 || std::ranges::count(uses, topologyAt, &std::pair<Reference, Reference>::second) != 1)
    {
        return std::unexpected(Gr2Error::InvalidMesh);
    }

    const auto dataType   = objects.TypeOf(vertexData);
    const auto vertices   = objects.Find(dataType, "Vertices", kMemberReferenceToVariantArray);
    const auto verticesAt = plus(dataAt, vertices.offset);
    const auto members    = ParseType(image, objects.Follow(verticesAt));
    bool       weighted   = members.size() == std::size(kWeightedMembers);
    for (std::size_t index = 0; weighted && index < members.size(); ++index)
    {
        weighted = members[index].type == kWeightedMembers[index].type && members[index].arrayWidth == kWeightedMembers[index].width && objects.Text(members[index].nameSlot) == kWeightedMembers[index].name;
    }
    const auto topologyType = objects.TypeOf(topology);
    const auto groups       = objects.Find(topologyType, "Groups", kMemberReferenceToArray);
    const auto indices32    = objects.Find(topologyType, "Indices", kMemberReferenceToArray);
    const auto indices16    = objects.Find(topologyType, "Indices16", kMemberReferenceToArray);
    const auto bindings     = objects.Find(meshType, "BoneBindings", kMemberReferenceToArray);
    const auto bindingCount = image.U32(plus(*meshAt, bindings.offset));
    bool       plain        = weighted && emptyOrAbsent(objects, image, dataType, dataAt, "VertexAnnotationSets") && emptyOrAbsent(objects, image, meshType, *meshAt, "MorphTargets") &&
                              image.U32(plus(topologyAt, groups.offset)) == 1 && image.U32(plus(topologyAt, indices32.offset)) == 0 && bindingCount != 0 && bindingCount <= kGr2MaximumBoneBindings;
    for (const std::string_view map : { "VertexToVertexMap", "VertexToTriangleMap", "SideToNeighborMap", "BonesForTriangle", "TriangleToBoneIndices", "TriAnnotationSets" })
    {
        plain = plain && emptyOrAbsent(objects, image, topologyType, topologyAt, map);
    }
    if (!plain)
    {
        return std::unexpected(Gr2Error::InvalidMesh);
    }
    const auto groupType   = objects.TypeOf(groups);
    const auto groupAt     = objects.Follow(plus(topologyAt, groups.offset + 4));
    const auto triFirst    = objects.Find(groupType, "TriFirst", kMemberInt32);
    const auto triCount    = objects.Find(groupType, "TriCount", kMemberInt32);
    const auto bindingType = objects.TypeOf(bindings);
    const auto bindingAt   = objects.Follow(plus(*meshAt, bindings.offset + 4));
    const auto bindingSize = objects.SizeOf(bindingType);
    const auto boneName    = objects.Find(bindingType, "BoneName", kMemberString);
    const auto boxMinimum  = objects.Find(bindingType, "OBBMin", kMemberReal32);
    const auto boxMaximum  = objects.Find(bindingType, "OBBMax", kMemberReal32);
    if (boxMinimum.width != 3 || boxMaximum.width != 3)
    {
        return std::unexpected(Gr2Error::InvalidMesh);
    }
    std::vector<std::string> bound;
    for (std::uint32_t index = 0; index < bindingCount; ++index)
    {
        const auto at = plus(bindingAt, index * bindingSize);
        if (!emptyOrAbsent(objects, image, bindingType, at, "TriangleIndices"))
        {
            return std::unexpected(Gr2Error::InvalidMesh);
        }
        bound.push_back(objects.Text(plus(at, boneName.offset)));
    }
    std::vector<std::uint8_t> bindingOf;
    for (const auto& bone : mesh.bones)
    {
        const auto found = std::ranges::find(bound, bone);
        if (found == bound.end())
        {
            return std::unexpected(Gr2Error::InvalidMesh);
        }
        bindingOf.push_back(static_cast<std::uint8_t>(found - bound.begin()));
    }

    const auto skeletons     = objects.Find(image.rootType, "Skeletons", kMemberArrayOfReferences);
    const auto skeletonType  = objects.TypeOf(skeletons);
    const auto skeletonCount = image.U32(plus(image.rootObject, skeletons.offset));
    const auto bones         = objects.Find(skeletonType, "Bones", kMemberReferenceToArray);
    const auto boneType      = objects.TypeOf(bones);
    const auto boneSize      = objects.SizeOf(boneType);
    const auto boneNameField = objects.Find(boneType, "Name", kMemberString);
    const auto inverseWorld  = objects.Find(boneType, "InverseWorldTransform", kMemberReal32);
    if (skeletonCount > kGr2MaximumSkeletons || inverseWorld.width != 16)
    {
        return std::unexpected(Gr2Error::InvalidMesh);
    }
    const auto inverseOf = [&](std::string_view bone) -> std::array<float, 16>
    {
        for (std::uint32_t skeleton = 0; skeleton < skeletonCount; ++skeleton)
        {
            const auto at    = objects.Follow(plus(objects.Follow(plus(image.rootObject, skeletons.offset + 4)), skeleton * 4));
            const auto count = image.U32(plus(at, bones.offset));
            if (count > kGr2MaximumBones)
            {
                fail(Gr2Error::TooManyItems);
            }
            for (std::uint32_t index = 0; count != 0 && index < count; ++index)
            {
                const auto boneAt = plus(objects.Follow(plus(at, bones.offset + 4)), index * boneSize);
                if (objects.Text(plus(boneAt, boneNameField.offset)) == bone)
                {
                    std::array<float, 16> matrix{};
                    for (std::uint32_t value = 0; value < 16; ++value)
                    {
                        matrix[value] = std::bit_cast<float>(image.U32(plus(boneAt, inverseWorld.offset + value * 4)));
                    }
                    return matrix;
                }
            }
        }
        fail(Gr2Error::InvalidMesh);
    };

    auto                                                  pieces = takeApart(bytes);
    const auto                                            big    = pieces.bigEndian;
    const auto                                            frames = surfaceFrames(mesh.vertices, mesh.indices, normals);
    std::vector<std::optional<std::array<float, 16>>>     inverses(bindingCount);
    std::vector<std::optional<std::pair<Vector, Vector>>> boxes(bindingCount);
    std::vector<std::byte>                                vertexBytes(mesh.vertices.size() * kWeightedVertexBytes);
    for (std::size_t index = 0; index < mesh.vertices.size(); ++index)
    {
        const auto& vertex = mesh.vertices[index];
        const auto  at     = index * kWeightedVertexBytes;
        // Largest weight first, as the exporter stores them. A slot without weight names binding 0.
        std::array<std::pair<std::uint8_t, std::uint8_t>, 4> influences{};
        for (std::size_t slot = 0; slot < 4; ++slot)
        {
            influences[slot] = { vertex.weights[slot], vertex.weights[slot] != 0 ? bindingOf[vertex.bones[slot]] : std::uint8_t{ 0 } };
        }
        std::ranges::stable_sort(influences, std::greater{}, &std::pair<std::uint8_t, std::uint8_t>::first);
        const std::array<float, 12> values{ normals[index][0], normals[index][1], normals[index][2], frames[index].tangent[0], frames[index].tangent[1], frames[index].tangent[2], frames[index].binormal[0], frames[index].binormal[1], frames[index].binormal[2], vertex.textureCoordinate[0], vertex.textureCoordinate[1], 0.0F };
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            put32(vertexBytes, at + axis * 4, std::bit_cast<std::uint32_t>(vertex.position[axis]), big);
        }
        for (std::size_t slot = 0; slot < 4; ++slot)
        {
            vertexBytes[at + 12 + slot] = static_cast<std::byte>(influences[slot].first);
            vertexBytes[at + 16 + slot] = static_cast<std::byte>(influences[slot].second);
        }
        for (std::size_t value = 0; value < values.size(); ++value)
        {
            put32(vertexBytes, at + 20 + value * 4, std::bit_cast<std::uint32_t>(values[value]), big);
        }
        for (const auto& [weight, binding] : influences)
        {
            if (weight == 0)
            {
                continue;
            }
            auto& inverse = inverses[binding];
            if (!inverse)
            {
                inverse = inverseOf(bound[binding]);
            }
            const auto& m = *inverse;
            const auto& p = vertex.position;
            Vector      local{};
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                local[axis] = p[0] * m[axis] + p[1] * m[4 + axis] + p[2] * m[8 + axis] + m[12 + axis];
            }
            auto& box = boxes[binding];
            if (!box)
            {
                box.emplace(local, local);
            }
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                box->first[axis]  = std::min(box->first[axis], local[axis]);
                box->second[axis] = std::max(box->second[axis], local[axis]);
            }
        }
    }

    const auto             oldVertexCount = image.U32(plus(verticesAt, 4));
    const auto             oldVertices    = objects.Follow(plus(verticesAt, 8));
    const auto             oldIndexCount  = image.U32(plus(topologyAt, indices16.offset));
    const auto             oldIndices     = objects.Follow(plus(topologyAt, indices16.offset + 4));
    const auto             indexSize      = pieces.sections[oldIndices.section].data.size();
    const auto             indexEnd       = std::min<std::uint64_t>(roundUp4(std::uint64_t{ oldIndices.offset } + std::uint64_t{ oldIndexCount } * 2), indexSize);
    std::vector<std::byte> indexBytes(roundUp4(std::uint64_t{ oldIndices.offset } + mesh.indices.size() * 2) - oldIndices.offset);
    for (std::size_t index = 0; index < mesh.indices.size(); ++index)
    {
        indexBytes[index * 2 + (big ? 0 : 1)] = static_cast<std::byte>(mesh.indices[index] >> 8U);
        indexBytes[index * 2 + (big ? 1 : 0)] = static_cast<std::byte>(mesh.indices[index] & 0xFFU);
    }
    const std::uint64_t vertexEnd = oldVertices.offset + std::uint64_t{ oldVertexCount } * kWeightedVertexBytes;
    // A fixup to the start of an empty run cannot be told from one to the data after it, so the run would move it.
    if (oldVertexCount == 0 || oldIndexCount == 0 || vertexEnd > pieces.sections[oldVertices.section].data.size() || oldIndices.offset + std::uint64_t{ oldIndexCount } * 2 > indexSize)
    {
        return std::unexpected(Gr2Error::InvalidMesh);
    }
    auto& marshalling = pieces.sections[oldVertices.section].marshalling;
    for (std::size_t at = 0; at < marshalling.size(); at += kMarshallingFixupBytes)
    {
        if (get32(marshalling, at + 4, big) == oldVertices.offset)
        {
            put32(marshalling, at, static_cast<std::uint32_t>(mesh.vertices.size()), big);
        }
    }
    const std::vector<Splice> runs{ { oldVertices.section, oldVertices.offset, static_cast<std::uint32_t>(vertexEnd), std::move(vertexBytes) },
                                    { oldIndices.section, oldIndices.offset, static_cast<std::uint32_t>(indexEnd), std::move(indexBytes) } };
    splice(pieces, runs);

    const auto write = [&](Reference at, std::uint32_t value)
    {
        auto&      data   = pieces.sections[at.section].data;
        const auto inNew  = std::ranges::any_of(runs, [&](const Splice& run)
                                                {
                                                   return run.section == at.section && at.offset < run.end && std::uint64_t{ at.offset } + 4 > run.start;
                                                });
        const auto offset = spliced(runs, at.section, at.offset);
        if (inNew || std::uint64_t{ offset } + 4 > data.size())
        {
            fail(Gr2Error::InvalidMesh);
        }
        put32(data, offset, value, big);
    };
    write(plus(verticesAt, 4), static_cast<std::uint32_t>(mesh.vertices.size()));
    write(plus(topologyAt, indices16.offset), static_cast<std::uint32_t>(mesh.indices.size()));
    write(plus(groupAt, triFirst.offset), 0);
    write(plus(groupAt, triCount.offset), static_cast<std::uint32_t>(mesh.indices.size() / 3));
    for (std::uint32_t index = 0; index < bindingCount; ++index)
    {
        if (!boxes[index])
        {
            continue;
        }
        const auto at = plus(bindingAt, index * bindingSize);
        for (std::uint32_t axis = 0; axis < 3; ++axis)
        {
            write(plus(at, boxMinimum.offset + axis * 4), std::bit_cast<std::uint32_t>(boxes[index]->first[axis]));
            write(plus(at, boxMaximum.offset + axis * 4), std::bit_cast<std::uint32_t>(boxes[index]->second[axis]));
        }
    }
    auto out = assemble(pieces);
    if (out.size() > kGr2MaximumFileBytes)
    {
        return std::unexpected(Gr2Error::TooLarge);
    }
    return out;
}
catch (const Failure& failure)
{
    return std::unexpected(failure.error);
}

namespace
{

// The faces of an OBJ text. Each corner holds its position, texture coordinate and normal index from 1, and its face's group number from 1, or 0 before any g line.
struct ObjFaces
{
    std::vector<Vector>                     positions;
    std::vector<Vector>                     normals;
    std::vector<std::array<float, 2>>       coordinates;
    std::vector<std::string>                groups;
    std::vector<std::array<std::size_t, 4>> corners;
    // The position number and bone name of each #bone line, and whether one was not of that shape.
    std::vector<std::pair<std::size_t, std::string>> boneLines;
    bool                                             badBoneLine = false;
};

std::optional<ObjFaces> readObj(std::string_view text)
{
    ObjFaces    obj;
    std::size_t group  = 0;
    const auto  number = [](std::string_view word, float& value)
    {
        const auto result = std::from_chars(word.data(), word.data() + word.size(), value);
        return result.ec == std::errc{} && result.ptr == word.data() + word.size() && std::isfinite(value);
    };
    while (!text.empty())
    {
        const auto end  = text.find('\n');
        auto       line = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        std::vector<std::string_view> words;
        const auto                    whole = line;
        auto                          rest  = line;
        while (true)
        {
            const auto begin = line.find_first_not_of(" \t\r");
            if (begin == std::string_view::npos || line[begin] == '#')
            {
                break;
            }
            const auto stop = line.find_first_of(" \t\r", begin);
            words.push_back(line.substr(begin, stop == std::string_view::npos ? stop : stop - begin));
            line.remove_prefix(stop == std::string_view::npos ? line.size() : stop);
            if (words.size() == 1)
            {
                rest = line;
            }
        }
        if (words.empty())
        {
            const auto begin   = whole.find_first_not_of(" \t\r");
            const auto comment = begin == std::string_view::npos ? std::string_view{} : whole.substr(begin);
            if (comment.starts_with("#bone") && (comment.size() == 5 || comment[5] == ' ' || comment[5] == '\t' || comment[5] == '\r'))
            {
                auto fields = comment.substr(5);
                fields.remove_prefix(std::min(fields.find_first_not_of(" \t\r"), fields.size()));
                const auto  stop   = fields.find_first_of(" \t\r");
                const auto  name   = stop == std::string_view::npos ? std::string_view{} : fields.substr(stop);
                const auto  from   = name.find_first_not_of(" \t\r");
                std::size_t vertex = 0;
                const auto  read   = std::from_chars(fields.data(), fields.data() + std::min(stop, fields.size()), vertex);
                if (from == std::string_view::npos || read.ec != std::errc{} || read.ptr != fields.data() + stop)
                {
                    obj.badBoneLine = true;
                }
                else
                {
                    obj.boneLines.emplace_back(vertex, std::string(name.substr(from, name.find_last_not_of(" \t\r") - from + 1)));
                }
            }
            continue;
        }
        if (words[0] == "g")
        {
            // A bone name may hold spaces, so the group is the rest of the line. A bare g line ends the group.
            if (words.size() < 2)
            {
                group = 0;
                continue;
            }
            const auto        first = rest.find_first_not_of(" \t\r");
            const auto        last  = rest.find_last_not_of(" \t\r");
            const std::string name(rest.substr(first, last - first + 1));
            auto              found = std::ranges::find(obj.groups, name);
            if (found == obj.groups.end())
            {
                found = obj.groups.insert(obj.groups.end(), name);
            }
            group = static_cast<std::size_t>(found - obj.groups.begin()) + 1;
            continue;
        }
        if (words[0] == "v" || words[0] == "vn" || words[0] == "vt")
        {
            const bool           two = words[0] == "vt";
            std::array<float, 3> values{};
            if (words.size() < (two ? 3U : 4U) || words.size() > 4)
            {
                return std::nullopt;
            }
            for (std::size_t index = 1; index < words.size(); ++index)
            {
                if (!number(words[index], values[index - 1]))
                {
                    return std::nullopt;
                }
            }
            if (two)
            {
                obj.coordinates.push_back({ values[0], 1.0F - values[1] });
            }
            else
            {
                (words[0] == "v" ? obj.positions : obj.normals).push_back(values);
            }
            continue;
        }
        if (words[0] != "f")
        {
            continue;
        }
        if (words.size() != 4)
        {
            return std::nullopt;
        }
        for (std::size_t corner = 1; corner < 4; ++corner)
        {
            std::array<std::size_t, 4> key{ 0, 0, 0, group };
            auto                       word = words[corner];
            for (std::size_t part = 0; part < 3; ++part)
            {
                const auto slash = word.find('/');
                const auto item  = word.substr(0, slash);
                const auto limit = part == 0 ? obj.positions.size() : part == 1 ? obj.coordinates.size()
                                                                                : obj.normals.size();
                const auto read  = std::from_chars(item.data(), item.data() + item.size(), key[part]);
                if ((slash == std::string_view::npos) != (part == 2) || read.ec != std::errc{} || read.ptr != item.data() + item.size() || key[part] == 0 || key[part] > limit)
                {
                    return std::nullopt;
                }
                word.remove_prefix(slash == std::string_view::npos ? word.size() : slash + 1);
            }
            obj.corners.push_back(key);
        }
    }
    if (obj.corners.empty())
    {
        return std::nullopt;
    }
    return obj;
}

template <std::size_t Parts, typename Mesh, typename Make>
bool shareCorners(const ObjFaces& obj, Mesh& mesh, Make make)
{
    std::map<std::array<std::size_t, Parts>, std::uint16_t> shared;
    for (const auto& corner : obj.corners)
    {
        std::array<std::size_t, Parts> key{};
        std::copy_n(corner.begin(), Parts, key.begin());
        auto found = shared.find(key);
        if (found == shared.end())
        {
            if (mesh.vertices.size() >= 65535)
            {
                return false;
            }
            found = shared.emplace(key, static_cast<std::uint16_t>(mesh.vertices.size())).first;
            mesh.vertices.push_back(make(corner));
        }
        mesh.indices.push_back(found->second);
    }
    return true;
}

} // namespace

std::optional<Gr2RigidMesh> ParseObjRigidMesh(std::string_view text)
{
    const auto   obj = readObj(text);
    Gr2RigidMesh mesh;
    if (!obj || !shareCorners<3>(*obj, mesh, [&](const std::array<std::size_t, 4>& corner)
                                 {
                                     return Gr2RigidVertex{ obj->positions[corner[0] - 1], obj->normals[corner[2] - 1], obj->coordinates[corner[1] - 1] };
                                 }))
    {
        return std::nullopt;
    }
    return mesh;
}

std::expected<Gr2WeightedMesh, Gr2ObjProblem> ReadObjWeightedMesh(std::string_view text)
{
    auto obj = readObj(text);
    if (!obj)
    {
        return std::unexpected(Gr2ObjProblem::Faces);
    }
    if (obj->badBoneLine)
    {
        return std::unexpected(Gr2ObjProblem::BoneLine);
    }
    // The bone a position vertex is given, as a group number from 1, or 0.
    std::vector<std::size_t> given(obj->positions.size() + 1, 0);
    for (const auto& [vertex, name] : obj->boneLines)
    {
        if (vertex == 0 || vertex > obj->positions.size())
        {
            return std::unexpected(Gr2ObjProblem::BoneVertex);
        }
        if (given[vertex] != 0)
        {
            return std::unexpected(Gr2ObjProblem::BoneRepeated);
        }
        auto found = std::ranges::find(obj->groups, name);
        if (found == obj->groups.end())
        {
            found = obj->groups.insert(obj->groups.end(), name);
        }
        given[vertex] = static_cast<std::size_t>(found - obj->groups.begin()) + 1;
    }
    // A given bone replaces the face's, so every corner of that vertex shares the one bone.
    for (auto& corner : obj->corners)
    {
        corner[3] = given[corner[0]] != 0 ? given[corner[0]] : corner[3];
    }
    if (obj->groups.size() > kGr2MaximumBoneBindings || std::ranges::any_of(obj->corners, [](const std::array<std::size_t, 4>& corner)
                                                                            {
                                                                                return corner[3] == 0;
                                                                            }))
    {
        return std::unexpected(Gr2ObjProblem::Faces);
    }
    Gr2WeightedMesh mesh;
    mesh.bones              = obj->groups;
    mesh.overriddenVertices = static_cast<std::uint32_t>(obj->boneLines.size());
    if (!shareCorners<4>(*obj, mesh, [&](const std::array<std::size_t, 4>& corner)
                         {
                             return Gr2WeightedVertex{ obj->positions[corner[0] - 1], obj->normals[corner[2] - 1], obj->coordinates[corner[1] - 1], { static_cast<std::uint8_t>(corner[3] - 1), 0, 0, 0 }, { 255, 0, 0, 0 } };
                         }))
    {
        return std::unexpected(Gr2ObjProblem::Faces);
    }
    return mesh;
}

std::optional<Gr2WeightedMesh> ParseObjWeightedMesh(std::string_view text)
{
    auto mesh = ReadObjWeightedMesh(text);
    return mesh ? std::optional(std::move(*mesh)) : std::nullopt;
}

namespace
{

class PoseText
{
public:
    explicit PoseText(std::string_view text)
    : text(text)
    {
    }

    std::optional<std::vector<Gr2PoseFrame>> Read()
    {
        std::vector<Gr2PoseFrame> frames;
        bool                      found = false;
        const bool                valid = object([&](const std::string& key)
                                                 {
                                      if (key != "frames")
                                      {
                                          return skip(0);
                                      }
                                      if (found)
                                      {
                                          return false;
                                      }
                                      found = true;
                                      return array([&]
                                                   {
                                                       Gr2PoseFrame frame;
                                                       if (!readFrame(frame))
                                                       {
                                                           return false;
                                                       }
                                                       frames.push_back(std::move(frame));
                                                       return true;
                                                   });
                                                 });
        skipSpace();
        if (!valid || !found || position != text.size())
        {
            return std::nullopt;
        }
        return frames;
    }

private:
    void skipSpace()
    {
        while (position < text.size() && (text[position] == ' ' || text[position] == '\t' || text[position] == '\r' || text[position] == '\n'))
        {
            ++position;
        }
    }

    bool take(char ch)
    {
        skipSpace();
        if (position < text.size() && text[position] == ch)
        {
            ++position;
            return true;
        }
        return false;
    }

    template <typename Member>
    bool object(Member&& member)
    {
        if (!take('{'))
        {
            return false;
        }
        if (take('}'))
        {
            return true;
        }
        std::unordered_set<std::string> keys;
        do
        {
            std::string key;
            if (!string(key, false) || !keys.insert(key).second || !take(':') || !member(key))
            {
                return false;
            }
        } while (take(','));
        return take('}');
    }

    template <typename Element>
    bool array(Element&& element)
    {
        if (!take('['))
        {
            return false;
        }
        if (take(']'))
        {
            return true;
        }
        do
        {
            if (!element())
            {
                return false;
            }
        } while (take(','));
        return take(']');
    }

    // A stored name takes one byte per \u escape, as the content commands write names, so it must be at most 00FF.
    // Other text, such as keys and skipped values, may hold any escape and keeps its code point as UTF-8.
    bool string(std::string& value, bool name)
    {
        if (!take('"'))
        {
            return false;
        }
        while (position < text.size())
        {
            const auto ch = text[position++];
            if (ch == '"')
            {
                return true;
            }
            if (static_cast<unsigned char>(ch) < 0x20)
            {
                return false;
            }
            if (ch != '\\')
            {
                value.push_back(ch);
                continue;
            }
            if (position >= text.size())
            {
                return false;
            }
            const auto                 escape = text[position++];
            constexpr std::string_view plain  = "\"\\/";
            if (plain.find(escape) != std::string_view::npos)
            {
                value.push_back(escape);
            }
            else if (escape == 'u')
            {
                std::uint32_t code = 0;
                const auto    read = position + 4 <= text.size() ? std::from_chars(text.data() + position, text.data() + position + 4, code, 16) : std::from_chars_result{ nullptr, std::errc::invalid_argument };
                if (read.ec != std::errc{} || read.ptr != text.data() + position + 4 || (name && code > 0xFF))
                {
                    return false;
                }
                position += 4;
                if (name || code <= 0xFF)
                {
                    value.push_back(static_cast<char>(code));
                }
                else
                {
                    value.push_back(static_cast<char>(code < 0x800 ? 0xC0 | (code >> 6) : 0xE0 | (code >> 12)));
                    if (code >= 0x800)
                    {
                        value.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                    }
                    value.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                }
            }
            else
            {
                constexpr std::string_view named = "bfnrt";
                constexpr std::string_view bytes = "\b\f\n\r\t";
                const auto                 found = named.find(escape);
                if (found == std::string_view::npos)
                {
                    return false;
                }
                value.push_back(bytes[found]);
            }
        }
        return false;
    }

    bool number(double& value)
    {
        skipSpace();
        const auto start  = position;
        const auto digits = [&]
        {
            const auto first = position;
            while (position < text.size() && text[position] >= '0' && text[position] <= '9')
            {
                ++position;
            }
            return position - first;
        };
        if (position < text.size() && text[position] == '-')
        {
            ++position;
        }
        const auto whole = position;
        if (digits() == 0 || (text[whole] == '0' && position - whole > 1))
        {
            return false;
        }
        if (position < text.size() && text[position] == '.')
        {
            ++position;
            if (digits() == 0)
            {
                return false;
            }
        }
        if (position < text.size() && (text[position] == 'e' || text[position] == 'E'))
        {
            ++position;
            if (position < text.size() && (text[position] == '+' || text[position] == '-'))
            {
                ++position;
            }
            if (digits() == 0)
            {
                return false;
            }
        }
        const auto read = std::from_chars(text.data() + start, text.data() + position, value);
        return read.ec == std::errc{} && read.ptr == text.data() + position && std::isfinite(value);
    }

    bool skip(std::uint32_t depth)
    {
        skipSpace();
        if (depth > 16 || position >= text.size())
        {
            return false;
        }
        if (text[position] == '{')
        {
            return object([&](const std::string&)
                          {
                              return skip(depth + 1);
                          });
        }
        if (text[position] == '[')
        {
            return array([&]
                         {
                             return skip(depth + 1);
                         });
        }
        if (text[position] == '"')
        {
            std::string ignored;
            return string(ignored, false);
        }
        for (const std::string_view word : { "true", "false", "null" })
        {
            if (text.substr(position).starts_with(word))
            {
                position += word.size();
                return true;
            }
        }
        double ignored = 0.0;
        return number(ignored);
    }

    bool readBone(Gr2PosedBone& bone)
    {
        bool       named  = false;
        bool       placed = false;
        bool       local  = false;
        const bool valid  = object([&](const std::string& key)
                                   {
                                      if (key == "name")
                                      {
                                          if (named)
                                          {
                                              return false;
                                          }
                                          named = true;
                                          return string(bone.name, true);
                                      }
                                      if (key != "world" && key != "local")
                                      {
                                          return skip(0);
                                      }
                                      if (key == "world" ? placed : local)
                                      {
                                          return false;
                                      }
                                      (key == "world" ? placed : local) = true;
                                      std::size_t cell                  = 0;
                                      return array([&]
                                                   {
                                                       double value = 0.0;
                                                       if (cell >= bone.world.size() || !number(value))
                                                       {
                                                           return false;
                                                       }
                                                       bone.world[cell] = static_cast<float>(value);
                                                       return std::isfinite(bone.world[cell++]);
                                                   }) &&
                                             cell == bone.world.size();
                                   });
        bone.form         = placed && local ? Gr2PoseForm::Both : local ? Gr2PoseForm::Local
                                                              : placed  ? Gr2PoseForm::World
                                                                        : Gr2PoseForm::Neither;
        return valid && named;
    }

    bool readFrame(Gr2PoseFrame& frame)
    {
        bool       timed  = false;
        bool       listed = false;
        const bool valid  = object([&](const std::string& key)
                                   {
                                      if (key == "time")
                                      {
                                          double value = 0.0;
                                          if (timed || !number(value))
                                          {
                                              return false;
                                          }
                                          timed      = true;
                                          frame.time = static_cast<float>(value);
                                          return std::isfinite(frame.time);
                                      }
                                      if (key != "bones")
                                      {
                                          return skip(0);
                                      }
                                      if (listed)
                                      {
                                          return false;
                                      }
                                      listed = true;
                                      return array([&]
                                                   {
                                                       Gr2PosedBone bone;
                                                       if (!readBone(bone))
                                                       {
                                                           return false;
                                                       }
                                                       frame.bones.push_back(std::move(bone));
                                                       return true;
                                                   });
                                   });
        return valid && timed && listed;
    }

    std::string_view text;
    std::size_t      position = 0;
};

using Matrix3 = std::array<double, 9>;
using Matrix4 = std::array<double, 16>;

constexpr float  kPoseTimeTolerance = 0.001F;
constexpr double kCellTolerance     = 1e-3;
constexpr double kConstantTolerance = 1e-4;
// What the written curves may differ from the authored local transforms at the frame times, as the reader decodes them: a position
// by this fraction of its axis range plus a floor, an orientation by this rotation angle in radians. The world matrix of every listed
// bone may then differ from the authored one by this much in translation and in each cell.
constexpr double           kPositionRelativeTolerance = 1e-3;
constexpr double           kPositionAbsoluteTolerance = 1e-3;
constexpr double           kOrientationTolerance      = 5e-4;
constexpr double           kWorldTranslationTolerance = 0.05;
constexpr double           kWorldCellTolerance        = 2e-3;
constexpr std::size_t      kMaximumPoseFrames         = 4096;
constexpr std::int64_t     kMaximumQuantized          = 65535;
constexpr std::string_view kCurvePrefix               = "CurveDataHeader_";

struct ClipFailure
{
    Gr2ClipProblem problem;
    std::string    bone;
};

[[noreturn]] void clipFail(Gr2ClipProblem problem, std::string bone = {})
{
    throw ClipFailure{ problem, std::move(bone) };
}

void put16(std::vector<std::byte>& bytes, std::size_t offset, std::uint32_t value, bool bigEndian)
{
    for (std::size_t byte = 0; byte < 2; ++byte)
    {
        bytes[offset + byte] = static_cast<std::byte>((value >> ((bigEndian ? 1 - byte : byte) * 8)) & 0xFFU);
    }
}

// The cells of a pose, which hold the translation in the last row, as a matrix for column vectors.
Matrix4 matrixOfCells(const std::array<float, 16>& cells)
{
    Matrix4 matrix{};
    for (std::size_t cell = 0; cell < 16; ++cell)
    {
        matrix[(cell % 4) * 4 + cell / 4] = cells[cell];
    }
    return matrix;
}

Matrix4 multiplied(const Matrix4& left, const Matrix4& right)
{
    Matrix4 result{};
    for (std::size_t row = 0; row < 4; ++row)
    {
        for (std::size_t column = 0; column < 4; ++column)
        {
            for (std::size_t inner = 0; inner < 4; ++inner)
            {
                result[row * 4 + column] += left[row * 4 + inner] * right[inner * 4 + column];
            }
        }
    }
    return result;
}

std::optional<Matrix3> inverted(const Matrix3& m)
{
    const double first  = m[4] * m[8] - m[5] * m[7];
    const double second = m[5] * m[6] - m[3] * m[8];
    const double third  = m[3] * m[7] - m[4] * m[6];
    const double det    = m[0] * first + m[1] * second + m[2] * third;
    if (!(std::abs(det) > 1e-12))
    {
        return std::nullopt;
    }
    return Matrix3{ first / det,
                    (m[2] * m[7] - m[1] * m[8]) / det,
                    (m[1] * m[5] - m[2] * m[4]) / det,
                    second / det,
                    (m[0] * m[8] - m[2] * m[6]) / det,
                    (m[2] * m[3] - m[0] * m[5]) / det,
                    third / det,
                    (m[1] * m[6] - m[0] * m[7]) / det,
                    (m[0] * m[4] - m[1] * m[3]) / det };
}

std::optional<Matrix4> invertedAffine(const Matrix4& m)
{
    const auto inverse = inverted({ m[0], m[1], m[2], m[4], m[5], m[6], m[8], m[9], m[10] });
    if (!inverse)
    {
        return std::nullopt;
    }
    Matrix4 result{};
    for (std::size_t row = 0; row < 3; ++row)
    {
        for (std::size_t column = 0; column < 3; ++column)
        {
            result[row * 4 + column] = (*inverse)[row * 3 + column];
        }
        result[row * 4 + 3] = -((*inverse)[row * 3] * m[3] + (*inverse)[row * 3 + 1] * m[7] + (*inverse)[row * 3 + 2] * m[11]);
    }
    result[15] = 1.0;
    return result;
}

// x, y, z, w of a rotation matrix as Gr2Transform's orientation builds it.
std::array<double, 4> quaternionOf(const Matrix3& r)
{
    std::array<double, 4> q{};
    const double          trace = r[0] + r[4] + r[8];
    if (trace > 0.0)
    {
        const double s = std::sqrt(trace + 1.0) * 2.0;
        q              = { (r[7] - r[5]) / s, (r[2] - r[6]) / s, (r[3] - r[1]) / s, 0.25 * s };
    }
    else if (r[0] > r[4] && r[0] > r[8])
    {
        const double s = std::sqrt(1.0 + r[0] - r[4] - r[8]) * 2.0;
        q              = { 0.25 * s, (r[1] + r[3]) / s, (r[2] + r[6]) / s, (r[7] - r[5]) / s };
    }
    else if (r[4] > r[8])
    {
        const double s = std::sqrt(1.0 + r[4] - r[0] - r[8]) * 2.0;
        q              = { (r[1] + r[3]) / s, 0.25 * s, (r[5] + r[7]) / s, (r[2] - r[6]) / s };
    }
    else
    {
        const double s = std::sqrt(1.0 + r[8] - r[0] - r[4]) * 2.0;
        q              = { (r[2] + r[6]) / s, (r[5] + r[7]) / s, 0.25 * s, (r[3] - r[1]) / s };
    }
    const double length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (double& value : q)
    {
        value /= length;
    }
    return q;
}

struct LocalKey
{
    std::array<double, 3> position{};
    std::array<double, 4> orientation{};
};

// The local transform that the reader composes, a rotation times the track's scale and shear, then the position, which puts the world matrix on its parent's.
LocalKey localKeyOf(const Matrix4& parentInverse, const Matrix4& world, const std::array<float, 9>& scaleShear, const std::string& bone)
{
    const auto    local   = multiplied(parentInverse, world);
    const auto    inverse = inverted({ scaleShear[0], scaleShear[1], scaleShear[2], scaleShear[3], scaleShear[4], scaleShear[5], scaleShear[6], scaleShear[7], scaleShear[8] });
    const Matrix3 block{ local[0], local[1], local[2], local[4], local[5], local[6], local[8], local[9], local[10] };
    if (!inverse)
    {
        clipFail(Gr2ClipProblem::ScaleShear, bone);
    }
    Matrix3 rotation{};
    for (std::size_t row = 0; row < 3; ++row)
    {
        for (std::size_t column = 0; column < 3; ++column)
        {
            for (std::size_t inner = 0; inner < 3; ++inner)
            {
                rotation[row * 3 + column] += block[row * 3 + inner] * (*inverse)[inner * 3 + column];
            }
        }
    }
    double deviation = 0.0;
    for (std::size_t row = 0; row < 3; ++row)
    {
        for (std::size_t column = 0; column < 3; ++column)
        {
            double product = row == column ? -1.0 : 0.0;
            for (std::size_t inner = 0; inner < 3; ++inner)
            {
                product += rotation[inner * 3 + row] * rotation[inner * 3 + column];
            }
            deviation = std::max(deviation, std::abs(product));
        }
    }
    const double det = rotation[0] * (rotation[4] * rotation[8] - rotation[5] * rotation[7]) - rotation[1] * (rotation[3] * rotation[8] - rotation[5] * rotation[6]) + rotation[2] * (rotation[3] * rotation[7] - rotation[4] * rotation[6]);
    if (!(deviation <= kCellTolerance) || !(det > 0.0))
    {
        clipFail(Gr2ClipProblem::ScaleShear, bone);
    }
    return { { local[3], local[7], local[11] }, quaternionOf(rotation) };
}

// The widths and offsets of the first eight rows of the reader's quaternion range table, tried narrowest first.
struct QuaternionRange
{
    double width  = 0.0;
    double offset = 0.0;
};

constexpr double                         kHalfRoot = 0.707106781;
constexpr std::array<QuaternionRange, 8> kQuaternionRanges{ { { kHalfRoot * 2.0, -kHalfRoot },
                                                              { kHalfRoot, -kHalfRoot * 0.5 },
                                                              { kHalfRoot * 0.5, -kHalfRoot * 0.75 },
                                                              { kHalfRoot * 0.5, -kHalfRoot * 0.25 },
                                                              { kHalfRoot * 0.5, kHalfRoot * 0.25 },
                                                              { kHalfRoot * 0.25, -kHalfRoot * 0.25 },
                                                              { kHalfRoot * 0.25, -kHalfRoot * 0.125 },
                                                              { kHalfRoot * 0.25, 0.0 } } };
constexpr std::array<std::size_t, 8>     kNarrowestFirst{ 5, 6, 7, 2, 3, 4, 1, 0 };

struct KeyedCurve
{
    // Knots, then the controls of each knot in turn.
    std::vector<std::uint16_t> values;
    std::uint16_t              entries          = 0;
    float                      oneOverKnotScale = 0.0F;
    std::array<float, 3>       scales{};
    std::array<float, 3>       offsets{};
};

float decodedKnot(std::int64_t knot, float scale)
{
    return static_cast<float>(static_cast<double>(knot) / static_cast<double>(scale));
}

// The knot scale whose last knot decodes closest to the duration. The reader evaluates the last frame time as the last row
// only when no knot lies past it, so the closer the better. A vector curve stores the high word of the float only.
float chooseKnotScale(double duration, bool highWordOnly)
{
    const auto ideal = static_cast<float>(static_cast<double>(kMaximumQuantized) / duration);
    if (!std::isfinite(ideal) || !(ideal > 0.0F))
    {
        clipFail(Gr2ClipProblem::Frames);
    }
    std::vector<float> candidates;
    if (highWordOnly)
    {
        const auto high = std::bit_cast<std::uint32_t>(ideal) & 0xFFFF0000U;
        for (std::uint32_t step = 0; step < 4 && high > step * 0x10000U; ++step)
        {
            candidates.push_back(std::bit_cast<float>(high - step * 0x10000U));
        }
    }
    else
    {
        float below = ideal;
        float above = ideal;
        candidates.push_back(ideal);
        for (int step = 0; step < 32; ++step)
        {
            below = std::nextafter(below, 0.0F);
            above = std::nextafter(above, INFINITY);
            candidates.push_back(below);
            candidates.push_back(above);
        }
    }
    float  best  = 0.0F;
    double least = INFINITY;
    for (const float candidate : candidates)
    {
        const auto last  = std::min<std::int64_t>(std::llround(duration * static_cast<double>(candidate)), kMaximumQuantized);
        const auto error = std::abs(static_cast<double>(decodedKnot(last, candidate)) - static_cast<double>(static_cast<float>(duration)));
        if (error < least)
        {
            least = error;
            best  = candidate;
        }
    }
    return best;
}

// The first knot is 0. Every decoded knot must be later than the one before.
std::vector<std::uint16_t> quantizedKnots(std::span<const double> times, float scale)
{
    std::vector<std::uint16_t> knots;
    std::vector<double>        decoded;
    for (std::size_t index = 0; index < times.size(); ++index)
    {
        const auto value = index == 0 ? std::int64_t{ 0 } : std::min<std::int64_t>(std::llround(times[index] * static_cast<double>(scale)), kMaximumQuantized);
        if (!knots.empty() && value <= knots.back())
        {
            clipFail(Gr2ClipProblem::Frames);
        }
        knots.push_back(static_cast<std::uint16_t>(value));
        decoded.push_back(decodedKnot(value, scale));
        if (decoded.size() > 1 && !(decoded.back() > decoded[decoded.size() - 2]))
        {
            clipFail(Gr2ClipProblem::Frames);
        }
    }
    return knots;
}

std::int64_t quantized(double value, double offset, double scale, std::int64_t most)
{
    return scale > 0.0 ? std::clamp<std::int64_t>(std::llround((value - offset) / scale), 0, most) : 0;
}

KeyedCurve quaternionCurve(std::span<const double> times, std::span<const std::array<double, 4>> keys)
{
    constexpr std::int64_t mask = 0x7FFF;
    KeyedCurve             curve;
    curve.oneOverKnotScale = chooseKnotScale(times.back(), false);
    curve.values           = quantizedKnots(times, curve.oneOverKnotScale);
    std::vector<std::size_t> largest(keys.size());
    std::array<double, 4>    low{ INFINITY, INFINITY, INFINITY, INFINITY };
    std::array<double, 4>    high{ -INFINITY, -INFINITY, -INFINITY, -INFINITY };
    for (std::size_t key = 0; key < keys.size(); ++key)
    {
        for (std::size_t component = 0; component < 4; ++component)
        {
            largest[key] = std::abs(keys[key][component]) > std::abs(keys[key][largest[key]]) ? component : largest[key];
        }
        for (std::size_t component = 0; component < 4; ++component)
        {
            if (component != largest[key])
            {
                low[component]  = std::min(low[component], keys[key][component]);
                high[component] = std::max(high[component], keys[key][component]);
            }
        }
    }
    // A component that is the largest of every key is never stored, and the widest range does for it.
    std::array<std::size_t, 4> rows{};
    for (std::size_t component = 0; component < 4; ++component)
    {
        for (std::size_t candidate = 0; low[component] <= high[component] && candidate < kNarrowestFirst.size(); ++candidate)
        {
            const auto& range = kQuaternionRanges[kNarrowestFirst[candidate]];
            if (low[component] >= range.offset && high[component] <= range.offset + range.width)
            {
                rows[component] = kNarrowestFirst[candidate];
                break;
            }
        }
        curve.entries = static_cast<std::uint16_t>(curve.entries | (rows[component] << (component * 4)));
    }
    for (std::size_t key = 0; key < keys.size(); ++key)
    {
        std::array<std::uint32_t, 3> stored{};
        for (std::size_t source = 0; source < 3; ++source)
        {
            const auto  target = (largest[key] + 1 + source) & 3U;
            const auto& range  = kQuaternionRanges[rows[target]];
            stored[source]     = static_cast<std::uint32_t>(quantized(keys[key][target], range.offset, range.width / static_cast<double>(mask), mask));
        }
        stored[0] |= (keys[key][largest[key]] < 0.0 ? 1U : 0U) << 15U;
        stored[1] |= static_cast<std::uint32_t>(largest[key] >> 1U) << 15U;
        stored[2] |= static_cast<std::uint32_t>(largest[key] & 1U) << 15U;
        curve.values.insert(curve.values.end(), stored.begin(), stored.end());
    }
    return curve;
}

KeyedCurve vectorCurve(std::span<const double> times, std::span<const std::array<double, 3>> keys)
{
    KeyedCurve curve;
    curve.oneOverKnotScale     = chooseKnotScale(times.back(), true);
    curve.values               = quantizedKnots(times, curve.oneOverKnotScale);
    std::array<double, 3> low  = keys[0];
    std::array<double, 3> high = keys[0];
    for (const auto& key : keys)
    {
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            low[axis]  = std::min(low[axis], key[axis]);
            high[axis] = std::max(high[axis], key[axis]);
        }
    }
    for (std::size_t axis = 0; axis < 3; ++axis)
    {
        curve.offsets[axis] = static_cast<float>(low[axis]);
        curve.scales[axis]  = static_cast<float>((high[axis] - curve.offsets[axis]) / static_cast<double>(kMaximumQuantized));
    }
    for (const auto& key : keys)
    {
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            curve.values.push_back(static_cast<std::uint16_t>(quantized(key[axis], curve.offsets[axis], curve.scales[axis], kMaximumQuantized)));
        }
    }
    return curve;
}

struct Codec
{
    Reference type;
    Reference object;
    // The format byte of a curve built from another codec's object.
    std::optional<std::uint8_t> format;
};

struct TrackGroupAt
{
    Reference              object;
    std::vector<Reference> tracks;
    std::uint32_t          orientation = 0;
    std::uint32_t          position    = 0;
    std::uint32_t          scaleShear  = 0;
};

// Each offset is the curve's variant reference, a type slot with the object slot four bytes after it.
std::vector<TrackGroupAt> findTrackGroups(const Image& image, const Objects& objects)
{
    const auto groups = objects.Find(image.rootType, "TrackGroups", kMemberArrayOfReferences);
    const auto count  = image.U32(plus(image.rootObject, groups.offset));
    if (count > kGr2MaximumTrackGroups)
    {
        fail(Gr2Error::TooManyItems);
    }
    const auto tracks    = objects.Find(objects.TypeOf(groups), "TransformTracks", kMemberReferenceToArray);
    const auto trackType = objects.TypeOf(tracks);
    const auto trackSize = objects.SizeOf(trackType);
    const auto slot      = [&](std::string_view name)
    {
        const auto holder = objects.Find(trackType, name, kMemberInline);
        return holder.offset + objects.Find(objects.TypeOf(holder), "CurveData", kMemberVariantReference).offset;
    };
    TrackGroupAt shape;
    shape.orientation = slot("OrientationCurve");
    shape.position    = slot("PositionCurve");
    shape.scaleShear  = slot("ScaleShearCurve");

    std::vector<TrackGroupAt> found;
    for (std::uint32_t group = 0; group < count; ++group)
    {
        const auto at = objects.Follow(plus(objects.Follow(plus(image.rootObject, groups.offset + 4)), group * 4));
        const auto n  = image.U32(plus(at, tracks.offset));
        if (n > kGr2MaximumTracks)
        {
            fail(Gr2Error::TooManyItems);
        }
        auto& item  = found.emplace_back(shape);
        item.object = at;
        for (std::uint32_t track = 0; n != 0 && track < n; ++track)
        {
            item.tracks.push_back(plus(objects.Follow(plus(at, tracks.offset + 4)), track * trackSize));
        }
    }
    return found;
}

std::map<std::string, Codec, std::less<>> findCodecs(const Image& image, const Objects& objects, std::span<const TrackGroupAt> groups)
{
    std::map<std::string, Codec, std::less<>> codecs;
    for (const auto& group : groups)
    {
        for (const auto track : group.tracks)
        {
            for (const auto slot : { group.orientation, group.position, group.scaleShear })
            {
                const auto type   = image.Pointer(plus(track, slot));
                const auto object = image.Pointer(plus(track, slot + 4));
                if (!type || !object)
                {
                    continue;
                }
                const auto members = ParseType(image, *type);
                if (members.empty() || members[0].type != kMemberInline)
                {
                    continue;
                }
                const auto name = objects.Text(members[0].nameSlot);
                if (name.starts_with(kCurvePrefix))
                {
                    codecs.try_emplace(name.substr(kCurvePrefix.size()), Codec{ *type, *object, std::nullopt });
                }
            }
        }
    }
    return codecs;
}

// New objects follow the section's other data, which is the byte run that the marshalling fixups cover. A big-endian file marshals each one,
// and the arrays of 16 bit values with the element type, so this reader's byte swaps place them. An object is built from the normalized
// image, whichever run its template sits in, and stored for the byte run by swapping each member at its own width.
class ClipWriter
{
public:
    ClipWriter(const Image& image, const Objects& objects, Pieces& pieces, std::uint32_t section)
    : image(image)
    , objects(objects)
    , pieces(pieces)
    , section(section)
    , big(pieces.bigEndian)
    {
    }

    Reference Constant(const Codec& codec, std::span<const double> values)
    {
        auto       object   = clone(codec, {});
        const auto controls = objects.Find(codec.type, "Controls", kMemberReal32);
        if (controls.width != values.size())
        {
            fail(Gr2Error::InvalidCurve);
        }
        object[1] = std::byte{ 0 };
        for (std::size_t index = 0; index < values.size(); ++index)
        {
            put32(object, controls.offset + index * 4, std::bit_cast<std::uint32_t>(static_cast<float>(values[index])), false);
        }
        const auto at = place(stored(object, codec.type));
        marshal(at, codec.type, 1);
        return at;
    }

    Reference Keyed(const Codec& codec, const KeyedCurve& curve, bool quaternion)
    {
        auto       object  = clone(codec, "KnotsControls");
        const auto array   = objects.Find(codec.type, "KnotsControls", kMemberReferenceToArray);
        const auto element = objects.TypeOf(array);
        const auto members = ParseType(image, element);
        if (members.size() != 1 || members[0].type != kMemberUInt16 || members[0].arrayWidth != 1)
        {
            fail(Gr2Error::UnsupportedCurve);
        }
        object[1] = std::byte{ 1 };
        if (codec.format)
        {
            object[0] = std::byte{ *codec.format };
        }
        if (quaternion)
        {
            put16(object, objects.Find(codec.type, "ScaleOffsetTableEntries", kMemberUInt16).offset, curve.entries, false);
            put32(object, objects.Find(codec.type, "OneOverKnotScale", kMemberReal32).offset, std::bit_cast<std::uint32_t>(curve.oneOverKnotScale), false);
        }
        else
        {
            const auto scales  = objects.Find(codec.type, "ControlScales", kMemberReal32);
            const auto offsets = objects.Find(codec.type, "ControlOffsets", kMemberReal32);
            if (scales.width != 3 || offsets.width != 3)
            {
                fail(Gr2Error::InvalidCurve);
            }
            put16(object, objects.Find(codec.type, "OneOverKnotScaleTrunc", kMemberUInt16).offset, std::bit_cast<std::uint32_t>(curve.oneOverKnotScale) >> 16U, false);
            for (std::uint32_t axis = 0; axis < 3; ++axis)
            {
                put32(object, scales.offset + axis * 4, std::bit_cast<std::uint32_t>(curve.scales[axis]), false);
                put32(object, offsets.offset + axis * 4, std::bit_cast<std::uint32_t>(curve.offsets[axis]), false);
            }
        }
        const auto count = static_cast<std::uint32_t>(curve.values.size());
        put32(object, array.offset, count, false);
        std::vector<std::byte> values(curve.values.size() * 2);
        for (std::size_t index = 0; index < curve.values.size(); ++index)
        {
            put16(values, index * 2, curve.values[index], big);
        }
        const auto at       = place(stored(object, codec.type));
        const auto valuesAt = place(values);
        Point(plus(at, array.offset + 4), valuesAt);
        marshal(at, codec.type, 1);
        marshal(valuesAt, element, count);
        return at;
    }

    // Moves the slot's pointer fixup, or adds one when the slot was null.
    void Point(Reference slot, Reference target)
    {
        auto& table = pieces.sections[slot.section].pointers;
        bool  moved = false;
        for (std::size_t at = 0; at < table.size(); at += kPointerFixupBytes)
        {
            if (get32(table, at, big) == slot.offset)
            {
                put32(table, at + 4, target.section, big);
                put32(table, at + 8, target.offset, big);
                moved = true;
            }
        }
        if (!moved)
        {
            const auto base = table.size();
            table.resize(base + kPointerFixupBytes);
            put32(table, base, slot.offset, big);
            put32(table, base + 4, target.section, big);
            put32(table, base + 8, target.offset, big);
        }
        touched[slot.section] = true;
    }

    // Keeps each touched table in the order of its slots, as the files this reads store them.
    void Finish()
    {
        for (std::uint32_t index = 0; index < kSectionCount; ++index)
        {
            auto& table = pieces.sections[index].pointers;
            if (!touched[index])
            {
                continue;
            }
            std::vector<std::array<std::byte, kPointerFixupBytes>> records(table.size() / kPointerFixupBytes);
            for (std::size_t record = 0; record < records.size(); ++record)
            {
                std::copy_n(table.begin() + static_cast<std::ptrdiff_t>(record * kPointerFixupBytes), kPointerFixupBytes, records[record].begin());
            }
            std::ranges::stable_sort(records, [&](const auto& left, const auto& right)
                                     {
                                         return get32(left, 0, big) < get32(right, 0, big);
                                     });
            for (std::size_t record = 0; record < records.size(); ++record)
            {
                std::ranges::copy(records[record], table.begin() + static_cast<std::ptrdiff_t>(record * kPointerFixupBytes));
            }
        }
    }

private:
    // The bytes of the template object as the reader sees them. Only the named array may hold a pointer, because the copy
    // carries no pointer fixups of its own.
    std::vector<std::byte> clone(const Codec& codec, std::string_view array) const
    {
        keepsOnly(codec.type, array, 0);
        const auto  size = objects.SizeOf(codec.type);
        const auto& data = image.sections[codec.object.section];
        if (size < 2 || codec.object.offset > data.size() || data.size() - codec.object.offset < size)
        {
            fail(Gr2Error::InvalidReference);
        }
        return std::vector<std::byte>(data.begin() + codec.object.offset, data.begin() + codec.object.offset + size);
    }

    static bool holdsPointer(std::uint32_t type)
    {
        return (type >= kMemberReference && type <= kMemberVariantReference) || type == kMemberReferenceToVariantArray || type == kMemberString || type == kMemberEmptyReference;
    }

    void keepsOnly(Reference type, std::string_view array, std::uint32_t depth) const
    {
        if (depth >= kMaximumInlineDepth)
        {
            fail(Gr2Error::InvalidType);
        }
        for (const auto& member : ParseType(image, type))
        {
            if (member.type == kMemberInline && member.referenceType)
            {
                keepsOnly(*member.referenceType, {}, depth + 1);
            }
            else if (holdsPointer(member.type) && objects.Text(member.nameSlot) != array)
            {
                fail(Gr2Error::UnsupportedCurve);
            }
        }
    }

    // The same swaps the reader makes for a marshalled object, from its normalized bytes to the stored ones.
    std::vector<std::byte> stored(std::vector<std::byte> object, Reference type) const
    {
        if (big)
        {
            std::size_t offset = 0;
            swapMembers(object, offset, type, 0);
        }
        return object;
    }

    void swapMembers(std::vector<std::byte>& object, std::size_t& offset, Reference type, std::uint32_t depth) const
    {
        if (depth >= kMaximumInlineDepth)
        {
            fail(Gr2Error::InvalidMarshalling);
        }
        for (const auto& member : ParseType(image, type))
        {
            if (member.type == kMemberInline)
            {
                if (!member.referenceType)
                {
                    fail(Gr2Error::InvalidMarshalling);
                }
                for (std::uint32_t index = 0; index < member.arrayWidth; ++index)
                {
                    swapMembers(object, offset, *member.referenceType, depth + 1);
                }
                continue;
            }
            const auto unit = MemberUnitBytes(member.type);
            if (!unit)
            {
                fail(Gr2Error::InvalidMarshalling);
            }
            const auto width = std::min(*unit, 4U);
            for (std::uint32_t index = 0; index < (*unit / width) * member.arrayWidth; ++index, offset += width)
            {
                if (offset + width > object.size())
                {
                    fail(Gr2Error::InvalidMarshalling);
                }
                std::reverse(object.begin() + static_cast<std::ptrdiff_t>(offset), object.begin() + static_cast<std::ptrdiff_t>(offset + width));
            }
        }
    }

    Reference place(std::span<const std::byte> bytes)
    {
        auto& data = pieces.sections[section].data;
        data.resize((data.size() + 3) & ~std::size_t{ 3 });
        const Reference at{ section, static_cast<std::uint32_t>(data.size()) };
        data.insert(data.end(), bytes.begin(), bytes.end());
        data.resize((data.size() + 3) & ~std::size_t{ 3 });
        if (data.size() > kGr2MaximumExpandedBytes)
        {
            fail(Gr2Error::TooLarge);
        }
        return at;
    }

    void marshal(Reference object, Reference type, std::uint32_t count)
    {
        if (!big)
        {
            return;
        }
        auto&      table = pieces.sections[section].marshalling;
        const auto base  = table.size();
        table.resize(base + kMarshallingFixupBytes);
        put32(table, base, count, big);
        put32(table, base + 4, object.offset, big);
        put32(table, base + 8, type.section, big);
        put32(table, base + 12, type.offset, big);
    }

    const Image&                    image;
    const Objects&                  objects;
    Pieces&                         pieces;
    std::uint32_t                   section;
    bool                            big;
    std::array<bool, kSectionCount> touched{};
};

// The types of the curves sit in the discardable section, which retail files keep as 32 bit words from end to end, so more can follow them there.
constexpr std::uint32_t    kTypeSection      = 6;
constexpr std::string_view kWideVectorName   = "CurveDataHeader_D3K16uC16u";
constexpr std::uint8_t     kWideVectorFormat = 10;

// Retail files that hold no D3K16uC16u curve declare D3K8uC8u with the same members as the one that does, except that KnotsControls
// has the 8 bit element. This adds the type with D4nK16uC15u's 16 bit element, appended to the types, and it is also added to image, which holds the file as the reader sees it.
Codec widenedVectorCodec(Image& image, Pieces& pieces, const std::map<std::string, Codec, std::less<>>& codecs, std::uint32_t trackSection)
{
    const auto narrow     = codecs.find("D3K8uC8u");
    const auto quaternion = codecs.find("D4nK16uC15u");
    if (narrow == codecs.end() || quaternion == codecs.end())
    {
        fail(Gr2Error::UnsupportedCurve);
    }
    const Objects objects(image);
    const auto    single = [&](Reference type, std::uint32_t memberType)
    {
        const auto members = ParseType(image, type);
        return members.size() == 1 && members[0].type == memberType && members[0].arrayWidth == 1;
    };
    const auto wide    = objects.Find(quaternion->second.type, "KnotsControls", kMemberReferenceToArray).referenceType;
    const auto members = ParseType(image, narrow->second.type);

    struct Expected
    {
        std::uint32_t    type;
        std::string_view name;
        std::uint32_t    width;
    };

    constexpr std::array<Expected, 5> expected{ { { kMemberInline, "CurveDataHeader_D3K8uC8u", 1 }, { kMemberUInt16, "OneOverKnotScaleTrunc", 1 }, { kMemberReal32, "ControlScales", 3 }, { kMemberReal32, "ControlOffsets", 3 }, { kMemberReferenceToArray, "KnotsControls", 1 } } };
    bool                              same = wide && single(*wide, kMemberUInt16) && members.size() == expected.size();
    for (std::size_t index = 0; same && index < expected.size(); ++index)
    {
        same = members[index].type == expected[index].type && members[index].arrayWidth == expected[index].width && objects.Text(members[index].nameSlot) == expected[index].name && (index == 0 ? members[0].referenceType.has_value() : image.Pointer(members[index].nameSlot).has_value());
    }
    same              = same && members[4].referenceType && single(*members[4].referenceType, kMemberUInt8);
    auto&      types  = pieces.sections[kTypeSection].data;
    const bool big    = pieces.bigEndian;
    const auto record = kSectionTableOffset + kTypeSection * kSectionRecordBytes;
    // The name joins the other strings, and the new curves go where the tracks are, which cannot be the section that grows by whole words.
    if (!same || trackSection == kTypeSection || types.size() % 4 != 0 || get32(pieces.header, record + 20, big) != types.size() || get32(pieces.header, record + 24, big) != types.size() || image.sections[kTypeSection].size() != types.size())
    {
        fail(Gr2Error::UnsupportedCurve);
    }

    auto&      text   = pieces.sections[kStringSection].data;
    const auto nameAt = Reference{ kStringSection, static_cast<std::uint32_t>(text.size()) };
    for (const char ch : kWideVectorName)
    {
        text.push_back(static_cast<std::byte>(ch));
    }
    text.push_back(std::byte{ 0 });
    image.sections[kStringSection].resize(nameAt.offset);
    image.sections[kStringSection].insert(image.sections[kStringSection].end(), text.begin() + nameAt.offset, text.end());

    const auto base = static_cast<std::uint32_t>(types.size());
    types.resize(types.size() + (members.size() + 1) * 32);
    image.sections[kTypeSection].resize(types.size());
    auto&      table = pieces.sections[kTypeSection].pointers;
    const auto point = [&](std::uint32_t slot, Reference target)
    {
        const auto at = table.size();
        table.resize(at + kPointerFixupBytes);
        put32(table, at, slot, big);
        put32(table, at + 4, target.section, big);
        put32(table, at + 8, target.offset, big);
        image.pointers.insert_or_assign(key({ kTypeSection, slot }), target);
    };
    for (std::size_t index = 0; index < members.size(); ++index)
    {
        const auto from = narrow->second.type.offset + index * 32;
        const auto to   = base + index * 32;
        for (std::uint32_t word = 0; word < 8; ++word)
        {
            const auto value = word == 1 || word == 2 ? 0 : image.U32({ narrow->second.type.section, static_cast<std::uint32_t>(from + word * 4) });
            put32(types, to + word * 4, value, big);
            put32(image.sections[kTypeSection], to + word * 4, value, false);
        }
        point(static_cast<std::uint32_t>(to + 4), index == 0 ? nameAt : *image.Pointer(members[index].nameSlot));
        if (index == 0 || index == 4)
        {
            point(static_cast<std::uint32_t>(to + 8), index == 0 ? *members[0].referenceType : *wide);
        }
    }
    put32(pieces.header, record + 20, static_cast<std::uint32_t>(types.size()), big);
    put32(pieces.header, record + 24, static_cast<std::uint32_t>(types.size()), big);
    return { { kTypeSection, base }, narrow->second.object, kWideVectorFormat };
}

} // namespace

std::optional<std::vector<Gr2PoseFrame>> ParseGr2PoseFrames(std::string_view text)
{
    return PoseText(text).Read();
}

std::string Gr2HideErrorMessage(const Gr2HideError& error)
{
    switch (error.problem)
    {
        case Gr2HideProblem::Template:
            return std::string(Gr2ErrorMessage(error.source));
        case Gr2HideProblem::NoTriangles:
            return "The list of triangles is empty.";
        case Gr2HideProblem::UnknownMesh:
            return "The model has no mesh of that name.";
        case Gr2HideProblem::OutOfRange:
            return std::format("Triangle {} is past the last triangle of the mesh.", error.triangle);
        case Gr2HideProblem::Repeated:
            return std::format("Triangle {} is listed more than once.", error.triangle);
        case Gr2HideProblem::Indices:
            return "The index list of the mesh cannot be rewritten in place. It needs one list of 16 bit indices of whole triangles that no other mesh uses, outside the 32 bit words of a big-endian file.";
    }
    return "Unknown hide error.";
}

std::optional<std::vector<std::uint32_t>> ParseGr2TriangleList(std::string_view text)
{
    constexpr std::size_t kMaximumListed = 1000000;
    std::size_t           at             = 0;
    const auto            space          = [&]
    {
        while (at < text.size() && (text[at] == ' ' || text[at] == '\t' || text[at] == '\n' || text[at] == '\r'))
        {
            ++at;
        }
    };
    space();
    if (at >= text.size() || text[at] != '[')
    {
        return std::nullopt;
    }
    ++at;
    std::vector<std::uint32_t> list;
    space();
    if (at < text.size() && text[at] == ']')
    {
        ++at;
        space();
        return at == text.size() ? std::optional(list) : std::nullopt;
    }
    while (true)
    {
        space();
        const auto start = at;
        while (at < text.size() && text[at] >= '0' && text[at] <= '9')
        {
            ++at;
        }
        if (start == at || (text[start] == '0' && at - start > 1) || at - start > 9 || list.size() >= kMaximumListed)
        {
            return std::nullopt;
        }
        std::uint32_t value = 0;
        std::from_chars(text.data() + start, text.data() + at, value);
        list.push_back(value);
        space();
        if (at >= text.size() || (text[at] != ',' && text[at] != ']'))
        {
            return std::nullopt;
        }
        if (text[at++] == ']')
        {
            break;
        }
    }
    space();
    return at == text.size() ? std::optional(list) : std::nullopt;
}

std::expected<std::vector<std::byte>, Gr2HideError> HideGr2Triangles(std::span<const std::byte> bytes, std::string_view name, std::span<const std::uint32_t> triangles)
try
{
    const auto image = ParseImage(bytes);
    if (image.stringDatabaseCrc != 0)
    {
        return std::unexpected(Gr2HideError{ Gr2HideProblem::Template, Gr2Error::MissingStringDatabase, 0 });
    }
    if (triangles.empty())
    {
        return std::unexpected(Gr2HideError{ Gr2HideProblem::NoTriangles, Gr2Error::InvalidMesh, 0 });
    }
    const Objects objects(image);
    const auto    meshes   = objects.Find(image.rootType, "Meshes", kMemberArrayOfReferences);
    const auto    meshType = objects.TypeOf(meshes);
    const auto    meshName = objects.Find(meshType, "Name", kMemberString);
    const auto    topology = objects.Find(meshType, "PrimaryTopology", kMemberReference);
    const auto    count    = image.U32(plus(image.rootObject, meshes.offset));
    if (count > kGr2MaximumMeshes)
    {
        return std::unexpected(Gr2HideError{ Gr2HideProblem::Template, Gr2Error::TooManyItems, 0 });
    }
    std::optional<Reference> topologyAt;
    std::vector<Reference>   topologies;
    for (std::uint32_t index = 0; index < count; ++index)
    {
        const auto at = objects.Follow(plus(objects.Follow(plus(image.rootObject, meshes.offset + 4)), index * 4));
        topologies.push_back(objects.Follow(plus(at, topology.offset)));
        if (objects.Text(plus(at, meshName.offset)) == name)
        {
            if (topologyAt)
            {
                return std::unexpected(Gr2HideError{ Gr2HideProblem::Template, Gr2Error::InvalidMesh, 0 });
            }
            topologyAt = topologies.back();
        }
    }
    if (!topologyAt)
    {
        return std::unexpected(Gr2HideError{ Gr2HideProblem::UnknownMesh, Gr2Error::InvalidMesh, 0 });
    }
    const auto topologyType = objects.TypeOf(topology);
    const auto indices32    = objects.Find(topologyType, "Indices", kMemberReferenceToArray);
    const auto indices16    = objects.Find(topologyType, "Indices16", kMemberReferenceToArray);
    const auto indexCount   = image.U32(plus(*topologyAt, indices16.offset));
    const auto unfit        = Gr2HideError{ Gr2HideProblem::Indices, Gr2Error::InvalidMesh, 0 };
    if (std::ranges::count(topologies, *topologyAt) != 1 || image.U32(plus(*topologyAt, indices32.offset)) != 0 || indexCount == 0 || indexCount % 3 != 0)
    {
        return std::unexpected(unfit);
    }
    const auto first  = objects.Follow(plus(*topologyAt, indices16.offset + 4));
    auto       pieces = takeApart(bytes);
    const auto big    = pieces.bigEndian;
    auto&      data   = pieces.sections[first.section].data;
    // A big-endian file stores the first run as swapped words, which a 16 bit index list in it is not.
    const auto firstShort = get32(pieces.header, kSectionTableOffset + first.section * kSectionRecordBytes + 20, big);
    if (std::uint64_t{ first.offset } + std::uint64_t{ indexCount } * 2 > data.size() || (big && first.offset < firstShort))
    {
        return std::unexpected(unfit);
    }
    std::vector<std::uint32_t> sorted(triangles.begin(), triangles.end());
    for (const auto triangle : triangles)
    {
        if (triangle >= indexCount / 3)
        {
            return std::unexpected(Gr2HideError{ Gr2HideProblem::OutOfRange, Gr2Error::InvalidMesh, triangle });
        }
    }
    std::ranges::sort(sorted);
    if (const auto twice = std::ranges::adjacent_find(sorted); twice != sorted.end())
    {
        return std::unexpected(Gr2HideError{ Gr2HideProblem::Repeated, Gr2Error::InvalidMesh, *twice });
    }
    for (const auto triangle : triangles)
    {
        const std::size_t at   = first.offset + std::size_t{ triangle } * 6;
        const auto        high = std::to_integer<std::uint32_t>(data[at + (big ? 0 : 1)]);
        const auto        low  = std::to_integer<std::uint32_t>(data[at + (big ? 1 : 0)]);
        put16(data, at + 2, (high << 8U) | low, big);
        put16(data, at + 4, (high << 8U) | low, big);
    }
    auto out = assemble(pieces);
    if (out.size() > kGr2MaximumFileBytes)
    {
        return std::unexpected(Gr2HideError{ Gr2HideProblem::Template, Gr2Error::TooLarge, 0 });
    }
    return out;
}
catch (const Failure& failure)
{
    return std::unexpected(Gr2HideError{ Gr2HideProblem::Template, failure.error, 0 });
}

std::string Gr2ClipErrorMessage(const Gr2ClipError& error)
{
    switch (error.problem)
    {
        case Gr2ClipProblem::Template:
            return std::string(Gr2ErrorMessage(error.source));
        case Gr2ClipProblem::NoAnimation:
            return "The template has no animation with a track group.";
        case Gr2ClipProblem::AnimationGroup:
            return "The template needs one animation and one track group, and the animation must name exactly that group, which is the one that pose and clip read.";
        case Gr2ClipProblem::Frames:
            return "The poses need 2 to 4096 frames in increasing time, the first at 0 and the last at the duration of the clip within 0.001 seconds, each with at least one bone.";
        case Gr2ClipProblem::BonesDiffer:
            return std::format("The frames do not list the same bones. {} is missing from a frame or listed twice in one.", error.bone);
        case Gr2ClipProblem::Matrix:
            return std::format("The pose of {} is not a finite matrix in the layout that pose prints, or a matrix that its child needs cannot be inverted.", error.bone);
        case Gr2ClipProblem::UnknownBone:
            return std::format("{} is not a bone of the skeleton.", error.bone);
        case Gr2ClipProblem::MissingTrack:
            return std::format("{} has no transform track in the template.", error.bone);
        case Gr2ClipProblem::MissingParent:
            return std::format("The parent of {} is not listed in the poses.", error.bone);
        case Gr2ClipProblem::ScaleShear:
            return std::format("The pose of {} holds a scale or shear that its scale and shear curve does not give.", error.bone);
        case Gr2ClipProblem::PoseForm:
            return std::format("{} must give exactly one of world or local, the same in every frame; a local bone's parent must be unlisted or local, and a world bone's parent must not be a local bone.", error.bone);
        case Gr2ClipProblem::Precision:
            return std::format("The curves written for {} would not reproduce its frames closely enough, which happens when frames are closer in time than the 16 bit knots can place them or its values change too much for 16 bit controls.", error.bone);
    }
    return "Unknown clip error.";
}

std::expected<std::vector<std::byte>, Gr2ClipError> ReplaceGr2ClipPoses(std::span<const std::byte> bytes, const Gr2Skeleton& skeleton, std::span<const Gr2PoseFrame> frames)
try
{
    const auto image = ParseImage(bytes);
    if (image.stringDatabaseCrc != 0)
    {
        fail(Gr2Error::MissingStringDatabase);
    }
    const auto document = ParseGr2Document(bytes);
    if (!document)
    {
        fail(document.error());
    }
    if (document->trackGroups.empty() || document->animations.empty())
    {
        clipFail(Gr2ClipProblem::NoAnimation);
    }
    const auto& tracks    = document->trackGroups[0].transformTracks;
    const auto& animation = document->animations[0];

    if (frames.size() < 2 || frames.size() > kMaximumPoseFrames || frames[0].bones.empty() || !(animation.duration > 0.0F))
    {
        clipFail(Gr2ClipProblem::Frames);
    }
    std::vector<double> times;
    for (const auto& frame : frames)
    {
        if (!std::isfinite(frame.time))
        {
            clipFail(Gr2ClipProblem::Frames);
        }
        times.push_back(frame.time);
    }
    if (std::abs(times.front()) > kPoseTimeTolerance || std::abs(times.back() - animation.duration) > kPoseTimeTolerance)
    {
        clipFail(Gr2ClipProblem::Frames);
    }
    times.front() = 0.0;
    times.back()  = animation.duration;
    for (std::size_t frame = 1; frame < times.size(); ++frame)
    {
        if (!(times[frame] > times[frame - 1]))
        {
            clipFail(Gr2ClipProblem::Frames);
        }
    }

    const auto&                                       names = frames[0].bones;
    std::unordered_map<std::string_view, std::size_t> listed;
    for (std::size_t index = 0; index < names.size(); ++index)
    {
        if (!listed.emplace(names[index].name, index).second)
        {
            clipFail(Gr2ClipProblem::BonesDiffer, names[index].name);
        }
        if (!std::ranges::contains(skeleton.bones, names[index].name, &Gr2Bone::name))
        {
            clipFail(Gr2ClipProblem::UnknownBone, names[index].name);
        }
    }
    // Every frame lists as many bones as the first, so the tables below hold at most the bones of the poses file.
    for (const auto& frame : frames)
    {
        if (frame.bones.size() == names.size())
        {
            continue;
        }
        std::unordered_set<std::string_view> present;
        for (const auto& bone : frame.bones)
        {
            if (!listed.contains(bone.name) || !present.insert(bone.name).second)
            {
                clipFail(Gr2ClipProblem::BonesDiffer, bone.name);
            }
        }
        for (const auto& bone : names)
        {
            if (!present.contains(bone.name))
            {
                clipFail(Gr2ClipProblem::BonesDiffer, bone.name);
            }
        }
    }
    std::vector<std::vector<const Gr2PosedBone*>> posed(frames.size(), std::vector<const Gr2PosedBone*>(names.size(), nullptr));
    for (std::size_t frame = 0; frame < frames.size(); ++frame)
    {
        for (const auto& bone : frames[frame].bones)
        {
            const auto found = listed.find(bone.name);
            if (found == listed.end() || posed[frame][found->second] != nullptr)
            {
                clipFail(Gr2ClipProblem::BonesDiffer, bone.name);
            }
            posed[frame][found->second] = &bone;
        }
        for (std::size_t index = 0; index < names.size(); ++index)
        {
            if (posed[frame][index] == nullptr)
            {
                clipFail(Gr2ClipProblem::BonesDiffer, names[index].name);
            }
        }
    }
    for (std::size_t frame = 0; frame < frames.size(); ++frame)
    {
        for (std::size_t index = 0; index < names.size(); ++index)
        {
            const auto form = posed[frame][index]->form;
            if ((form != Gr2PoseForm::World && form != Gr2PoseForm::Local) || form != posed[0][index]->form)
            {
                clipFail(Gr2ClipProblem::PoseForm, names[index].name);
            }
        }
    }
    // For a local bone the matrix is its transform in its parent's space, which localKeyOf takes with an identity parent.
    std::vector<std::vector<Matrix4>> worlds(frames.size());
    for (std::size_t frame = 0; frame < frames.size(); ++frame)
    {
        for (std::size_t index = 0; index < names.size(); ++index)
        {
            const auto& cells = posed[frame][index]->world;
            bool        valid = std::ranges::all_of(cells, [](float cell)
                                                    {
                                                 return std::isfinite(cell);
                                                    });
            valid             = valid && std::abs(cells[3]) <= kCellTolerance && std::abs(cells[7]) <= kCellTolerance && std::abs(cells[11]) <= kCellTolerance && std::abs(cells[15] - 1.0) <= kCellTolerance;
            if (!valid)
            {
                clipFail(Gr2ClipProblem::Matrix, names[index].name);
            }
            worlds[frame].push_back(matrixOfCells(cells));
        }
    }

    std::vector<std::size_t> boneOf;
    std::vector<std::size_t> trackOf;
    for (const auto& name : names)
    {
        const auto bone = std::ranges::find(skeleton.bones, name.name, &Gr2Bone::name);
        if (bone == skeleton.bones.end())
        {
            clipFail(Gr2ClipProblem::UnknownBone, name.name);
        }
        const auto track = std::ranges::find(tracks, name.name, &Gr2TransformTrack::name);
        if (track == tracks.end())
        {
            clipFail(Gr2ClipProblem::MissingTrack, name.name);
        }
        boneOf.push_back(static_cast<std::size_t>(bone - skeleton.bones.begin()));
        trackOf.push_back(static_cast<std::size_t>(track - tracks.begin()));
    }
    // The listed parent of each bone, for a world bone its reference for the local transform and for a local bone the parent that its world follows.
    std::vector<std::optional<std::size_t>> parentOf;
    for (std::size_t index = 0; index < names.size(); ++index)
    {
        const auto                 parent = skeleton.bones[boneOf[index]].parentIndex;
        const bool                 local  = posed[0][index]->form == Gr2PoseForm::Local;
        std::optional<std::size_t> found;
        for (std::size_t other = 0; parent >= 0 && other < names.size(); ++other)
        {
            if (boneOf[other] == static_cast<std::size_t>(parent))
            {
                found = other;
            }
        }
        if (!local && parent >= 0 && !found)
        {
            clipFail(Gr2ClipProblem::MissingParent, names[index].name);
        }
        // A local bone may stand on a local bone, but not on a world one, and a world bone not on a local one.
        if (found && local != (posed[0][*found]->form == Gr2PoseForm::Local))
        {
            clipFail(Gr2ClipProblem::PoseForm, names[index].name);
        }
        parentOf.push_back(found);
    }

    std::vector<std::vector<LocalKey>> keys(names.size());
    for (std::size_t index = 0; index < names.size(); ++index)
    {
        for (std::size_t frame = 0; frame < frames.size(); ++frame)
        {
            Matrix4 parentInverse{ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
            if (parentOf[index] && posed[0][index]->form == Gr2PoseForm::World)
            {
                const auto inverse = invertedAffine(worlds[frame][*parentOf[index]]);
                if (!inverse)
                {
                    clipFail(Gr2ClipProblem::Matrix, names[*parentOf[index]].name);
                }
                parentInverse = *inverse;
            }
            std::array<float, 9> scaleShear{};
            if (const auto sampled = EvaluateGr2Curve(tracks[trackOf[index]].scaleShear, static_cast<float>(times[frame]), animation.timeStep, scaleShear); !sampled)
            {
                fail(sampled.error());
            }
            auto key = localKeyOf(parentInverse, worlds[frame][index], scaleShear, names[index].name);
            if (frame > 0)
            {
                const auto& before = keys[index].back().orientation;
                double      along  = 0.0;
                for (std::size_t component = 0; component < 4; ++component)
                {
                    along += before[component] * key.orientation[component];
                }
                for (double& component : key.orientation)
                {
                    component = along < 0.0 ? -component : component;
                }
            }
            keys[index].push_back(key);
        }
    }

    auto          pieces = takeApart(bytes);
    const Objects objects(image);
    const auto    groups = findTrackGroups(image, objects);
    if (groups.empty() || groups[0].tracks.size() != tracks.size())
    {
        fail(Gr2Error::InvalidReference);
    }
    // The pose and clip commands read the first animation with the first track group, so that animation must name that object.
    const auto animationList = objects.Find(image.rootType, "Animations", kMemberArrayOfReferences);
    const auto animationAt   = objects.Follow(objects.Follow(plus(image.rootObject, animationList.offset + 4)));
    const auto animationRefs = objects.Find(objects.TypeOf(animationList), "TrackGroups", kMemberArrayOfReferences);
    if (image.U32(plus(animationAt, animationRefs.offset)) != 1 || objects.Follow(objects.Follow(plus(animationAt, animationRefs.offset + 4))) != groups[0].object)
    {
        clipFail(Gr2ClipProblem::AnimationGroup);
    }
    // A second animation or track group could share tracks with the first and would change with it.
    if (groups.size() != 1 || image.U32(plus(image.rootObject, animationList.offset)) != 1)
    {
        clipFail(Gr2ClipProblem::AnimationGroup);
    }
    auto       codecs = findCodecs(image, objects, groups);
    const auto moves  = [&](std::size_t index)
    {
        return std::ranges::any_of(keys[index], [&](const LocalKey& key)
                                   {
                                       return std::ranges::any_of(std::views::iota(0, 3), [&](int axis)
                                                                  {
                                                                      return std::abs(key.position[axis] - keys[index][0].position[axis]) > kConstantTolerance;
                                                                  });
                                   });
    };
    // A template without a D3K16uC16u curve gets the type from its D3K8uC8u one when a position needs keys.
    std::optional<Image> widened;
    if (!codecs.contains("D3K16uC16u") && (!codecs.contains("D3Constant32f") || std::ranges::any_of(std::views::iota(std::size_t{ 0 }, names.size()), moves)))
    {
        widened = image;
        codecs.emplace("D3K16uC16u", widenedVectorCodec(*widened, pieces, codecs, groups[0].tracks[0].section));
    }
    const auto require = [&](std::string_view name)
    {
        const auto found = codecs.find(name);
        if (found == codecs.end())
        {
            fail(Gr2Error::UnsupportedCurve);
        }
        return found->second;
    };
    const Image&  active = widened ? *widened : image;
    const Objects activeObjects(active);
    ClipWriter    writer(active, activeObjects, pieces, groups[0].tracks[0].section);
    for (std::size_t index = 0; index < names.size(); ++index)
    {
        const auto& group = groups[0];
        const auto  track = group.tracks[trackOf[index]];
        const auto& own   = keys[index];

        bool turning = false;
        bool moving  = false;
        for (const auto& key : own)
        {
            for (std::size_t component = 0; component < 4; ++component)
            {
                turning = turning || std::abs(key.orientation[component] - own[0].orientation[component]) > kConstantTolerance;
            }
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                moving = moving || std::abs(key.position[axis] - own[0].position[axis]) > kConstantTolerance;
            }
        }
        std::vector<std::array<double, 4>> orientations;
        std::vector<std::array<double, 3>> positions;
        for (const auto& key : own)
        {
            orientations.push_back(key.orientation);
            positions.push_back(key.position);
        }
        const bool constantOrientation = !turning && codecs.contains("D4Constant32f");
        const bool constantPosition    = !moving && codecs.contains("D3Constant32f");
        const auto orientationCodec    = require(constantOrientation ? "D4Constant32f" : "D4nK16uC15u");
        const auto positionCodec       = require(constantPosition ? "D3Constant32f" : "D3K16uC16u");
        const auto orientation         = constantOrientation ? writer.Constant(orientationCodec, own[0].orientation) : writer.Keyed(orientationCodec, quaternionCurve(times, orientations), true);
        const auto position            = constantPosition ? writer.Constant(positionCodec, own[0].position) : writer.Keyed(positionCodec, vectorCurve(times, positions), false);
        writer.Point(plus(track, group.orientation), orientationCodec.type);
        writer.Point(plus(track, group.orientation + 4), orientation);
        writer.Point(plus(track, group.position), positionCodec.type);
        writer.Point(plus(track, group.position + 4), position);
    }
    // The game skips sampling a track whose LOD error is below the allowed error and holds it still. A written track keeps the template
    // error of a track that moved differently, so it takes the largest error of its group instead: it then stops only when every track does.
    const auto groupType = activeObjects.TypeOf(activeObjects.Find(active.rootType, "TrackGroups", kMemberArrayOfReferences));
    if (const auto errors = activeObjects.Optional(groupType, "TransformLODErrors", kMemberReferenceToArray))
    {
        const auto groupAt = activeObjects.Follow(plus(activeObjects.Follow(plus(active.rootObject, activeObjects.Find(active.rootType, "TrackGroups", kMemberArrayOfReferences).offset + 4)), 0));
        const auto count   = active.U32(plus(groupAt, errors->offset));
        if (count != 0)
        {
            if (count != tracks.size())
            {
                fail(Gr2Error::InvalidReference);
            }
            const auto first = activeObjects.Follow(plus(groupAt, errors->offset + 4));
            auto&      data  = pieces.sections[first.section].data;
            if (std::uint64_t{ first.offset } + std::uint64_t{ count } * 4 > std::min(data.size(), active.sections[first.section].size()))
            {
                fail(Gr2Error::InvalidReference);
            }
            float largest = 0.0F;
            for (std::uint32_t index = 0; index < count; ++index)
            {
                const auto value = std::bit_cast<float>(get32(data, first.offset + index * 4, pieces.bigEndian));
                largest          = std::isfinite(value) ? std::max(largest, value) : largest;
            }
            for (std::size_t index = 0; index < names.size(); ++index)
            {
                put32(data, first.offset + static_cast<std::uint32_t>(trackOf[index]) * 4, std::bit_cast<std::uint32_t>(largest), pieces.bigEndian);
            }
        }
    }
    writer.Finish();
    auto out = assemble(pieces);
    if (out.size() > kGr2MaximumFileBytes)
    {
        fail(Gr2Error::TooLarge);
    }
    // Read the file back as the reader will, and compare every frame's local position and orientation with its target.
    const auto reread = ParseGr2Document(out);
    if (!reread)
    {
        fail(reread.error());
    }
    if (reread->trackGroups.empty() || reread->animations.empty() || reread->trackGroups[0].transformTracks.size() != tracks.size())
    {
        fail(Gr2Error::InvalidCurve);
    }
    for (std::size_t index = 0; index < names.size(); ++index)
    {
        const auto&           track = reread->trackGroups[0].transformTracks[trackOf[index]];
        std::array<double, 3> low   = keys[index][0].position;
        std::array<double, 3> high  = low;
        for (const auto& key : keys[index])
        {
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                low[axis]  = std::min(low[axis], key.position[axis]);
                high[axis] = std::max(high[axis], key.position[axis]);
            }
        }
        for (std::size_t frame = 0; frame < frames.size(); ++frame)
        {
            std::array<float, 3> position{};
            std::array<float, 4> orientation{};
            const auto           time = static_cast<float>(times[frame]);
            if (!EvaluateGr2Curve(track.position, time, reread->animations[0].timeStep, position) || !EvaluateGr2Curve(track.orientation, time, reread->animations[0].timeStep, orientation))
            {
                fail(Gr2Error::InvalidCurve);
            }
            bool exact = true;
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                exact = exact && std::abs(position[axis] - keys[index][frame].position[axis]) <= kPositionRelativeTolerance * (high[axis] - low[axis]) + kPositionAbsoluteTolerance;
            }
            double length = 0.0;
            double along  = 0.0;
            for (std::size_t component = 0; component < 4; ++component)
            {
                length += static_cast<double>(orientation[component]) * orientation[component];
                along += static_cast<double>(orientation[component]) * keys[index][frame].orientation[component];
            }
            length      = std::sqrt(length);
            double same = 0.0;
            double flip = 0.0;
            for (std::size_t component = 0; component < 4; ++component)
            {
                const double decoded = orientation[component] / length;
                const double sign    = along < 0.0 ? -1.0 : 1.0;
                same += (decoded - sign * keys[index][frame].orientation[component]) * (decoded - sign * keys[index][frame].orientation[component]);
                flip += (decoded + sign * keys[index][frame].orientation[component]) * (decoded + sign * keys[index][frame].orientation[component]);
            }
            exact = exact && length > 0.0 && 4.0 * std::atan2(std::sqrt(same), std::sqrt(flip)) <= kOrientationTolerance;
            if (!exact)
            {
                clipFail(Gr2ClipProblem::Precision, names[index].name);
            }
        }
    }
    // Local errors add up down a chain, so pose the skeleton too. A world bone's ancestors are all listed world bones, and a local bone's
    // are listed local bones up to a parent that is not listed, whose world the written file gives with the curves it keeps.
    for (std::size_t frame = 0; frame < frames.size(); ++frame)
    {
        const auto pose = PoseGr2Skeleton(skeleton, &reread->trackGroups[0], static_cast<float>(times[frame]), reread->animations[0].timeStep);
        if (!pose)
        {
            fail(pose.error());
        }
        std::vector<std::optional<Matrix4>> expected(names.size());
        const auto                          expectedWorld = [&](auto&& self, std::size_t index) -> Matrix4
        {
            if (!expected[index])
            {
                if (posed[0][index]->form == Gr2PoseForm::World)
                {
                    expected[index] = worlds[frame][index];
                }
                else
                {
                    const auto parent = skeleton.bones[boneOf[index]].parentIndex;
                    expected[index]   = multiplied(parentOf[index] ? self(self, *parentOf[index]) : parent >= 0 ? matrixOfCells(pose->world[static_cast<std::size_t>(parent)])
                                                                                                                : Matrix4{ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 },
                                                   worlds[frame][index]);
                }
            }
            return *expected[index];
        };
        for (std::size_t index = 0; index < names.size(); ++index)
        {
            const auto want = expectedWorld(expectedWorld, index);
            const auto got  = matrixOfCells(pose->world[boneOf[index]]);
            for (std::size_t row = 0; row < 3; ++row)
            {
                for (std::size_t column = 0; column < 4; ++column)
                {
                    if (std::abs(got[row * 4 + column] - want[row * 4 + column]) > (column == 3 ? kWorldTranslationTolerance : kWorldCellTolerance))
                    {
                        clipFail(Gr2ClipProblem::Precision, names[index].name);
                    }
                }
            }
        }
    }
    return out;
}
catch (const Failure& failure)
{
    return std::unexpected(Gr2ClipError{ Gr2ClipProblem::Template, failure.error, {} });
}
catch (const ClipFailure& failure)
{
    return std::unexpected(Gr2ClipError{ failure.problem, Gr2Error::InvalidCurve, failure.bone });
}

} // namespace rerevved::tools
