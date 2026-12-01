#include "gr2_writer.h"

#include "gr2_image.h"
#include "oodle1.h"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <string>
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
        auto                          rest = line;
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

std::optional<Gr2WeightedMesh> ParseObjWeightedMesh(std::string_view text)
{
    const auto obj = readObj(text);
    if (!obj || obj->groups.size() > kGr2MaximumBoneBindings || std::ranges::any_of(obj->corners, [](const std::array<std::size_t, 4>& corner)
                                                                                    {
                                                                                        return corner[3] == 0;
                                                                                    }))
    {
        return std::nullopt;
    }
    Gr2WeightedMesh mesh;
    mesh.bones = obj->groups;
    if (!shareCorners<4>(*obj, mesh, [&](const std::array<std::size_t, 4>& corner)
                         {
                             return Gr2WeightedVertex{ obj->positions[corner[0] - 1], obj->normals[corner[2] - 1], obj->coordinates[corner[1] - 1], { static_cast<std::uint8_t>(corner[3] - 1), 0, 0, 0 }, { 255, 0, 0, 0 } };
                         }))
    {
        return std::nullopt;
    }
    return mesh;
}

} // namespace rerevved::tools
