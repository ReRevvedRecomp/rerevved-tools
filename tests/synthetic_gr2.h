#pragma once

#include "core/oodle1_model.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace synthetic_gr2
{

using rerevved::tools::oodle1::kAdjustedSums;
using rerevved::tools::oodle1::kNormBits;
using rerevved::tools::oodle1::kNormCount;
using rerevved::tools::oodle1::Model;

inline constexpr std::uint32_t kHeaderOffset       = 32;
inline constexpr std::uint32_t kSectionTableOffset = 104;
inline constexpr std::uint32_t kSectionRecordBytes = 44;
inline constexpr std::uint32_t kDataOffset         = 456;

class ArithmeticWriter
{
public:
    void Range(std::int64_t start, std::int64_t count, std::int64_t scale)
    {
        renormalize();
        const auto unit = range >> static_cast<std::uint32_t>(kNormBits);
        add(unit * static_cast<std::uint32_t>(start));
        range = start + count < scale ? unit * static_cast<std::uint32_t>(count) : range - unit * static_cast<std::uint32_t>(start);
    }

    void Bit(std::uint32_t value)
    {
        renormalize();
        take(range >> 1U, value, 2);
    }

    void Value(std::uint32_t value, std::uint32_t scale)
    {
        renormalize();
        take(range / scale, value, scale);
    }

    // The decoder reads the interval start one bit late, so the stream is the number shifted left once.
    [[nodiscard]] std::vector<std::byte> Finish() const
    {
        std::vector<std::byte> stream;
        for (std::size_t index = 0; index < digits.size(); ++index)
        {
            const auto next = index + 1 < digits.size() ? digits[index + 1] : std::uint8_t{ 0 };
            stream.push_back(static_cast<std::byte>(((digits[index] << 1U) | (next >> 7U)) & 0xFFU));
        }
        return stream;
    }

private:
    void renormalize()
    {
        while (range <= 0x800000)
        {
            digits.push_back(0);
            range <<= 8U;
        }
    }

    void take(std::uint32_t divisor, std::uint32_t value, std::uint32_t scale)
    {
        add(divisor * value);
        range = value + 1 < scale ? divisor : range - divisor * value;
    }

    void add(std::uint32_t amount)
    {
        std::uint64_t carry = amount;
        for (auto index = digits.size(); index-- > 0 && carry != 0;)
        {
            carry += digits[index];
            digits[index] = static_cast<std::uint8_t>(carry & 0xFFU);
            carry >>= 8U;
        }
    }

    std::vector<std::uint8_t> digits{ 0 };
    std::uint32_t             range = 1U << 7U;
};

inline void EncodeSymbol(Model& model, ArithmeticWriter& writer, std::int64_t symbol, std::uint32_t escapeScale)
{
    model.Prepare();
    for (std::size_t index = 1; index <= model.SummedLength(); ++index)
    {
        if (model.Value(index) == symbol && model.Summed(index + 1) > model.Summed(index))
        {
            writer.Range(model.Summed(index) - kAdjustedSums, model.Summed(index + 1) - model.Summed(index), kNormCount);
            static_cast<void>(model.NoteCoded(index));
            return;
        }
    }
    writer.Range(0, model.Summed(1) - kAdjustedSums, kNormCount);
    static_cast<void>(model.NoteCoded(0));
    std::size_t recent = 0;
    for (auto index = model.SummedLength() + 1; index <= model.SinglesLength() && recent == 0; ++index)
    {
        recent = model.Value(index) == symbol ? index : 0;
    }
    if (recent != 0)
    {
        writer.Bit(1);
        writer.Value(static_cast<std::uint32_t>(recent - model.SummedLength() - 1), static_cast<std::uint32_t>(model.SinglesLength() - model.SummedLength()));
        model.NoteRepeat(recent);
        return;
    }
    if (model.SinglesLength() != model.SummedLength())
    {
        writer.Bit(0);
    }
    const auto fresh = model.NewIndex();
    writer.Value(static_cast<std::uint32_t>(symbol), escapeScale);
    model.SetValue(fresh, symbol);
}

inline std::vector<std::byte> EncodeOodle1(std::span<const std::byte> data, std::uint32_t first16Bit, std::uint32_t first8Bit, bool bigEndianHeader)
{
    constexpr std::uint32_t kWindow = 2047;
    std::vector<std::byte>  encoded;
    for (int block = 0; block < 3; ++block)
    {
        for (const std::uint32_t word : { 256U | (kWindow << 9U), 256U | (kWindow << 9U), 0x41414141U })
        {
            for (std::uint32_t byte = 0; byte < 4; ++byte)
            {
                encoded.push_back(static_cast<std::byte>((word >> ((bigEndianHeader ? 3 - byte : byte) * 8)) & 0xFFU));
            }
        }
    }

    ArithmeticWriter writer;
    std::size_t      position = 0;
    for (const std::size_t stop : { std::size_t{ first16Bit }, std::size_t{ first8Bit }, data.size() })
    {
        if (position >= stop)
        {
            continue;
        }
        std::vector<Model>                  bytes(4, Model(255, 256));
        std::vector<Model>                  lengths(65, Model(64, 65));
        Model                               low(3, 4);
        Model                               high(1, 2);
        std::array<std::optional<Model>, 2> middle;
        std::uint32_t                       last    = 0;
        std::uint32_t                       decoded = 0;
        while (position < stop)
        {
            std::uint32_t length   = 0;
            std::uint32_t distance = 0;
            for (std::uint32_t candidate = 1; candidate <= std::min(decoded, kWindow + 1); ++candidate)
            {
                std::uint32_t run = 0;
                while (run < 61 && position + run < stop && data[position + run] == data[position + run - candidate])
                {
                    ++run;
                }
                if (run > length)
                {
                    length   = run;
                    distance = candidate;
                }
                if (length == 61)
                {
                    break;
                }
            }
            if (length < 3)
            {
                EncodeSymbol(lengths[last], writer, 0, 65);
                EncodeSymbol(bytes[position & 3U], writer, std::to_integer<std::int64_t>(data[position]), 256);
                last = 0;
                ++position;
                ++decoded;
                continue;
            }
            const auto offset  = distance - 1;
            const auto maximum = std::min(kWindow, decoded);
            EncodeSymbol(lengths[last], writer, length - 1, 65);
            EncodeSymbol(low, writer, offset & 3U, 4);
            EncodeSymbol(high, writer, offset >> 10U, (maximum >> 10U) + 1);
            auto& middleModel = middle[offset >> 10U];
            if (!middleModel)
            {
                middleModel.emplace(255, 256);
            }
            EncodeSymbol(*middleModel, writer, (offset >> 2U) & 0xFFU, maximum >= 1024 ? 256 : (maximum >> 2U) + 1);
            last = length - 1;
            position += length;
            decoded += length;
        }
    }
    const auto stream = writer.Finish();
    encoded.insert(encoded.end(), stream.begin(), stream.end());
    return encoded;
}

inline void Put32(std::vector<std::byte>& bytes, std::size_t offset, std::uint32_t value, bool bigEndian)
{
    for (std::uint32_t byte = 0; byte < 4; ++byte)
    {
        bytes[offset + byte] = static_cast<std::byte>((value >> ((bigEndian ? 3 - byte : byte) * 8)) & 0xFFU);
    }
}

inline std::uint32_t Get32(const std::vector<std::byte>& bytes, std::size_t offset, bool bigEndian)
{
    std::uint32_t value = 0;
    for (std::uint32_t byte = 0; byte < 4; ++byte)
    {
        value |= std::to_integer<std::uint32_t>(bytes[offset + byte]) << ((bigEndian ? 3 - byte : byte) * 8);
    }
    return value;
}

inline constexpr std::uint32_t kWords    = 0;
inline constexpr std::uint32_t kShorts   = 1;
inline constexpr std::uint32_t kBytes    = 2;
inline constexpr std::uint32_t kLastByte = 3;
// The words of section 6, which a fixture can give the type definitions as retail files do.
inline constexpr std::uint32_t kTypeWords = 4;

struct Slot
{
    std::uint32_t region = 0;
    std::uint32_t offset = 0;
};

struct MemberSpec
{
    MemberSpec(std::uint32_t type, std::string_view name, std::optional<Slot> reference = std::nullopt, std::uint32_t width = 1)
    : type(type)
    , name(name)
    , reference(reference)
    , width(width)
    {
    }

    std::uint32_t       type;
    std::string_view    name;
    std::optional<Slot> reference;
    std::uint32_t       width;
};

class Fixture
{
public:
    explicit Fixture(bool bigEndian, std::uint32_t databaseCrc = 0)
    : bigEndian(bigEndian)
    , databaseCrc(databaseCrc)
    {
    }

    std::vector<std::string> strings;

    Slot U8(std::uint32_t region, std::uint32_t value)
    {
        return put(region, value, 1);
    }

    Slot U16(std::uint32_t region, std::uint32_t value)
    {
        return put(region, value, 2);
    }

    Slot U32(std::uint32_t region, std::uint32_t value)
    {
        return put(region, value, 4);
    }

    Slot F32(std::uint32_t region, float value)
    {
        return put(region, std::bit_cast<std::uint32_t>(value), 4);
    }

    Slot Pointer(std::uint32_t region, std::optional<Slot> target)
    {
        const auto slot = put(region, 0, 4);
        if (target)
        {
            pointers.emplace_back(slot, *target);
        }
        return slot;
    }

    Slot PointerToSecond(std::uint32_t region, std::uint32_t offset)
    {
        const auto slot = put(region, 0, 4);
        secondPointers.emplace_back(slot, offset);
        return slot;
    }

    void Second(float value)
    {
        const auto bits = std::bit_cast<std::uint32_t>(value);
        for (std::uint32_t byte = 0; byte < 4; ++byte)
        {
            second.push_back(static_cast<std::byte>((bits >> ((bigEndian ? 3 - byte : byte) * 8)) & 0xFFU));
        }
    }

    void TypesInSection6()
    {
        typeRegion = kTypeWords;
    }

    [[nodiscard]] std::uint32_t Offset(Slot slot) const
    {
        const auto words  = static_cast<std::uint32_t>((regions[kWords].size() + 3) & ~std::size_t{ 3 });
        const auto shorts = static_cast<std::uint32_t>((regions[kShorts].size() + 1) & ~std::size_t{ 1 });
        return slot.region == kWords || slot.region == kTypeWords ? slot.offset : slot.region == kShorts ? words + slot.offset
                                                                                                         : words + shorts + slot.offset;
    }

    Slot Text(std::string_view text)
    {
        const Slot slot{ kBytes, static_cast<std::uint32_t>(regions[kBytes].size()) };
        for (const char ch : text)
        {
            U8(kBytes, static_cast<unsigned char>(ch));
        }
        U8(kBytes, 0);
        return slot;
    }

    Slot Name(std::uint32_t region, std::string_view text)
    {
        if (databaseCrc == 0)
        {
            return Pointer(region, Text(text));
        }
        auto found = std::ranges::find(strings, text);
        if (found == strings.end())
        {
            found = strings.insert(strings.end(), std::string(text));
        }
        return U32(region, static_cast<std::uint32_t>(found - strings.begin()));
    }

    Slot Type(std::initializer_list<MemberSpec> members)
    {
        const Slot slot{ typeRegion, static_cast<std::uint32_t>(regions[typeRegion].size()) };
        for (const auto& member : members)
        {
            U32(typeRegion, member.type);
            Name(typeRegion, member.name);
            Pointer(typeRegion, member.reference);
            U32(typeRegion, member.width);
            for (int unused = 0; unused < 4; ++unused)
            {
                U32(typeRegion, 0);
            }
        }
        for (int word = 0; word < 8; ++word)
        {
            U32(typeRegion, 0);
        }
        return slot;
    }

    void Marshal(Slot object, Slot type, std::uint32_t count = 1)
    {
        marshalled.push_back({ object, type, count });
    }

    void MarshalSecond(Slot type, std::uint32_t count)
    {
        secondMarshalled = { { Slot{}, type, count } };
    }

    [[nodiscard]] std::uint32_t End(std::uint32_t region) const
    {
        return static_cast<std::uint32_t>(regions[region].size());
    }

    void Root(Slot type, Slot object)
    {
        rootType   = type;
        rootObject = object;
    }

    [[nodiscard]] std::vector<std::byte> Build() const
    {
        auto runs = regions;
        runs[kWords].resize((runs[kWords].size() + 3) & ~std::size_t{ 3 });
        runs[kShorts].resize((runs[kShorts].size() + 1) & ~std::size_t{ 1 });
        const std::array<std::uint32_t, 5> bases{ 0, static_cast<std::uint32_t>(runs[kWords].size()), static_cast<std::uint32_t>(runs[kWords].size() + runs[kShorts].size()), static_cast<std::uint32_t>(runs[kWords].size() + runs[kShorts].size() + runs[kBytes].size() - 1), 0 };
        const auto                         sectionOf = [](Slot slot)
        {
            return slot.region == kTypeWords ? 6U : 0U;
        };
        const auto final = [&](Slot slot)
        {
            return bases[slot.region] + slot.offset;
        };

        std::vector<std::byte> section;
        for (std::size_t index = 0; index < 3; ++index)
        {
            section.insert(section.end(), runs[index].begin(), runs[index].end());
        }
        const auto data = bigEndian ? EncodeOodle1(section, bases[kShorts], bases[kBytes], true) : section;

        const auto             secondData      = bigEndian && !second.empty() ? EncodeOodle1(second, static_cast<std::uint32_t>(second.size()), static_cast<std::uint32_t>(second.size()), true) : second;
        const auto             typePointers    = static_cast<std::uint32_t>(std::ranges::count_if(pointers, [&](const auto& pair)
                                                                                                  {
                                                                                       return sectionOf(pair.first) == 6;
                                                                                                  }));
        const auto             pointerCount    = static_cast<std::uint32_t>(pointers.size() + secondPointers.size()) - typePointers;
        const auto             pointerTable    = kDataOffset + static_cast<std::uint32_t>(data.size());
        const auto             marshalledTable = pointerTable + pointerCount * 12;
        const auto             secondOffset    = marshalledTable + static_cast<std::uint32_t>(marshalled.size()) * 16;
        const auto             secondTable     = secondOffset + static_cast<std::uint32_t>(secondData.size());
        const auto             typeOffset      = secondTable + static_cast<std::uint32_t>(secondMarshalled.size()) * 16;
        const auto             typeTable       = typeOffset + static_cast<std::uint32_t>(regions[kTypeWords].size());
        const auto             fileSize        = typeTable + typePointers * 12;
        std::vector<std::byte> file(fileSize);
        const auto             word = [&](std::size_t offset, std::uint32_t value)
        {
            Put32(file, offset, value, bigEndian);
        };

        const std::array<std::uint32_t, 4> magic = bigEndian ? std::array<std::uint32_t, 4>{ 0xB595110E, 0x4BB5A56A, 0x502828EB, 0x04B37825 } : std::array<std::uint32_t, 4>{ 0xC06CDE29, 0x2B53A4BA, 0xA5B7F525, 0xEEE266F6 };
        for (std::size_t index = 0; index < 4; ++index)
        {
            word(index * 4, magic[index]);
        }
        word(16, kDataOffset);
        word(kHeaderOffset, 7);
        word(kHeaderOffset + 4, fileSize);
        word(kHeaderOffset + 12, 72);
        word(kHeaderOffset + 16, 8);
        word(kHeaderOffset + 20, sectionOf(rootType));
        word(kHeaderOffset + 24, final(rootType));
        word(kHeaderOffset + 32, final(rootObject));
        word(kHeaderOffset + 56, databaseCrc);

        for (std::uint32_t index = 0; index < 8; ++index)
        {
            const auto record = kSectionTableOffset + index * kSectionRecordBytes;
            const bool used   = index == 0;
            word(record, bigEndian ? 2 : 0);
            word(record + 4, used ? kDataOffset : pointerTable);
            word(record + 8, used ? static_cast<std::uint32_t>(data.size()) : 0);
            word(record + 12, used ? static_cast<std::uint32_t>(section.size()) : 0);
            word(record + 16, 4);
            word(record + 20, used ? bases[kShorts] : 0);
            word(record + 24, used ? bases[kBytes] : 0);
            word(record + 28, used ? pointerTable : marshalledTable);
            word(record + 32, used ? pointerCount : 0);
            word(record + 36, used ? marshalledTable : fileSize);
            word(record + 40, used ? static_cast<std::uint32_t>(marshalled.size()) : 0);
            if (index == 6 && !regions[kTypeWords].empty())
            {
                const auto size = static_cast<std::uint32_t>(regions[kTypeWords].size());
                word(record, 0);
                word(record + 4, typeOffset);
                word(record + 8, size);
                word(record + 12, size);
                word(record + 20, size);
                word(record + 24, size);
                word(record + 28, typeTable);
                word(record + 32, typePointers);
            }
            if (index == 1 && !second.empty())
            {
                word(record + 4, secondOffset);
                word(record + 8, static_cast<std::uint32_t>(secondData.size()));
                word(record + 12, static_cast<std::uint32_t>(second.size()));
                word(record + 20, static_cast<std::uint32_t>(second.size()));
                word(record + 24, static_cast<std::uint32_t>(second.size()));
                if (!secondMarshalled.empty())
                {
                    word(record + 20, 0);
                    word(record + 24, 0);
                    word(record + 36, secondTable);
                    word(record + 40, static_cast<std::uint32_t>(secondMarshalled.size()));
                }
            }
        }
        for (std::size_t index = 0; index < secondMarshalled.size(); ++index)
        {
            word(secondTable + index * 16, secondMarshalled[index].count);
            word(secondTable + index * 16 + 4, 0);
            word(secondTable + index * 16 + 8, sectionOf(secondMarshalled[index].type));
            word(secondTable + index * 16 + 12, final(secondMarshalled[index].type));
        }
        std::ranges::copy(secondData, file.begin() + secondOffset);
        for (std::size_t index = 0; index < secondPointers.size(); ++index)
        {
            const auto at = pointerTable + (pointers.size() - typePointers + index) * 12;
            word(at, final(secondPointers[index].first));
            word(at + 4, 1);
            word(at + 8, secondPointers[index].second);
        }
        std::ranges::copy(data, file.begin() + kDataOffset);
        std::ranges::copy(regions[kTypeWords], file.begin() + typeOffset);
        std::size_t mainNext = 0;
        std::size_t typeNext = 0;
        for (const auto& [from, to] : pointers)
        {
            const auto at = sectionOf(from) == 6 ? typeTable + typeNext++ * 12 : pointerTable + mainNext++ * 12;
            word(at, final(from));
            word(at + 4, sectionOf(to));
            word(at + 8, final(to));
        }
        for (std::size_t index = 0; index < marshalled.size(); ++index)
        {
            word(marshalledTable + index * 16, marshalled[index].count);
            word(marshalledTable + index * 16 + 4, final(marshalled[index].object));
            word(marshalledTable + index * 16 + 8, sectionOf(marshalled[index].type));
            word(marshalledTable + index * 16 + 12, final(marshalled[index].type));
        }
        return file;
    }

private:
    struct Marshalled
    {
        Slot          object;
        Slot          type;
        std::uint32_t count = 1;
    };

    Slot put(std::uint32_t region, std::uint32_t value, std::uint32_t width)
    {
        auto&      run = regions[region];
        const Slot slot{ region, static_cast<std::uint32_t>(run.size()) };
        for (std::uint32_t byte = 0; byte < width; ++byte)
        {
            run.push_back(static_cast<std::byte>((value >> ((bigEndian ? width - 1 - byte : byte) * 8)) & 0xFFU));
        }
        return slot;
    }

    bool                                        bigEndian;
    std::uint32_t                               databaseCrc;
    std::array<std::vector<std::byte>, 5>       regions;
    std::uint32_t                               typeRegion = kWords;
    std::vector<std::pair<Slot, Slot>>          pointers;
    std::vector<std::pair<Slot, std::uint32_t>> secondPointers;
    std::vector<std::byte>                      second;
    std::vector<Marshalled>                     marshalled;
    std::vector<Marshalled>                     secondMarshalled;
    Slot                                        rootType;
    Slot                                        rootObject;
};

inline std::vector<std::byte> BuildStringDatabase(const std::vector<std::string>& strings, std::uint32_t crc)
{
    Fixture    fixture(false);
    const auto entryType = fixture.Type({ { 8, "String" } });
    const auto rootType  = fixture.Type({ { 3, "Strings", entryType }, { 20, "DatabaseCRC" } });
    const Slot first{ kWords, fixture.U32(kWords, 0).offset + 4 };
    for (const auto& text : strings)
    {
        fixture.Name(kWords, text);
    }
    const auto root = fixture.U32(kWords, static_cast<std::uint32_t>(strings.size()));
    fixture.Pointer(kWords, first);
    fixture.U32(kWords, crc);
    fixture.Root(rootType, root);
    return fixture.Build();
}

// A rigid piece: one mesh of one triangle on one bone, its vertices alone in section 1 and its indices alone in the 16 bit run of section 0.
struct RigidPiece
{
    std::vector<std::byte> file;
    std::uint32_t          vertexCount     = 0;
    std::uint32_t          indexCount      = 0;
    std::uint32_t          triCount        = 0;
    std::uint32_t          boxMinimum      = 0;
    std::uint32_t          boneName        = 0;
    std::uint32_t          groupsPointer   = 0;
    std::uint32_t          bindingsPointer = 0;
};

inline RigidPiece BuildRigidPiece(std::string_view lastVertexMember = "TextureCoordinates0", std::uint32_t meshCount = 1, bool bigEndian = false, bool referencedShort = false)
{
    Fixture    fixture(bigEndian);
    const auto vertexType  = fixture.Type({ { 10, "Position", std::nullopt, 3 }, { 10, "Normal", std::nullopt, 3 }, { 10, "Tangent", std::nullopt, 3 }, { 10, "Binormal", std::nullopt, 3 }, { 10, lastVertexMember, std::nullopt, 3 } });
    const auto int32Type   = fixture.Type({ { 19, "Int32" } });
    const auto int16Type   = fixture.Type({ { 15, "Int16" } });
    const auto groupType   = fixture.Type({ { 19, "MaterialIndex" }, { 19, "TriFirst" }, { 19, "TriCount" } });
    const auto bindingType = fixture.Type({ { 8, "BoneName" }, { 10, "OBBMin", std::nullopt, 3 }, { 10, "OBBMax", std::nullopt, 3 } });
    const auto dataType    = fixture.Type({ { 7, "Vertices" } });
    const auto topoType    = fixture.Type({ { 3, "Groups", groupType }, { 3, "Indices", int32Type }, { 3, "Indices16", int16Type } });
    const auto meshType    = fixture.Type({ { 8, "Name" }, { 2, "PrimaryVertexData", dataType }, { 2, "PrimaryTopology", topoType }, { 3, "BoneBindings", bindingType } });
    const auto rootType    = fixture.Type({ { 4, "Meshes", meshType } });

    for (int value = 0; value < 3 * 15; ++value)
    {
        fixture.Second(static_cast<float>(value));
    }
    const auto indices = fixture.U16(kShorts, 0);
    fixture.U16(kShorts, 1);
    fixture.U16(kShorts, 2);
    std::optional<Slot> extra;
    if (referencedShort)
    {
        extra = fixture.U16(kShorts, 0x1234);
    }

    RigidPiece piece;
    const auto group = fixture.U32(kWords, 0);
    fixture.U32(kWords, 5);
    const auto triCount = fixture.U32(kWords, 1);
    const auto binding  = fixture.Name(kWords, "Dummy_Helmet");
    const auto boxAt    = fixture.F32(kWords, -1.0F);
    for (int value = 0; value < 5; ++value)
    {
        fixture.F32(kWords, 1.0F);
    }
    const auto data        = fixture.Pointer(kWords, vertexType);
    const auto vertexCount = fixture.U32(kWords, 3);
    fixture.PointerToSecond(kWords, 0);
    const auto topology      = fixture.U32(kWords, 1);
    const auto groupsPointer = fixture.Pointer(kWords, group);
    fixture.U32(kWords, 0);
    fixture.Pointer(kWords, std::nullopt);
    const auto indexCount = fixture.U32(kWords, 3);
    fixture.Pointer(kWords, indices);
    const auto mesh = fixture.Name(kWords, "Hat");
    fixture.Pointer(kWords, data);
    fixture.Pointer(kWords, topology);
    fixture.U32(kWords, 1);
    const auto bindingsPointer = fixture.Pointer(kWords, binding);
    const auto meshes          = fixture.Pointer(kBytes, mesh);
    const auto root            = fixture.U32(kWords, meshCount);
    fixture.Pointer(kWords, meshes);
    fixture.Root(rootType, root);
    if (extra)
    {
        fixture.Pointer(kWords, *extra);
    }
    if (bigEndian)
    {
        fixture.MarshalSecond(vertexType, 3);
    }

    piece.file            = fixture.Build();
    piece.vertexCount     = fixture.Offset(vertexCount);
    piece.indexCount      = fixture.Offset(indexCount);
    piece.triCount        = fixture.Offset(triCount);
    piece.boxMinimum      = fixture.Offset(boxAt);
    piece.boneName        = fixture.Offset(binding);
    piece.groupsPointer   = fixture.Offset(groupsPointer);
    piece.bindingsPointer = fixture.Offset(bindingsPointer);
    return piece;
}

// A weighted model, all in section 0: two bones and two meshes. Bow is bound to Grip and String, Body to String, and Bow's data comes before Body's.
struct WeightedModel
{
    std::vector<std::byte> file;
    std::uint32_t          gripBox        = 0;
    std::uint32_t          stringBox      = 0;
    std::uint32_t          bodyBox        = 0;
    std::uint32_t          bowVertices    = 0;
    std::uint32_t          bodyVertices   = 0;
    std::uint32_t          bowVertexCount = 0;
    std::uint32_t          bowGroups      = 0;
    std::uint32_t          bowIndexCount  = 0;
};

inline WeightedModel BuildWeightedModel()
{
    Fixture    f(false);
    const auto boneType     = f.Type({ { 8, "Name" }, { 19, "ParentIndex" }, { 9, "Transform" }, { 10, "InverseWorldTransform", std::nullopt, 16 } });
    const auto skeletonType = f.Type({ { 8, "Name" }, { 3, "Bones", boneType }, { 19, "LODType" } });
    const auto int32Type    = f.Type({ { 19, "Int32" } });
    const auto int16Type    = f.Type({ { 15, "Int16" } });
    const auto vertexType   = f.Type({ { 10, "Position", std::nullopt, 3 }, { 14, "BoneWeights", std::nullopt, 4 }, { 12, "BoneIndices", std::nullopt, 4 }, { 10, "Normal", std::nullopt, 3 }, { 10, "Tangent", std::nullopt, 3 }, { 10, "Binormal", std::nullopt, 3 }, { 10, "TextureCoordinates0", std::nullopt, 3 } });
    const auto dataType     = f.Type({ { 7, "Vertices" } });
    const auto groupType    = f.Type({ { 19, "MaterialIndex" }, { 19, "TriFirst" }, { 19, "TriCount" } });
    const auto topologyType = f.Type({ { 3, "Groups", groupType }, { 3, "Indices", int32Type }, { 3, "Indices16", int16Type } });
    const auto bindingType  = f.Type({ { 8, "BoneName" }, { 10, "OBBMin", std::nullopt, 3 }, { 10, "OBBMax", std::nullopt, 3 }, { 3, "TriangleIndices", int32Type } });
    const auto meshType     = f.Type({ { 8, "Name" }, { 2, "PrimaryVertexData", dataType }, { 2, "PrimaryTopology", topologyType }, { 3, "BoneBindings", bindingType } });
    const auto rootType     = f.Type({ { 8, "FromFileName" }, { 4, "Skeletons", skeletonType }, { 4, "TrackGroups", int32Type }, { 4, "Animations", int32Type }, { 4, "Meshes", meshType } });

    // Inverse world transforms take a row vector on the left: Grip's moves by -10 along X, String's turns X into Y.
    const auto bone = [&](std::string_view name, std::int32_t parent, std::initializer_list<float> inverse)
    {
        const auto at = f.Name(kWords, name);
        f.U32(kWords, static_cast<std::uint32_t>(parent));
        f.U32(kWords, 0);
        for (const float value : { 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F, 1.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 1.0F })
        {
            f.F32(kWords, value);
        }
        for (const float value : inverse)
        {
            f.F32(kWords, value);
        }
        return at;
    };
    const auto bones = bone("Grip", -1, { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -10, 0, 0, 1 });
    bone("String", 0, { 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 });
    const auto binding = [&](std::string_view boneName)
    {
        const auto at = f.Name(kWords, boneName);
        for (int value = 0; value < 6; ++value)
        {
            f.F32(kWords, 7.0F);
        }
        f.U32(kWords, 0);
        f.Pointer(kWords, std::nullopt);
        return at;
    };
    const auto bowBindings  = binding("Grip");
    const auto stringAt     = binding("String");
    const auto bodyBindings = binding("String");
    const auto group        = [&]()
    {
        const auto at = f.U32(kWords, 0);
        f.U32(kWords, 0);
        f.U32(kWords, 1);
        return at;
    };
    const auto bowGroup  = group();
    const auto bodyGroup = group();
    const auto vertex    = [&](float x, float y, float z, std::uint32_t boneIndex)
    {
        const auto at = f.F32(kWords, x);
        f.F32(kWords, y);
        f.F32(kWords, z);
        f.U32(kWords, 255);
        f.U32(kWords, boneIndex);
        for (const float value : { 0.0F, 0.0F, 1.0F, 1.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.5F, 0.5F, 0.0F })
        {
            f.F32(kWords, value);
        }
        return at;
    };
    const auto bowVertices = vertex(0, 0, 0, 0);
    vertex(1, 0, 0, 0);
    vertex(0, 1, 0, 1);
    const auto bodyVertices = vertex(5, 5, 5, 0);
    vertex(6, 5, 5, 0);
    vertex(5, 6, 5, 0);
    f.Marshal(bowVertices, vertexType, 3);
    f.Marshal(bodyVertices, vertexType, 3);
    const auto bowIndices = f.U16(kShorts, 0);
    f.U16(kShorts, 1);
    f.U16(kShorts, 2);
    f.U16(kShorts, 0);
    const auto bodyIndices = f.U16(kShorts, 0);
    f.U16(kShorts, 2);
    f.U16(kShorts, 1);
    f.U16(kShorts, 0);

    const auto data = [&](Slot vertices)
    {
        const auto at = f.Pointer(kWords, vertexType);
        f.U32(kWords, 3);
        f.Pointer(kWords, vertices);
        return at;
    };
    const auto topology = [&](Slot groupAt, Slot indices)
    {
        const auto at = f.U32(kWords, 1);
        f.Pointer(kWords, groupAt);
        f.U32(kWords, 0);
        f.Pointer(kWords, std::nullopt);
        f.U32(kWords, 3);
        f.Pointer(kWords, indices);
        return at;
    };
    const auto bowData      = data(bowVertices);
    const auto bodyData     = data(bodyVertices);
    const auto bowTopology  = topology(bowGroup, bowIndices);
    const auto bodyTopology = topology(bodyGroup, bodyIndices);
    const auto mesh         = [&](std::string_view name, Slot dataAt, Slot topologyAt, Slot bindings, std::uint32_t count)
    {
        const auto at = f.Name(kWords, name);
        f.Pointer(kWords, dataAt);
        f.Pointer(kWords, topologyAt);
        f.U32(kWords, count);
        f.Pointer(kWords, bindings);
        return at;
    };
    const auto bow      = mesh("Bow", bowData, bowTopology, bowBindings, 2);
    const auto body     = mesh("Body", bodyData, bodyTopology, bodyBindings, 1);
    const auto skeleton = f.Name(kWords, "Archer");
    f.U32(kWords, 2);
    f.Pointer(kWords, bones);
    f.U32(kWords, 0);
    const auto skeletons = f.Pointer(kBytes, skeleton);
    const auto meshes    = f.Pointer(kBytes, bow);
    f.Pointer(kBytes, body);
    const auto root = f.Name(kWords, "bow.max");
    f.U32(kWords, 1);
    f.Pointer(kWords, skeletons);
    f.U32(kWords, 0);
    f.Pointer(kWords, std::nullopt);
    f.U32(kWords, 0);
    f.Pointer(kWords, std::nullopt);
    f.U32(kWords, 2);
    f.Pointer(kWords, meshes);
    f.Root(rootType, root);

    return { f.Build(), f.Offset(bowBindings) + 4, f.Offset(stringAt) + 4, f.Offset(bodyBindings) + 4, f.Offset(bowVertices), f.Offset(bodyVertices), f.Offset(bowData) + 4, f.Offset(bowTopology) + 4, f.Offset(bowTopology) + 16 };
}

struct DocumentOptions
{
    bool bigEndian           = false;
    bool rootPositionInWords = false;
    // The root's position as a D3K8uC8u curve, so that the file holds no D3K16uC16u curve.
    bool rootPositionNarrow = false;
    // Every type definition in section 6, which holds only words, as retail files keep them.
    bool typesInSection6 = false;
    // The 16 bit knot and control element of the root's curves declared as two byte members.
    bool splitKnotElement = false;
    // 1 adds a second track group of the same name that only the animation names, and 2 puts it second in the root's list as well. 3 puts a group that shares the first group's tracks second in the root's list.
    std::uint32_t    twinGroup            = 0;
    std::uint32_t    databaseCrc          = 0;
    std::string_view bonesMember          = "Bones";
    std::string_view firstCurveHeader     = "CurveDataHeader_D4nK16uC15u";
    std::int32_t     firstParent          = -1;
    float            firstPosition        = 1.0F;
    std::uint32_t    boneCount            = 4;
    std::int32_t     handParent           = 1;
    bool             nullSkeletonArray    = false;
    bool             nullFirstCurve       = false;
    std::uint32_t    identityDimension    = 9;
    std::uint32_t    keyframeDimension    = 9;
    bool             meshes               = true;
    std::uint32_t    firstMeshIndex       = 0;
    std::uint32_t    meshIndexCount       = 6;
    std::string_view hatBone              = "Head";
    std::uint32_t    secondGroupTriangles = 1;
    std::string_view fourthBone           = "Hand";
    std::uint32_t    vectorTracks         = 0;
    bool             vectorTracksAtEnd    = false;
    std::uint32_t    textTracks           = 0;
    bool             hatFirst             = false;
    std::string_view skinName             = "Skin";
    std::string_view trimName             = "Trim";
    std::string_view skinTexture          = "C:\\art\\Hero\\Hero_DIFF.dds";
    std::string_view trimTexture          = "art/Hero/Trim_DIFF.dds";
    std::uint32_t    selfMaps             = 0;
    std::uint32_t    hubMaps              = 0;
};

// The LOD error of each of the seven transform tracks; the largest is 4.
inline constexpr std::array<float, 7> kTrackLodErrors{ 0.0F, 0.5F, 4.0F, 0.0F, 1.5F, 0.25F, 2.0F };

struct Document
{
    std::vector<std::byte>   file;
    std::vector<std::string> strings;
};

inline Document BuildDocument(const DocumentOptions& options = {})
{
    Fixture fixture(options.bigEndian, options.databaseCrc);
    auto&   f = fixture;
    if (options.typesInSection6)
    {
        f.TypesInSection6();
    }

    const auto real32Type    = f.Type({ { 10, "Real32" } });
    const auto uint16Type    = f.Type({ { 16, "UInt16" } });
    const auto uint8Type     = f.Type({ { 12, "UInt8" } });
    const auto headerType    = f.Type({ { 12, "Format" }, { 12, "Degree" } });
    const auto boneType      = f.Type({ { 8, "Name" }, { 19, "ParentIndex" }, { 9, "Transform" }, { 10, "InverseWorldTransform", std::nullopt, 16 }, { 10, "LODError" }, { 5, "ExtendedData" } });
    const auto skeletonType  = f.Type({ { 8, "Name" }, { 3, options.bonesMember, boneType }, { 19, "LODType" } });
    const auto holderType    = f.Type({ { 5, "CurveData" } });
    const auto trackType     = f.Type({ { 8, "Name" }, { 19, "Flags" }, { 1, "OrientationCurve", holderType }, { 1, "PositionCurve", holderType }, { 1, "ScaleShearCurve", holderType } });
    const auto groupType     = f.Type({ { 8, "Name" }, { 3, "VectorTracks", trackType }, { 3, "TransformTracks", trackType }, { 3, "TextTracks", real32Type }, { 3, "TransformLODErrors", real32Type } });
    const auto animationType = f.Type({ { 8, "Name" }, { 10, "Duration" }, { 10, "TimeStep" }, { 10, "Oversampling" }, { 4, "TrackGroups", groupType } });
    const auto int32Type     = f.Type({ { 19, "Int32" } });
    const auto int16Type     = f.Type({ { 15, "Int16" } });
    const auto weightedType  = f.Type({ { 10, "Position", std::nullopt, 3 }, { 14, "BoneWeights", std::nullopt, 4 }, { 12, "BoneIndices", std::nullopt, 4 }, { 10, "Normal", std::nullopt, 3 }, { 10, "TextureCoordinates0", std::nullopt, 2 } });
    const auto plainType     = f.Type({ { 10, "Position", std::nullopt, 3 } });
    const auto vertexType    = f.Type({ { 7, "Vertices" } });
    const auto triGroupType  = f.Type({ { 19, "MaterialIndex" }, { 19, "TriFirst" }, { 19, "TriCount" } });
    const auto topologyType  = f.Type({ { 3, "Indices", int32Type }, { 3, "Indices16", int16Type }, { 3, "Groups", triGroupType } });
    const auto textureType   = f.Type({ { 8, "FromFileName" }, { 19, "Width" } });
    const auto mappedType    = f.Type({ { 8, "Name" }, { 2, "Texture", textureType } });
    // The map type of a self referencing material names the material type, which follows it: two members of 32 bytes and a terminator of 32.
    const Slot selfMaterial{ kWords, f.End(kWords) + 3 * 32 };
    const auto mapType      = f.Type({ { 8, "Usage" }, { 2, "Map", options.selfMaps != 0 || options.hubMaps != 0 ? selfMaterial : mappedType } });
    const auto materialType = f.Type({ { 8, "Name" }, { 3, "Maps", mapType }, { 2, "Texture", textureType } });
    const auto boundType    = f.Type({ { 2, "Material", materialType } });
    const auto bindingType  = f.Type({ { 8, "BoneName" }, { 10, "OBBMin", std::nullopt, 3 } });
    const auto meshType     = f.Type({ { 8, "Name" }, { 2, "PrimaryVertexData", vertexType }, { 2, "PrimaryTopology", topologyType }, { 3, "BoneBindings", bindingType }, { 3, "MaterialBindings", boundType } });
    const auto rootType     = options.meshes ? f.Type({ { 8, "FromFileName" }, { 4, "Skeletons", skeletonType }, { 4, "TrackGroups", groupType }, { 4, "Animations", animationType }, { 4, "Meshes", meshType } })
                                             : f.Type({ { 8, "FromFileName" }, { 4, "Skeletons", skeletonType }, { 4, "TrackGroups", groupType }, { 4, "Animations", animationType } });

    const auto knotElement16    = options.splitKnotElement ? f.Type({ { 12, "Low" }, { 12, "High" } }) : uint16Type;
    const auto quaternion16Type = f.Type({ { 1, options.firstCurveHeader, headerType }, { 16, "ScaleOffsetTableEntries" }, { 10, "OneOverKnotScale" }, { 3, "KnotsControls", knotElement16 } });
    const auto quaternion8Type  = f.Type({ { 1, "CurveDataHeader_D4nK8uC7u", headerType }, { 16, "ScaleOffsetTableEntries" }, { 10, "OneOverKnotScale" }, { 3, "KnotsControls", uint8Type } });
    const auto vectorMembers    = [&](std::string_view header, Slot valueType)
    {
        return f.Type({ { 1, header, headerType }, { 16, "OneOverKnotScaleTrunc" }, { 10, "ControlScales", std::nullopt, 3 }, { 10, "ControlOffsets", std::nullopt, 3 }, { 3, "KnotsControls", valueType } });
    };
    const auto vector16Type      = vectorMembers("CurveDataHeader_D3K16uC16u", knotElement16);
    const auto vector8Type       = vectorMembers("CurveDataHeader_D3K8uC8u", uint8Type);
    const auto shared8Type       = vectorMembers("CurveDataHeader_D3I1K8uC8u", uint8Type);
    const auto constant4Type     = f.Type({ { 1, "CurveDataHeader_D4Constant32f", headerType }, { 15, "Padding" }, { 10, "Controls", std::nullopt, 4 } });
    const auto constant3Type     = f.Type({ { 1, "CurveDataHeader_D3Constant32f", headerType }, { 15, "Padding" }, { 10, "Controls", std::nullopt, 3 } });
    const auto identityType      = f.Type({ { 1, "CurveDataHeader_DaIdentity", headerType }, { 15, "Dimension" } });
    const auto constantArrayType = f.Type({ { 1, "CurveDataHeader_DaConstant32f", headerType }, { 15, "Padding" }, { 3, "Controls", real32Type } });
    const auto keyedArrayType    = f.Type({ { 1, "CurveDataHeader_DaK32fC32f", headerType }, { 15, "Padding" }, { 3, "Knots", real32Type }, { 3, "Controls", real32Type } });
    const auto keyframeType      = f.Type({ { 1, "CurveDataHeader_DaKeyframes32f", headerType }, { 15, "Dimension" }, { 3, "Controls", real32Type } });
    const auto byteArrayType     = f.Type({ { 1, "CurveDataHeader_DaK8uC8u", headerType }, { 16, "OneOverKnotScaleTrunc" }, { 3, "ControlScaleOffsets", real32Type }, { 3, "KnotsControls", uint8Type } });
    const auto wideArrayType     = f.Type({ { 1, "CurveDataHeader_DaK16uC16u", headerType }, { 16, "OneOverKnotScaleTrunc" }, { 3, "ControlScaleOffsets", real32Type }, { 3, "KnotsControls", uint16Type } });
    const auto diagonalMembers   = [&](std::string_view header, Slot valueType)
    {
        return f.Type({ { 1, header, headerType }, { 16, "OneOverKnotScaleTrunc" }, { 10, "ControlScale" }, { 10, "ControlOffset" }, { 3, "KnotsControls", valueType } });
    };
    const auto diagonal16Type = diagonalMembers("CurveDataHeader_D9I1K16uC16u", uint16Type);
    const auto diagonal8Type  = diagonalMembers("CurveDataHeader_D9I1K8uC8u", uint8Type);
    const auto diagonal3Type  = vectorMembers("CurveDataHeader_D9I3K8uC8u", uint8Type);

    using Curve       = std::pair<Slot, Slot>;
    const auto header = [&](Slot type, std::uint32_t format, std::uint32_t degree)
    {
        const auto object = f.U8(kBytes, format);
        f.U8(kBytes, degree);
        f.Marshal(object, type);
        return object;
    };
    const auto shorts = [&](std::initializer_list<std::uint32_t> values)
    {
        const Slot first{ kShorts, f.U16(kShorts, 0).offset + 2 };
        for (const auto value : values)
        {
            f.U16(kShorts, value);
        }
        return first;
    };
    const auto bytes = [&](std::initializer_list<std::uint32_t> values)
    {
        const Slot first{ kBytes, f.U8(kBytes, 0).offset + 1 };
        for (const auto value : values)
        {
            f.U8(kBytes, value);
        }
        return first;
    };
    const auto floats = [&](std::initializer_list<float> values)
    {
        const Slot first{ kWords, f.U32(kWords, 0).offset + 4 };
        for (const auto value : values)
        {
            f.F32(kWords, value);
        }
        return first;
    };
    const auto array = [&](std::uint32_t count, Slot first)
    {
        f.U32(kBytes, count);
        f.Pointer(kBytes, first);
    };
    const auto quaternions = [&](Slot type, std::uint32_t format, std::uint32_t entries, float oneOverKnotScale, std::uint32_t count, Slot values) -> Curve
    {
        const auto object = header(type, format, 2);
        f.U16(kBytes, entries);
        f.F32(kBytes, oneOverKnotScale);
        array(count, values);
        return { type, object };
    };
    const auto vectors = [&](Slot type, std::uint32_t format, std::uint32_t truncated, std::array<float, 3> scales, std::array<float, 3> offsets, std::uint32_t count, Slot values) -> Curve
    {
        const auto object = header(type, format, 1);
        f.U16(kBytes, truncated);
        for (const float value : scales)
        {
            f.F32(kBytes, value);
        }
        for (const float value : offsets)
        {
            f.F32(kBytes, value);
        }
        array(count, values);
        return { type, object };
    };
    const auto constant = [&](Slot type, std::uint32_t format, std::initializer_list<float> values) -> Curve
    {
        const auto object = header(type, format, 0);
        f.U16(kBytes, 0);
        for (const float value : values)
        {
            f.F32(kBytes, value);
        }
        return { type, object };
    };
    const auto identity = [&](std::uint32_t dimension) -> Curve
    {
        const auto object = header(identityType, 1, 0);
        f.U16(kBytes, dimension);
        return { identityType, object };
    };

    // The same curve with every member a 32 bit word, which a big-endian file stores in the first run with no marshalling.
    const auto wordVectors = [&](Slot type, std::uint32_t format, std::uint32_t truncated, std::array<float, 3> scales, std::array<float, 3> offsets, std::uint32_t count, Slot values) -> Curve
    {
        const auto object = f.U32(kWords, format | (1U << 8U) | (truncated << 16U));
        for (const float value : scales)
        {
            f.F32(kWords, value);
        }
        for (const float value : offsets)
        {
            f.F32(kWords, value);
        }
        f.U32(kWords, count);
        f.Pointer(kWords, values);
        return { type, object };
    };

    const auto rootOrientation  = quaternions(quaternion16Type, 8, 0x3210, 2.0F, 8, shorts({ 0, 6, 16384, 0x8000 | 16384, 0x8000 | 16384, 0x8000 | 8192, 24575, 16384 }));
    const auto rootPosition     = options.rootPositionNarrow    ? vectors(vector8Type, 11, 0x4080, { 1.0F, 1.0F, 1.0F }, { 0.0F, 0.0F, 0.0F }, 12, bytes({ 0, 2, 6, 1, 2, 3, 4, 5, 6, 7, 8, 9 }))
                                  : options.rootPositionInWords ? wordVectors(vector16Type, 11, 0x4000, { 0.5F, 0.25F, 1.0F }, { 1.0F, 2.0F, 3.0F }, 8, shorts({ 0, 4, 2, 4, 6, 8, 8, 8 }))
                                                                : vectors(vector16Type, 11, 0x4000, { 0.5F, 0.25F, 1.0F }, { 1.0F, 2.0F, 3.0F }, 8, shorts({ 0, 4, 2, 4, 6, 8, 8, 8 }));
    const auto rootScale        = identity(options.identityDimension);
    const auto spineOrientation = quaternions(quaternion8Type, 10, 0, 4.0F, 8, bytes({ 0, 4, 64, 0xC0, 0xC0, 0xA0, 96, 64 }));
    const auto spinePosition    = vectors(vector8Type, 12, 0x4080, { 1.0F, 1.0F, 1.0F }, { 0.0F, 0.0F, 0.0F }, 12, bytes({ 0, 2, 6, 1, 2, 3, 4, 5, 6, 7, 8, 9 }));
    const auto spineScaleValues = floats({ 2.0F, 0.0F, 0.0F, 0.0F, 2.0F, 0.0F, 0.0F, 0.0F, 2.0F });
    const auto spineScaleObject = header(constantArrayType, 2, 0);
    f.U16(kBytes, 0);
    array(9, spineScaleValues);
    const auto headOrientation = constant(constant4Type, 4, { 0.0F, 1.0F, 0.0F, 0.0F });
    const auto headPosition    = vectors(shared8Type, 16, 0x4080, { 1.0F, 2.0F, 3.0F }, { 10.0F, 20.0F, 30.0F }, 4, bytes({ 0, 8, 1, 3 }));
    const auto headScaleKnots  = floats({ 0.0F, 1.0F });
    const auto headScaleValues = floats({ 1.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 1.0F, 3.0F, 0.0F, 0.0F, 0.0F, 3.0F, 0.0F, 0.0F, 0.0F, 3.0F });
    const auto headScaleObject = header(keyedArrayType, 0, 1);
    f.U16(kBytes, 0);
    array(2, headScaleKnots);
    array(18, headScaleValues);
    const auto handRanges      = floats({ 0.5F, 0.25F, 1.0F, 2.0F, -1.0F, 0.0F, 1.0F, 2.0F });
    const auto handRows        = bytes({ 0, 4, 2, 4, 0, 1, 4, 8, 3, 0 });
    const auto handOrientation = Curve{ byteArrayType, header(byteArrayType, 7, 1) };
    f.U16(kBytes, 0x4080);
    array(8, handRanges);
    array(10, handRows);
    const auto handPosition  = constant(constant3Type, 3, { 7.0F, 8.0F, 9.0F });
    const auto handKeyframes = floats({ 1.0F, 2.0F, 3.0F, 4.0F, 5.0F, 6.0F, 7.0F, 8.0F, 9.0F, 11.0F, 12.0F, 13.0F, 14.0F, 15.0F, 16.0F, 17.0F, 18.0F, 19.0F });
    const auto handScale     = Curve{ keyframeType, header(keyframeType, 0, 0) };
    f.U16(kBytes, options.keyframeDimension);
    array(18, handKeyframes);

    const auto jawRows        = shorts({ 0, 4, 2, 4, 0, 1, 4, 8, 3, 0 });
    const auto jawOrientation = Curve{ wideArrayType, header(wideArrayType, 6, 1) };
    f.U16(kBytes, 0x4000);
    array(8, handRanges);
    array(10, jawRows);
    const auto diagonal = [&](Slot type, std::uint32_t format, std::uint32_t truncated, float scale, float offset, Slot values) -> Curve
    {
        const auto object = header(type, format, 1);
        f.U16(kBytes, truncated);
        f.F32(kBytes, scale);
        f.F32(kBytes, offset);
        array(4, values);
        return { type, object };
    };
    const auto jawScale   = diagonal(diagonal16Type, 12, 0x4000, 0.5F, 1.0F, shorts({ 0, 6, 2, 4 }));
    const auto browScale  = diagonal(diagonal8Type, 14, 0x4080, 0.25F, 0.0F, bytes({ 0, 8, 4, 8 }));
    const auto cheekScale = vectors(diagonal3Type, 15, 0x4080, { 1.0F, 2.0F, 3.0F }, { 0.0F, 0.0F, 1.0F }, 8, bytes({ 0, 4, 1, 1, 1, 2, 2, 2 }));
    const auto noRotation = identity(4);

    const std::array<std::string_view, 7>     names{ "Root", "Spine", "Head", "Hand", "Jaw", "Brow", "Cheek" };
    const std::array<std::array<Curve, 3>, 7> curves{ {
        { rootOrientation, rootPosition, rootScale },
        { spineOrientation, spinePosition, Curve{ constantArrayType, spineScaleObject } },
        { headOrientation, headPosition, Curve{ keyedArrayType, headScaleObject } },
        { handOrientation, handPosition, handScale },
        { jawOrientation, handPosition, jawScale },
        { noRotation, handPosition, browScale },
        { noRotation, handPosition, cheekScale },
    } };

    const std::array<std::int32_t, 4> parents{ options.firstParent, 0, 1, options.handParent };
    const Slot                        firstBone{ kWords, f.U32(kWords, 0).offset + 4 };
    for (std::uint32_t index = 0; index < 4; ++index)
    {
        f.Name(kWords, index == 3 ? options.fourthBone : names[index]);
        f.U32(kWords, static_cast<std::uint32_t>(parents[index]));
        f.U32(kWords, index);
        f.F32(kWords, index == 0 ? options.firstPosition : static_cast<float>(index + 1));
        f.F32(kWords, 0.5F);
        f.F32(kWords, -2.0F);
        for (const float value : { 0.0F, 0.0F, 0.0F, 1.0F, 1.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 1.0F })
        {
            f.F32(kWords, value);
        }
        for (std::uint32_t cell = 0; cell < 16; ++cell)
        {
            f.F32(kWords, cell == 12 ? -static_cast<float>(index + 1) : (cell % 5 == 0 ? 1.0F : 0.0F));
        }
        f.F32(kWords, 0.0F);
        f.Pointer(kWords, std::nullopt);
        f.Pointer(kWords, std::nullopt);
    }
    const auto skeleton = f.Name(kWords, "Hero");
    f.U32(kWords, options.boneCount);
    f.Pointer(kWords, firstBone);
    f.U32(kWords, 2);

    const Slot firstTrack{ kWords, f.U32(kWords, 0).offset + 4 };
    for (std::uint32_t index = 0; index < 7; ++index)
    {
        f.Name(kWords, names[index]);
        f.U32(kWords, index + 5);
        for (std::size_t curve = 0; curve < 3; ++curve)
        {
            const bool missing = options.nullFirstCurve && index == 0 && curve == 0;
            f.Pointer(kWords, missing ? std::nullopt : std::optional(curves[index][curve].first));
            f.Pointer(kWords, missing ? std::nullopt : std::optional(curves[index][curve].second));
        }
    }
    const Slot firstError{ kWords, f.U32(kWords, 0).offset + 4 };
    for (const float error : kTrackLodErrors)
    {
        f.F32(kWords, error);
    }
    const auto group = f.Name(kWords, "HeroTracks");
    f.U32(kWords, options.vectorTracks);
    f.Pointer(kWords, options.vectorTracksAtEnd ? std::optional<Slot>(Slot{ kLastByte, 0 }) : std::nullopt);
    f.U32(kWords, 7);
    f.Pointer(kWords, firstTrack);
    f.U32(kWords, options.textTracks);
    f.Pointer(kWords, std::nullopt);
    f.U32(kWords, static_cast<std::uint32_t>(kTrackLodErrors.size()));
    f.Pointer(kWords, firstError);

    std::optional<Slot> twin;
    if (options.twinGroup != 0)
    {
        twin = f.Name(kWords, "HeroTracks");
        f.U32(kWords, 0);
        f.Pointer(kWords, std::nullopt);
        f.U32(kWords, options.twinGroup == 3 ? 7 : 0);
        f.Pointer(kWords, options.twinGroup == 3 ? std::optional(firstTrack) : std::nullopt);
        f.U32(kWords, 0);
        f.Pointer(kWords, std::nullopt);
        f.U32(kWords, 0);
        f.Pointer(kWords, std::nullopt);
    }
    const auto groupList = f.Pointer(kWords, group);
    if (options.twinGroup >= 2)
    {
        f.Pointer(kWords, *twin);
    }
    const auto animationGroups = twin && options.twinGroup < 3 ? f.Pointer(kWords, *twin) : groupList;
    const auto animation       = f.Name(kWords, "Wave");
    f.F32(kWords, 2.5F);
    f.F32(kWords, 0.125F);
    f.F32(kWords, 1.0F);
    f.U32(kWords, 1);
    f.Pointer(kWords, animationGroups);

    struct Weighted
    {
        std::array<float, 3> position;
        std::uint32_t        weights;
        std::uint32_t        bones;
    };

    const Slot firstBodyVertex{ kWords, f.U32(kWords, 0).offset + 4 };
    for (const auto& vertex : { Weighted{ { 0.0F, 0.0F, 0.0F }, 255, 0 }, Weighted{ { 1.0F, 0.0F, 0.0F }, 128 | (127U << 8), 1U << 8 }, Weighted{ { 0.0F, 1.0F, 0.0F }, 255, 1 }, Weighted{ { 0.0F, 0.0F, 1.0F }, 255, 1 } })
    {
        for (const float value : vertex.position)
        {
            f.F32(kWords, value);
        }
        f.U32(kWords, vertex.weights);
        f.U32(kWords, vertex.bones);
        for (const float value : { 0.0F, 0.0F, 1.0F, vertex.position[0] * 0.5F, vertex.position[1] * 0.5F })
        {
            f.F32(kWords, value);
        }
    }
    const auto bodyIndices = shorts({ options.firstMeshIndex, 1, 2, 0, 2, 3 });
    const Slot firstHatVertex{ kWords, f.U32(kWords, 0).offset + 4 };
    for (const float value : { 0.0F, 0.0F, 0.0F, 2.0F, 0.0F, 0.0F, 0.0F, 2.0F, 0.0F })
    {
        f.F32(kWords, value);
    }
    const Slot hatIndices{ kWords, f.U32(kWords, 0).offset + 4 };
    for (const std::uint32_t value : { 0U, 1U, 2U })
    {
        f.U32(kWords, value);
    }
    const auto mesh = [&](std::string_view name, Slot type, std::uint32_t vertexCount, Slot firstVertex, std::optional<Slot> wide, std::optional<Slot> narrow, std::uint32_t indexCount, std::initializer_list<std::string_view> bones, std::uint32_t groupCount, std::optional<Slot> firstGroup, std::uint32_t materialCount, std::optional<Slot> firstMaterial)
    {
        const auto vertexData = f.Pointer(kWords, type);
        f.U32(kWords, vertexCount);
        f.Pointer(kWords, firstVertex);
        const auto topology = f.U32(kWords, wide ? indexCount : 0);
        f.Pointer(kWords, wide);
        f.U32(kWords, narrow ? indexCount : 0);
        f.Pointer(kWords, narrow);
        f.U32(kWords, groupCount);
        f.Pointer(kWords, firstGroup);
        const Slot firstBinding{ kWords, f.U32(kWords, 0).offset + 4 };
        for (const auto bone : bones)
        {
            f.Name(kWords, bone);
            for (std::uint32_t axis = 0; axis < 3; ++axis)
            {
                f.F32(kWords, 0.0F);
            }
        }
        const auto object = f.Name(kWords, name);
        f.Pointer(kWords, vertexData);
        f.Pointer(kWords, topology);
        f.U32(kWords, static_cast<std::uint32_t>(bones.size()));
        f.Pointer(kWords, firstBinding);
        f.U32(kWords, materialCount);
        f.Pointer(kWords, firstMaterial);
        return object;
    };
    const auto skinTexture = f.Name(kWords, options.skinTexture);
    f.U32(kWords, 64);
    const auto trimTexture = f.Name(kWords, options.trimTexture);
    f.U32(kWords, 32);
    const auto bare = f.Name(kWords, "Bare");
    f.Pointer(kWords, std::nullopt);
    const auto mapped = f.Name(kWords, "TrimMap");
    f.Pointer(kWords, trimTexture);
    Slot skin;
    Slot trim;
    if (options.hubMaps != 0)
    {
        const auto leaf = f.Name(kWords, "Leaf");
        f.U32(kWords, 0);
        f.Pointer(kWords, std::nullopt);
        f.Pointer(kWords, std::nullopt);
        const auto firstHubMap = f.Name(kWords, "Use");
        f.Pointer(kWords, leaf);
        for (std::uint32_t extra = 1; extra < options.hubMaps; ++extra)
        {
            f.Name(kWords, "Use");
            f.Pointer(kWords, leaf);
        }
        const auto hub = f.Name(kWords, "Hub");
        f.U32(kWords, options.hubMaps);
        f.Pointer(kWords, firstHubMap);
        f.Pointer(kWords, std::nullopt);
        const auto skinMap = f.Name(kWords, "Use");
        f.Pointer(kWords, hub);
        const auto trimMap = f.Name(kWords, "Use");
        f.Pointer(kWords, hub);
        skin = f.Name(kWords, options.skinName);
        f.U32(kWords, 1);
        f.Pointer(kWords, skinMap);
        f.Pointer(kWords, std::nullopt);
        trim = f.Name(kWords, options.trimName);
        f.U32(kWords, 1);
        f.Pointer(kWords, trimMap);
        f.Pointer(kWords, std::nullopt);
    }
    else
    {
        const Slot trimAt{ kWords, f.End(kWords) + options.selfMaps * 8 + 16 };
        const auto firstMap = f.Name(kWords, options.selfMaps != 0 ? "Self" : "Bump");
        f.Pointer(kWords, options.selfMaps != 0 ? trimAt : bare);
        for (std::uint32_t extra = 1; extra < std::max(options.selfMaps, 2U); ++extra)
        {
            f.Name(kWords, options.selfMaps != 0 ? "Self" : "Diffuse");
            f.Pointer(kWords, options.selfMaps != 0 ? trimAt : mapped);
        }
        skin = f.Name(kWords, options.skinName);
        f.U32(kWords, 0);
        f.Pointer(kWords, std::nullopt);
        f.Pointer(kWords, skinTexture);
        trim = f.Name(kWords, options.trimName);
        f.U32(kWords, options.selfMaps != 0 ? options.selfMaps : 2);
        f.Pointer(kWords, firstMap);
        f.Pointer(kWords, std::nullopt);
    }
    const auto firstMaterial = f.Pointer(kWords, skin);
    f.Pointer(kWords, trim);
    const Slot firstGroup{ kWords, f.U32(kWords, 0).offset + 4 };
    for (const std::uint32_t value : { 0U, 0U, 1U, 1U, 1U, options.secondGroupTriangles })
    {
        f.U32(kWords, value);
    }
    const auto body     = mesh("Body", weightedType, 4, firstBodyVertex, std::nullopt, bodyIndices, options.meshIndexCount, { "Root", "Spine" }, 2, firstGroup, 2, firstMaterial);
    const auto hat      = mesh("Hat", plainType, 3, firstHatVertex, hatIndices, std::nullopt, 3, { options.hatBone }, 0, std::nullopt, 0, std::nullopt);
    const auto meshList = f.Pointer(kWords, options.hatFirst ? hat : body);
    f.Pointer(kWords, options.hatFirst ? body : hat);

    const auto skeletonList  = f.Pointer(kWords, skeleton);
    const auto animationList = f.Pointer(kWords, animation);
    const auto root          = f.Name(kWords, "hero.max");
    f.U32(kWords, 1);
    f.Pointer(kWords, options.nullSkeletonArray ? std::nullopt : std::optional(skeletonList));
    f.U32(kWords, options.twinGroup >= 2 ? 2 : 1);
    f.Pointer(kWords, groupList);
    f.U32(kWords, 1);
    f.Pointer(kWords, animationList);
    if (options.meshes)
    {
        f.U32(kWords, 2);
        f.Pointer(kWords, meshList);
    }
    f.Root(rootType, root);
    return { f.Build(), f.strings };
}

} // namespace synthetic_gr2
