#include "gr2_document.h"

// Object, skeleton and curve reading is ported from blendergranny io_scene_gr2/gr2/types.py, skeleton.py and
// animation.py, commit aec91bbd8e244d82277d1f5435dc20feff3086f9, under licenses/blendergranny-LICENSE.txt.
// The D3K8uC8u, D3I1K8uC8u, DaConstant32f, DaK32fC32f, DaKeyframes32f, DaK8uC8u, DaK16uC16u, D9I1K16uC16u,
// D9I1K8uC8u and D9I3K8uC8u layouts follow lslib LSLib/Granny/Model/CurveData, commit 6f5f6987d10d8485876b8368431c948e4dea4f83, under licenses/lslib-LICENSE.txt.

#include "gr2_image.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <iterator>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace rerevved::tools
{
namespace
{

using namespace gr2;

constexpr std::size_t      kMaximumStringBytes        = 64 * 1024;
constexpr std::size_t      kMaximumDecodedStringBytes = kGr2MaximumExpandedBytes;
constexpr std::string_view kCurveHeaderPrefix         = "CurveDataHeader_";

[[noreturn]] void fail(Gr2Error error)
{
    throw Failure{ error };
}

struct Field
{
    std::string              name;
    std::uint32_t            type   = 0;
    std::uint32_t            offset = 0;
    std::uint32_t            width  = 1;
    std::optional<Reference> referenceType;
};

struct Layout
{
    std::vector<Field> fields;
    std::uint32_t      size = 0;

    const Field& Find(std::string_view name, std::uint32_t type, std::uint32_t width = 1) const
    {
        const auto found = std::ranges::find(fields, name, &Field::name);
        if (found == fields.end() || found->type != type || found->width != width)
        {
            fail(Gr2Error::MissingMember);
        }
        return *found;
    }

    const Field* TryFind(std::string_view name) const
    {
        const auto found = std::ranges::find(fields, name, &Field::name);
        return found == fields.end() ? nullptr : &*found;
    }
};

Reference at(Reference base, std::uint64_t offset)
{
    if (offset > UINT32_MAX - base.offset)
    {
        fail(Gr2Error::InvalidReference);
    }
    return { base.section, base.offset + static_cast<std::uint32_t>(offset) };
}

float finite(float value)
{
    if (!std::isfinite(value))
    {
        fail(Gr2Error::NonFiniteValue);
    }
    return value;
}

struct MaterialNode
{
    std::uint32_t                                        emptyFrom = UINT32_MAX;
    std::optional<std::pair<std::string, std::uint32_t>> found;
};

class Reader
{
public:
    Reader(const Image& image, const Gr2StringDatabase* strings)
    : image(image)
    , strings(strings)
    {
        if (image.stringDatabaseCrc != 0)
        {
            if (strings == nullptr)
            {
                fail(Gr2Error::MissingStringDatabase);
            }
            if (strings->crc != image.stringDatabaseCrc)
            {
                fail(Gr2Error::StringDatabaseMismatch);
            }
        }
    }

    // A file that names a database stores a string index where another file stores a pointer. Many slots may
    // name one long string, so the text returned over a whole parse is bounded.
    std::string String(Reference slot) const
    {
        auto text = read(slot);
        if (text.size() > kMaximumDecodedStringBytes - decodedBytes)
        {
            fail(Gr2Error::TooLarge);
        }
        decodedBytes += text.size();
        return text;
    }

    const Layout& LayoutOf(Reference type, std::uint32_t depth = 0)
    {
        const auto typeKey = (static_cast<std::uint64_t>(type.section) << 32U) | type.offset;
        if (const auto found = layouts.find(typeKey); found != layouts.end())
        {
            return found->second;
        }
        if (depth >= kMaximumInlineDepth)
        {
            fail(Gr2Error::InvalidType);
        }
        Layout layout;
        for (const auto& member : ParseType(image, type))
        {
            std::uint32_t unit = 0;
            if (member.type == kMemberInline)
            {
                if (!member.referenceType)
                {
                    fail(Gr2Error::InvalidType);
                }
                unit = LayoutOf(*member.referenceType, depth + 1).size;
            }
            else if (const auto bytes = MemberUnitBytes(member.type))
            {
                unit = *bytes;
            }
            else
            {
                fail(Gr2Error::InvalidType);
            }
            layout.fields.push_back({ String(member.nameSlot), member.type, layout.size, member.arrayWidth, member.referenceType });
            const auto size = std::uint64_t(unit) * member.arrayWidth + layout.size;
            if (size > kGr2MaximumExpandedBytes)
            {
                fail(Gr2Error::InvalidType);
            }
            layout.size = static_cast<std::uint32_t>(size);
        }
        return layouts.emplace(typeKey, std::move(layout)).first->second;
    }

    Reference ElementType(const Field& field) const
    {
        if (!field.referenceType)
        {
            fail(Gr2Error::InvalidType);
        }
        return *field.referenceType;
    }

    std::pair<std::uint32_t, Reference> Array(Reference object, const Field& field, std::uint32_t maximum) const
    {
        const auto count = image.U32(at(object, field.offset));
        if (count > maximum)
        {
            fail(Gr2Error::TooManyItems);
        }
        const auto target = image.Pointer(at(object, field.offset + 4));
        if (count != 0 && !target)
        {
            fail(Gr2Error::InvalidReference);
        }
        return { count, target.value_or(Reference{}) };
    }

    Reference Target(Reference slot) const
    {
        const auto target = image.Pointer(slot);
        if (!target)
        {
            fail(Gr2Error::InvalidReference);
        }
        return *target;
    }

    std::vector<Reference> References(Reference object, const Field& field, std::uint32_t maximum) const
    {
        const auto [count, first] = Array(object, field, maximum);
        std::vector<Reference> targets;
        for (std::uint32_t index = 0; index < count; ++index)
        {
            targets.push_back(Target(at(first, std::uint64_t(index) * 4)));
        }
        return targets;
    }

    std::vector<float> Floats(Reference first, std::size_t count) const
    {
        std::vector<float> values;
        for (std::size_t index = 0; index < count; ++index)
        {
            values.push_back(finite(image.F32(at(first, index * 4))));
        }
        return values;
    }

    const Image& image;

    mutable std::unordered_map<std::uint64_t, MaterialNode> materials;
    mutable std::unordered_set<std::uint64_t>               expanding;
    mutable std::uint64_t                                   cuts   = 0;
    mutable std::uint64_t                                   visits = 0;

private:
    std::string read(Reference slot) const
    {
        if (image.stringDatabaseCrc != 0)
        {
            const auto index = image.U32(slot);
            if (index >= strings->strings.size())
            {
                fail(Gr2Error::InvalidString);
            }
            return strings->strings[index];
        }
        const auto target = image.Pointer(slot);
        if (!target)
        {
            return {};
        }
        const auto& section = image.sections[target->section];
        const auto  begin   = section.begin() + target->offset;
        const auto  end     = section.size() - target->offset > kMaximumStringBytes ? begin + kMaximumStringBytes : section.end();
        const auto  stop    = std::find(begin, end, std::byte{ 0 });
        if (stop == end)
        {
            fail(Gr2Error::InvalidString);
        }
        std::string text;
        std::ranges::transform(begin, stop, std::back_inserter(text), [](std::byte value)
                               {
                                   return std::to_integer<char>(value);
                               });
        return text;
    }

    const Gr2StringDatabase*                  strings;
    std::unordered_map<std::uint64_t, Layout> layouts;
    mutable std::size_t                       decodedBytes = 0;
};

float floatFromHighWord(std::uint16_t value)
{
    return std::bit_cast<float>(static_cast<std::uint32_t>(value) << 16U);
}

double knotScale(float oneOverKnotScale)
{
    if (!std::isfinite(oneOverKnotScale) || oneOverKnotScale <= 0.0F)
    {
        fail(Gr2Error::InvalidCurve);
    }
    return oneOverKnotScale;
}

void quaternionRanges(std::uint16_t entries, double quantizedMaximum, std::array<double, 4>& scales, std::array<double, 4>& offsets)
{
    constexpr double                                h = 0.707106781;
    constexpr std::array<std::array<double, 2>, 16> table{ {
        { h * 2.0, -h },
        { h * 1.0, -h * 0.5 },
        { h * 0.5, -h * 0.75 },
        { h * 0.5, -h * 0.25 },
        { h * 0.5, h * 0.25 },
        { h * 0.25, -h * 0.25 },
        { h * 0.25, -h * 0.125 },
        { h * 0.25, 0.0 },
        { -h * 2.0, h },
        { -h * 1.0, h * 0.5 },
        { -h * 0.5, h * 0.75 },
        { -h * 0.5, h * 0.25 },
        { -h * 0.5, -h * 0.25 },
        { -h * 0.25, h * 0.25 },
        { -h * 0.25, h * 0.125 },
        { -h * 0.25, 0.0 },
    } };
    for (std::size_t index = 0; index < 4; ++index)
    {
        const auto& row = table[(entries >> (index * 4)) & 0xFU];
        scales[index]   = row[0] / quantizedMaximum;
        offsets[index]  = row[1];
    }
}

class CurveReader
{
public:
    CurveReader(Reader& reader, Reference slot, std::uint32_t dimension)
    : reader(reader)
    , image(reader.image)
    {
        const auto type = image.Pointer(slot);
        const auto data = image.Pointer(at(slot, 4));
        if (!type || !data)
        {
            fail(Gr2Error::InvalidCurve);
        }
        object = *data;
        layout = &reader.LayoutOf(*type);
        if (layout->fields.empty() || layout->fields[0].type != kMemberInline || !layout->fields[0].name.starts_with(kCurveHeaderPrefix))
        {
            fail(Gr2Error::InvalidCurve);
        }
        curve.codec     = layout->fields[0].name.substr(kCurveHeaderPrefix.size());
        curve.format    = image.U8(object);
        curve.degree    = image.U8(at(object, 1));
        curve.dimension = dimension;
        read();
        for (auto& values : { &curve.knots, &curve.controls })
        {
            for (const float value : *values)
            {
                static_cast<void>(finite(value));
            }
        }
    }

    Gr2Curve curve;

private:
    void read()
    {
        const auto& codec = curve.codec;
        if (codec == "DaIdentity")
        {
            if (image.U16(at(object, layout->Find("Dimension", kMemberInt16).offset)) != curve.dimension)
            {
                fail(Gr2Error::InvalidCurve);
            }
        }
        else if (codec == "D3Constant32f" || codec == "D4Constant32f")
        {
            requireDimension(codec[1] == '3' ? 3 : 4);
            curve.controls = reader.Floats(at(object, layout->Find("Controls", kMemberReal32, curve.dimension).offset), curve.dimension);
        }
        else if (codec == "DaConstant32f")
        {
            curve.controls = floatArray("Controls");
            if (curve.controls.size() != curve.dimension)
            {
                fail(Gr2Error::InvalidCurve);
            }
        }
        else if (codec == "DaK32fC32f")
        {
            curve.knots    = floatArray("Knots");
            curve.controls = floatArray("Controls");
            if (curve.knots.empty() || curve.controls.size() != curve.knots.size() * curve.dimension)
            {
                fail(Gr2Error::InvalidCurve);
            }
        }
        else if (codec == "DaKeyframes32f")
        {
            if (image.U16(at(object, layout->Find("Dimension", kMemberInt16).offset)) != curve.dimension)
            {
                fail(Gr2Error::InvalidCurve);
            }
            curve.controls = floatArray("Controls");
            if (curve.controls.empty() || curve.controls.size() % curve.dimension != 0)
            {
                fail(Gr2Error::InvalidCurve);
            }
        }
        else if (codec == "DaK8uC8u")
        {
            readScaledRows(1);
        }
        else if (codec == "DaK16uC16u")
        {
            readScaledRows(2);
        }
        else if (codec == "D9I1K16uC16u")
        {
            readDiagonals(2, 1);
        }
        else if (codec == "D9I1K8uC8u")
        {
            readDiagonals(1, 1);
        }
        else if (codec == "D9I3K8uC8u")
        {
            readDiagonals(1, 3);
        }
        else if (codec == "D3K16uC16u")
        {
            readScaledVectors(2, false);
        }
        else if (codec == "D3K8uC8u")
        {
            readScaledVectors(1, false);
        }
        else if (codec == "D3I1K8uC8u")
        {
            readScaledVectors(1, true);
        }
        else if (codec == "D3I1K16uC16u")
        {
            readScaledVectors(2, true);
        }
        else if (codec == "D4nK16uC15u")
        {
            readQuaternions(2);
        }
        else if (codec == "D4nK8uC7u")
        {
            readQuaternions(1);
        }
        else
        {
            fail(Gr2Error::UnsupportedCurve);
        }
    }

    void requireDimension(std::uint32_t dimension) const
    {
        if (curve.dimension != dimension)
        {
            fail(Gr2Error::InvalidCurve);
        }
    }

    std::vector<float> floatArray(std::string_view name) const
    {
        const auto [count, first] = reader.Array(object, layout->Find(name, kMemberReferenceToArray), kGr2MaximumCurveValues);
        return reader.Floats(first, count);
    }

    std::vector<std::uint32_t> knotsControls(std::uint32_t valueBytes, std::uint32_t perKnot) const
    {
        const auto [count, first] = reader.Array(object, layout->Find("KnotsControls", kMemberReferenceToArray), kGr2MaximumCurveValues);
        if (count == 0 || count % perKnot != 0)
        {
            fail(Gr2Error::InvalidCurve);
        }
        std::vector<std::uint32_t> values;
        for (std::uint32_t index = 0; index < count; ++index)
        {
            const auto value = at(first, std::uint64_t(index) * valueBytes);
            values.push_back(valueBytes == 1 ? image.U8(value) : image.U16(value));
        }
        return values;
    }

    void setKnots(const std::vector<std::uint32_t>& values, std::size_t count, double oneOverKnotScale)
    {
        for (std::size_t index = 0; index < count; ++index)
        {
            curve.knots.push_back(static_cast<float>(values[index] / oneOverKnotScale));
        }
    }

    void readScaledVectors(std::uint32_t valueBytes, bool shared)
    {
        requireDimension(3);
        const auto values  = knotsControls(valueBytes, shared ? 2 : 4);
        const auto count   = values.size() / (shared ? 2 : 4);
        const auto scales  = reader.Floats(at(object, layout->Find("ControlScales", kMemberReal32, 3).offset), 3);
        const auto offsets = reader.Floats(at(object, layout->Find("ControlOffsets", kMemberReal32, 3).offset), 3);
        setKnots(values, count, knotScale(floatFromHighWord(image.U16(at(object, layout->Find("OneOverKnotScaleTrunc", kMemberUInt16).offset)))));
        for (std::size_t index = 0; index < count; ++index)
        {
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                const auto quantized = values[count + (shared ? index : index * 3 + axis)];
                curve.controls.push_back(static_cast<float>(double(offsets[axis]) + double(scales[axis]) * quantized));
            }
        }
    }

    void readScaledRows(std::uint32_t valueBytes)
    {
        const auto dimension = curve.dimension;
        const auto ranges    = floatArray("ControlScaleOffsets");
        if (ranges.size() != std::size_t(dimension) * 2)
        {
            fail(Gr2Error::InvalidCurve);
        }
        const auto values = knotsControls(valueBytes, dimension + 1);
        const auto count  = values.size() / (dimension + 1);
        setKnots(values, count, knotScale(floatFromHighWord(image.U16(at(object, layout->Find("OneOverKnotScaleTrunc", kMemberUInt16).offset)))));
        for (std::size_t index = 0; index < count * dimension; ++index)
        {
            const auto axis = index % dimension;
            curve.controls.push_back(static_cast<float>(double(ranges[dimension + axis]) + double(ranges[axis]) * values[count + index]));
        }
    }

    void readDiagonals(std::uint32_t valueBytes, std::uint32_t stored)
    {
        requireDimension(9);
        const auto values  = knotsControls(valueBytes, stored + 1);
        const auto count   = values.size() / (stored + 1);
        const auto scales  = reader.Floats(at(object, layout->Find(stored == 1 ? "ControlScale" : "ControlScales", kMemberReal32, stored).offset), stored);
        const auto offsets = reader.Floats(at(object, layout->Find(stored == 1 ? "ControlOffset" : "ControlOffsets", kMemberReal32, stored).offset), stored);
        setKnots(values, count, knotScale(floatFromHighWord(image.U16(at(object, layout->Find("OneOverKnotScaleTrunc", kMemberUInt16).offset)))));
        for (std::size_t index = 0; index < count; ++index)
        {
            for (std::size_t cell = 0; cell < 9; ++cell)
            {
                const auto axis  = stored == 1 ? 0 : cell / 4;
                const auto value = double(offsets[axis]) + double(scales[axis]) * values[count + index * stored + axis];
                curve.controls.push_back(cell % 4 == 0 ? static_cast<float>(value) : 0.0F);
            }
        }
    }

    void readQuaternions(std::uint32_t valueBytes)
    {
        requireDimension(4);
        const auto            values = knotsControls(valueBytes, 4);
        const auto            count  = values.size() / 4;
        const auto            bits   = valueBytes * 8;
        const std::uint32_t   mask   = (1U << (bits - 1)) - 1;
        std::array<double, 4> scales{};
        std::array<double, 4> offsets{};
        quaternionRanges(image.U16(at(object, layout->Find("ScaleOffsetTableEntries", kMemberUInt16).offset)), mask, scales, offsets);
        setKnots(values, count, knotScale(image.F32(at(object, layout->Find("OneOverKnotScale", kMemberReal32).offset))));
        for (std::size_t index = 0; index < count; ++index)
        {
            const auto*           stored  = &values[count + index * 3];
            const bool            negate  = (stored[0] >> (bits - 1)) != 0;
            const auto            missing = ((stored[1] >> (bits - 2)) & 2U) | (stored[2] >> (bits - 1));
            std::array<double, 4> result{};
            double                squares = 0.0;
            for (std::uint32_t source = 0; source < 3; ++source)
            {
                const auto target = (missing + 1 + source) & 3U;
                result[target]    = offsets[target] + scales[target] * (stored[source] & mask);
                squares += result[target] * result[target];
            }
            const auto rebuilt = std::sqrt(std::max(0.0, 1.0 - squares));
            result[missing]    = negate ? -rebuilt : rebuilt;
            for (const double component : result)
            {
                curve.controls.push_back(static_cast<float>(component));
            }
        }
    }

    Reader&       reader;
    const Image&  image;
    Reference     object;
    const Layout* layout = nullptr;
};

Gr2Curve readCurve(Reader& reader, Reference track, const Layout& trackLayout, std::string_view name, std::uint32_t dimension)
{
    const auto& field = trackLayout.Find(name, kMemberInline);
    const auto& inner = reader.LayoutOf(reader.ElementType(field)).Find("CurveData", kMemberVariantReference);
    return CurveReader(reader, at(track, field.offset + inner.offset), dimension).curve;
}

Gr2Skeleton readSkeleton(Reader& reader, Reference object, Reference type)
{
    const auto& image   = reader.image;
    const auto& layout  = reader.LayoutOf(type);
    const auto& bones   = layout.Find("Bones", kMemberReferenceToArray);
    const auto& bone    = reader.LayoutOf(reader.ElementType(bones));
    const auto  name    = bone.Find("Name", kMemberString).offset;
    const auto  parent  = bone.Find("ParentIndex", kMemberInt32).offset;
    const auto  placed  = bone.Find("Transform", kMemberTransform).offset;
    const auto  inverse = bone.Find("InverseWorldTransform", kMemberReal32, 16).offset;
    Gr2Skeleton skeleton;
    skeleton.name             = reader.String(at(object, layout.Find("Name", kMemberString).offset));
    skeleton.lodType          = static_cast<std::int32_t>(image.U32(at(object, layout.Find("LODType", kMemberInt32).offset)));
    const auto [count, first] = reader.Array(object, bones, kGr2MaximumBones);
    for (std::uint32_t index = 0; index < count; ++index)
    {
        const auto base = at(first, std::uint64_t(index) * bone.size);
        Gr2Bone    item;
        item.name            = reader.String(at(base, name));
        item.parentIndex     = static_cast<std::int32_t>(image.U32(at(base, parent)));
        item.transform.flags = image.U32(at(base, placed));
        const auto values    = reader.Floats(at(base, placed + 4), 16);
        std::copy_n(values.begin(), 3, item.transform.position.begin());
        std::copy_n(values.begin() + 3, 4, item.transform.orientation.begin());
        std::copy_n(values.begin() + 7, 9, item.transform.scaleShear.begin());
        std::ranges::copy(reader.Floats(at(base, inverse), 16), item.inverseWorld.begin());
        if (const auto* error = bone.TryFind("LODError"); error != nullptr && error->type == kMemberReal32)
        {
            item.lodError = reader.image.F32(at(base, error->offset));
        }
        if (item.parentIndex < -1 || item.parentIndex >= static_cast<std::int64_t>(count))
        {
            fail(Gr2Error::InvalidSkeleton);
        }
        skeleton.bones.push_back(std::move(item));
    }
    for (std::uint32_t index = 0; index < count; ++index)
    {
        std::uint32_t steps = 0;
        for (auto ancestor = skeleton.bones[index].parentIndex; ancestor != -1; ancestor = skeleton.bones[static_cast<std::size_t>(ancestor)].parentIndex)
        {
            if (++steps > count)
            {
                fail(Gr2Error::InvalidSkeleton);
            }
        }
    }
    return skeleton;
}

std::optional<std::pair<Reference, std::uint32_t>> indexArray(Reader& reader, Reference topology, const Layout& layout, std::string_view name, std::uint32_t bytes)
{
    const auto* field = layout.TryFind(name);
    if (field == nullptr)
    {
        return std::nullopt;
    }
    if (field->type != kMemberReferenceToArray || reader.LayoutOf(reader.ElementType(*field)).size != bytes)
    {
        fail(Gr2Error::InvalidMesh);
    }
    const auto [count, first] = reader.Array(topology, *field, kGr2MaximumIndices);
    return count == 0 ? std::nullopt : std::optional(std::pair(first, count));
}

constexpr std::uint32_t kMaximumMaterialDepth = 4;

std::uint64_t materialKey(Reference object)
{
    return (static_cast<std::uint64_t>(object.section) << 32U) | object.offset;
}

std::string findTexture(Reader& reader, Reference object, Reference type, std::uint32_t depth)
{
    const auto& image  = reader.image;
    const auto& layout = reader.LayoutOf(type);
    if (const auto* texture = layout.TryFind("Texture"); texture != nullptr && texture->type == kMemberReference)
    {
        if (const auto target = image.Pointer(at(object, texture->offset)))
        {
            const auto source = reader.String(at(*target, reader.LayoutOf(reader.ElementType(*texture)).Find("FromFileName", kMemberString).offset));
            if (!source.empty())
            {
                return source;
            }
        }
    }
    const auto* maps = layout.TryFind("Maps");
    if (maps == nullptr || maps->type != kMemberReferenceToArray || depth >= kMaximumMaterialDepth)
    {
        return {};
    }
    const auto& map   = reader.LayoutOf(reader.ElementType(*maps));
    const auto* inner = map.TryFind("Map");
    if (inner == nullptr || inner->type != kMemberReference)
    {
        return {};
    }
    const auto key  = materialKey(object);
    auto&      node = reader.materials[key];
    if (node.found && node.found->second >= depth)
    {
        return node.found->first;
    }
    if (node.emptyFrom <= depth)
    {
        return {};
    }
    if (!reader.expanding.insert(key).second)
    {
        ++reader.cuts;
        return {};
    }
    const auto cutsBefore     = reader.cuts;
    const auto [count, first] = reader.Array(object, *maps, kGr2MaximumMaterialMaps);
    std::string found;
    for (std::uint32_t index = 0; index < count && found.empty(); ++index)
    {
        if (const auto target = image.Pointer(at(first, std::uint64_t(index) * map.size + inner->offset)))
        {
            ++reader.visits;
            found = findTexture(reader, *target, reader.ElementType(*inner), depth + 1);
        }
    }
    reader.expanding.erase(key);
    if (!found.empty())
    {
        node.found = std::pair(found, depth);
    }
    else if (reader.cuts == cutsBefore)
    {
        // A search cut short by a material still being expanded says nothing about that material alone.
        node.emptyFrom = std::min(node.emptyFrom, depth);
    }
    return found;
}

Gr2Material readMaterial(Reader& reader, Reference object, Reference type)
{
    Gr2Material material;
    material.name          = reader.String(at(object, reader.LayoutOf(type).Find("Name", kMemberString).offset));
    material.textureSource = findTexture(reader, object, type, 0);
    return material;
}

Gr2Mesh readMesh(Reader& reader, Reference object, Reference type)
{
    const auto& image  = reader.image;
    const auto& layout = reader.LayoutOf(type);
    Gr2Mesh     mesh;
    mesh.name = reader.String(at(object, layout.Find("Name", kMemberString).offset));

    const auto& vertexData = layout.Find("PrimaryVertexData", kMemberReference);
    if (const auto data = image.Pointer(at(object, vertexData.offset)))
    {
        const auto& vertices = reader.LayoutOf(reader.ElementType(vertexData)).Find("Vertices", kMemberReferenceToVariantArray);
        const auto  slot     = at(*data, vertices.offset);
        const auto  count    = image.U32(at(slot, 4));
        if (count > kGr2MaximumVertices)
        {
            fail(Gr2Error::TooManyItems);
        }
        if (count != 0)
        {
            const auto& vertex   = reader.LayoutOf(reader.Target(slot));
            const auto  first    = reader.Target(at(slot, 8));
            const auto  position = vertex.Find("Position", kMemberReal32, 3).offset;
            const auto* weights  = vertex.TryFind("BoneWeights");
            const auto* indices  = vertex.TryFind("BoneIndices");
            const auto* normal   = vertex.TryFind("Normal");
            const auto* texture  = vertex.TryFind("TextureCoordinates0");
            if ((normal != nullptr && (normal->type != kMemberReal32 || normal->width != 3)) || (texture != nullptr && (texture->type != kMemberReal32 || texture->width < 2)))
            {
                fail(Gr2Error::InvalidMesh);
            }
            const auto bytes = [](const Field* field)
            {
                return field != nullptr && MemberUnitBytes(field->type) == 1U && field->width >= 1 && field->width <= 4;
            };
            if ((weights != nullptr) != (indices != nullptr) || (weights != nullptr && (!bytes(weights) || !bytes(indices) || weights->width != indices->width)))
            {
                fail(Gr2Error::InvalidMesh);
            }
            for (std::uint32_t index = 0; index < count; ++index)
            {
                const auto base   = at(first, std::uint64_t(index) * vertex.size);
                const auto values = reader.Floats(at(base, position), 3);
                mesh.positions.push_back({ values[0], values[1], values[2] });
                if (normal != nullptr)
                {
                    const auto cells = reader.Floats(at(base, normal->offset), 3);
                    mesh.normals.push_back({ cells[0], cells[1], cells[2] });
                }
                if (texture != nullptr)
                {
                    const auto cells = reader.Floats(at(base, texture->offset), 2);
                    mesh.textureCoordinates.push_back({ cells[0], cells[1] });
                }
                if (weights != nullptr)
                {
                    std::array<std::uint8_t, 4> boneWeights{};
                    std::array<std::uint8_t, 4> boneIndices{};
                    for (std::uint32_t lane = 0; lane < weights->width; ++lane)
                    {
                        boneWeights[lane] = image.U8(at(base, weights->offset + lane));
                        boneIndices[lane] = image.U8(at(base, indices->offset + lane));
                    }
                    mesh.boneWeights.push_back(boneWeights);
                    mesh.boneIndices.push_back(boneIndices);
                }
            }
        }
    }

    const auto& topology = layout.Find("PrimaryTopology", kMemberReference);
    if (const auto data = image.Pointer(at(object, topology.offset)))
    {
        const auto& inner = reader.LayoutOf(reader.ElementType(topology));
        if (const auto wide = indexArray(reader, *data, inner, "Indices", 4))
        {
            for (std::uint32_t index = 0; index < wide->second; ++index)
            {
                mesh.indices.push_back(image.U32(at(wide->first, std::uint64_t(index) * 4)));
            }
        }
        else if (const auto narrow = indexArray(reader, *data, inner, "Indices16", 2))
        {
            for (std::uint32_t index = 0; index < narrow->second; ++index)
            {
                mesh.indices.push_back(image.U16(at(narrow->first, std::uint64_t(index) * 2)));
            }
        }
        if (const auto* groups = inner.TryFind("Groups"); groups != nullptr && groups->type == kMemberReferenceToArray)
        {
            const auto& group         = reader.LayoutOf(reader.ElementType(*groups));
            const auto  material      = group.Find("MaterialIndex", kMemberInt32).offset;
            const auto  firstTriangle = group.Find("TriFirst", kMemberInt32).offset;
            const auto  triangleCount = group.Find("TriCount", kMemberInt32).offset;
            const auto [count, first] = reader.Array(*data, *groups, kGr2MaximumTriangleGroups);
            for (std::uint32_t index = 0; index < count; ++index)
            {
                const auto base = at(first, std::uint64_t(index) * group.size);
                mesh.groups.push_back({ image.U32(at(base, material)), image.U32(at(base, firstTriangle)), image.U32(at(base, triangleCount)) });
            }
        }
    }

    if (const auto* materials = layout.TryFind("MaterialBindings"); materials != nullptr && materials->type == kMemberReferenceToArray)
    {
        const auto& bound         = reader.LayoutOf(reader.ElementType(*materials));
        const auto& material      = bound.Find("Material", kMemberReference);
        const auto [count, first] = reader.Array(object, *materials, kGr2MaximumMaterials);
        for (std::uint32_t index = 0; index < count; ++index)
        {
            const auto target = image.Pointer(at(first, std::uint64_t(index) * bound.size + material.offset));
            if (!target)
            {
                mesh.materials.emplace_back();
                continue;
            }
            mesh.materials.push_back(readMaterial(reader, *target, reader.ElementType(material)));
        }
    }

    const auto& bindings      = layout.Find("BoneBindings", kMemberReferenceToArray);
    const auto& binding       = reader.LayoutOf(reader.ElementType(bindings));
    const auto  boneName      = binding.Find("BoneName", kMemberString).offset;
    const auto [count, first] = reader.Array(object, bindings, kGr2MaximumBoneBindings);
    for (std::uint32_t index = 0; index < count; ++index)
    {
        mesh.boneBindings.push_back(reader.String(at(first, std::uint64_t(index) * binding.size + boneName)));
    }

    if (mesh.indices.size() % 3 != 0 || std::ranges::any_of(mesh.indices, [&](std::uint32_t index)
                                                            {
                                                                return index >= mesh.positions.size();
                                                            }))
    {
        fail(Gr2Error::InvalidMesh);
    }
    const std::uint64_t triangles = mesh.indices.size() / 3;
    for (const auto& group : mesh.groups)
    {
        if (std::uint64_t(group.firstTriangle) + group.triangleCount > triangles)
        {
            fail(Gr2Error::InvalidMesh);
        }
    }
    for (std::size_t index = 0; index < mesh.boneWeights.size(); ++index)
    {
        for (std::size_t lane = 0; lane < 4; ++lane)
        {
            if (mesh.boneWeights[index][lane] != 0 && mesh.boneIndices[index][lane] >= mesh.boneBindings.size())
            {
                fail(Gr2Error::InvalidMesh);
            }
        }
    }
    return mesh;
}

Gr2TrackGroup readTrackGroup(Reader& reader, Reference object, Reference type)
{
    const auto&   layout = reader.LayoutOf(type);
    const auto&   tracks = layout.Find("TransformTracks", kMemberReferenceToArray);
    const auto&   track  = reader.LayoutOf(reader.ElementType(tracks));
    const auto    name   = track.Find("Name", kMemberString).offset;
    const auto    flags  = track.Find("Flags", kMemberInt32).offset;
    Gr2TrackGroup group;
    group.name = reader.String(at(object, layout.Find("Name", kMemberString).offset));
    // Vector and text tracks are only counted, but a count needs the whole array it counts.
    const auto counted = [&](std::string_view member)
    {
        const auto& field         = layout.Find(member, kMemberReferenceToArray);
        const auto [items, start] = reader.Array(object, field, kGr2MaximumTracks);
        if (items != 0)
        {
            static_cast<void>(reader.image.Bytes(start, std::uint64_t(items) * (field.referenceType ? reader.LayoutOf(*field.referenceType).size : 1)));
        }
        return items;
    };
    group.vectorTrackCount    = counted("VectorTracks");
    group.textTrackCount      = counted("TextTracks");
    const auto [count, first] = reader.Array(object, tracks, kGr2MaximumTracks);
    for (std::uint32_t index = 0; index < count; ++index)
    {
        const auto        base = at(first, std::uint64_t(index) * track.size);
        Gr2TransformTrack item;
        item.name        = reader.String(at(base, name));
        item.flags       = static_cast<std::int32_t>(reader.image.U32(at(base, flags)));
        item.orientation = readCurve(reader, base, track, "OrientationCurve", 4);
        item.position    = readCurve(reader, base, track, "PositionCurve", 3);
        item.scaleShear  = readCurve(reader, base, track, "ScaleShearCurve", 9);
        group.transformTracks.push_back(std::move(item));
    }
    if (const auto* errors = layout.TryFind("TransformLODErrors"); errors != nullptr && errors->type == kMemberReferenceToArray)
    {
        const auto [items, start] = reader.Array(object, *errors, kGr2MaximumTracks);
        group.transformLodErrors  = reader.Floats(start, items);
    }
    return group;
}

Gr2Animation readAnimation(Reader& reader, Reference object, Reference type)
{
    const auto&  layout = reader.LayoutOf(type);
    const auto&  groups = layout.Find("TrackGroups", kMemberArrayOfReferences);
    const auto   name   = reader.LayoutOf(reader.ElementType(groups)).Find("Name", kMemberString).offset;
    Gr2Animation animation;
    animation.name         = reader.String(at(object, layout.Find("Name", kMemberString).offset));
    animation.duration     = finite(reader.image.F32(at(object, layout.Find("Duration", kMemberReal32).offset)));
    animation.timeStep     = finite(reader.image.F32(at(object, layout.Find("TimeStep", kMemberReal32).offset)));
    animation.oversampling = finite(reader.image.F32(at(object, layout.Find("Oversampling", kMemberReal32).offset)));
    for (const auto group : reader.References(object, groups, kGr2MaximumTrackGroups))
    {
        animation.trackGroups.push_back(reader.String(at(group, name)));
    }
    return animation;
}

template <typename Result, typename Body>
std::expected<Result, Gr2Error> guarded(Body&& body)
{
    try
    {
        return body();
    }
    catch (const Failure& failure)
    {
        return std::unexpected(failure.error);
    }
}

} // namespace

std::string_view Gr2FileNameOf(std::string_view path)
{
    const auto slash = path.find_last_of("/\\");
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

std::string_view Gr2ErrorMessage(Gr2Error error)
{
    switch (error)
    {
        case Gr2Error::TooLarge:
            return "The GR2 file is larger than this reader accepts.";
        case Gr2Error::NotGr2:
            return "The file is not a GR2 file.";
        case Gr2Error::UnsupportedProfile:
            return "The GR2 file uses a version, pointer size or compression that this reader does not support.";
        case Gr2Error::Truncated:
            return "The GR2 file is shorter than its header describes.";
        case Gr2Error::InvalidSection:
            return "A GR2 section has an invalid layout.";
        case Gr2Error::InvalidCompression:
            return "A GR2 section cannot be expanded.";
        case Gr2Error::InvalidFixup:
            return "A GR2 pointer fixup is out of range.";
        case Gr2Error::InvalidMarshalling:
            return "A GR2 marshalling fixup is invalid.";
        case Gr2Error::InvalidType:
            return "A GR2 type definition is invalid.";
        case Gr2Error::InvalidReference:
            return "A GR2 reference is missing or out of range.";
        case Gr2Error::InvalidString:
            return "A GR2 string is unterminated or its index is out of range.";
        case Gr2Error::MissingStringDatabase:
            return "The GR2 file needs a string database.";
        case Gr2Error::StringDatabaseMismatch:
            return "The string database does not match the GR2 file.";
        case Gr2Error::MissingMember:
            return "A GR2 object lacks an expected member.";
        case Gr2Error::TooManyItems:
            return "A GR2 array is longer than this reader accepts.";
        case Gr2Error::UnsupportedCurve:
            return "The GR2 file uses a curve format that this reader does not support.";
        case Gr2Error::InvalidCurve:
            return "A GR2 curve is invalid.";
        case Gr2Error::InvalidSkeleton:
            return "A GR2 skeleton has an invalid bone hierarchy.";
        case Gr2Error::InvalidMesh:
            return "A GR2 mesh has an invalid vertex, index, group or bone binding layout.";
        case Gr2Error::NonFiniteValue:
            return "A GR2 value is not a finite number.";
    }
    return "Unknown GR2 error.";
}

std::expected<Gr2StringDatabase, Gr2Error> ParseGr2StringDatabase(std::span<const std::byte> bytes)
{
    return guarded<Gr2StringDatabase>([&]
                                      {
                                          const auto image = ParseImage(bytes);
                                          if (image.stringDatabaseCrc != 0)
                                          {
                                              fail(Gr2Error::UnsupportedProfile);
                                          }
                                          Reader      reader(image, nullptr);
                                          const auto& layout = reader.LayoutOf(image.rootType);
                                          const auto& field  = layout.Find("Strings", kMemberReferenceToArray);
                                          const auto& entry  = reader.LayoutOf(reader.ElementType(field));
                                          const auto  text   = entry.Find("String", kMemberString).offset;

                                          Gr2StringDatabase database;
                                          database.crc              = image.U32(at(image.rootObject, layout.Find("DatabaseCRC", kMemberUInt32).offset));
                                          const auto [count, first] = reader.Array(image.rootObject, field, kGr2MaximumStrings);
                                          for (std::uint32_t index = 0; index < count; ++index)
                                          {
                                              database.strings.push_back(reader.String(at(first, std::uint64_t(index) * entry.size + text)));
                                          }
                                          return database;
                                      });
}

std::expected<Gr2Document, Gr2Error> ParseGr2Document(std::span<const std::byte> bytes, const Gr2StringDatabase* strings)
{
    return guarded<Gr2Document>([&]
                                {
                                    const auto  image = ParseImage(bytes);
                                    Reader      reader(image, strings);
                                    const auto& layout     = reader.LayoutOf(image.rootType);
                                    const auto& skeletons  = layout.Find("Skeletons", kMemberArrayOfReferences);
                                    const auto& groups     = layout.Find("TrackGroups", kMemberArrayOfReferences);
                                    const auto& animations = layout.Find("Animations", kMemberArrayOfReferences);

                                    Gr2Document document;
                                    document.fromFileName = reader.String(at(image.rootObject, layout.Find("FromFileName", kMemberString).offset));
                                    for (const auto object : reader.References(image.rootObject, skeletons, kGr2MaximumSkeletons))
                                    {
                                        document.skeletons.push_back(readSkeleton(reader, object, reader.ElementType(skeletons)));
                                    }
                                    for (const auto object : reader.References(image.rootObject, groups, kGr2MaximumTrackGroups))
                                    {
                                        document.trackGroups.push_back(readTrackGroup(reader, object, reader.ElementType(groups)));
                                    }
                                    for (const auto object : reader.References(image.rootObject, animations, kGr2MaximumAnimations))
                                    {
                                        document.animations.push_back(readAnimation(reader, object, reader.ElementType(animations)));
                                    }
                                    if (const auto* meshes = layout.TryFind("Meshes"))
                                    {
                                        if (meshes->type != kMemberArrayOfReferences)
                                        {
                                            fail(Gr2Error::MissingMember);
                                        }
                                        for (const auto object : reader.References(image.rootObject, *meshes, kGr2MaximumMeshes))
                                        {
                                            document.meshes.push_back(readMesh(reader, object, reader.ElementType(*meshes)));
                                        }
                                    }
                                    document.materialVisits = reader.visits;
                                    return document;
                                });
}

} // namespace rerevved::tools
