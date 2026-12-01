#include "oodle1.h"

// Ported from blendergranny io_scene_gr2/gr2/decompress/oodle1.py, commit
// aec91bbd8e244d82277d1f5435dc20feff3086f9, under licenses/blendergranny-LICENSE.txt.

#include "oodle1_model.h"

#include <algorithm>
#include <array>
#include <optional>

namespace rerevved::tools
{
namespace
{

using oodle1::kAdjustedSums;
using oodle1::kNormBits;
using oodle1::kNormCount;
using oodle1::Model;

constexpr std::uint32_t                kMaximumLengths = 64;
constexpr std::uint32_t                kLowBits        = 2;
constexpr std::uint32_t                kMiddleBits     = 8;
constexpr std::array<std::uint32_t, 4> kLongLengths{ 128, 192, 256, 512 };

class ArithmeticReader
{
public:
    explicit ArithmeticReader(std::span<const std::byte> data)
    : data(data)
    {
        const auto first = byteAt(0);
        position         = 1;
        low              = first >> 1U;
        carry            = first & 1U;
    }

    [[nodiscard]] bool Failed() const
    {
        return failed;
    }

    std::uint32_t GetBits(std::uint32_t bits, std::uint32_t scale)
    {
        renormalize();
        underflow        = range >> bits;
        const auto value = underflow != 0 ? low / underflow : 0;
        return value >= scale ? scale - 1 : value;
    }

    std::uint32_t GetBitsValue(std::uint32_t bits, std::uint32_t scale)
    {
        renormalize();
        return take(range >> bits, scale);
    }

    std::uint32_t GetValue(std::uint32_t scale)
    {
        if (scale == 0)
        {
            failed = true;
            return 0;
        }
        renormalize();
        return take(range / scale, scale);
    }

    void Remove(std::int64_t start, std::int64_t count, std::int64_t scale)
    {
        const auto offset = underflow * static_cast<std::uint32_t>(start);
        low -= offset;
        range = start + count < scale ? underflow * static_cast<std::uint32_t>(count) : range - offset;
    }

private:
    std::uint32_t byteAt(std::size_t index)
    {
        if (index >= data.size())
        {
            failed = true;
            return 0;
        }
        return std::to_integer<std::uint32_t>(data[index]);
    }

    void renormalize()
    {
        // A zero range never grows, so a damaged stream would spin here.
        if (range == 0)
        {
            failed = true;
            range  = 1U << 31U;
        }
        while (range <= 0x800000)
        {
            const auto next = byteAt(position++);
            low             = ((low + low + carry) << 7U) | (next >> 1U);
            carry           = next & 1U;
            range <<= 8U;
        }
    }

    std::uint32_t take(std::uint32_t divisor, std::uint32_t scale)
    {
        auto value = divisor != 0 ? low / divisor : 0;
        if (value >= scale)
        {
            value = scale - 1;
        }
        const auto offset = divisor * value;
        low -= offset;
        range = value + 1 < scale ? divisor : range - offset;
        return value;
    }

    std::span<const std::byte> data;
    std::size_t                position  = 0;
    std::uint32_t              low       = 0;
    std::uint32_t              range     = 1U << 7U;
    std::uint32_t              underflow = 0;
    std::uint32_t              carry     = 0;
    bool                       failed    = false;
};

std::optional<std::uint32_t> decodeSymbol(Model& model, ArithmeticReader& reader, std::uint32_t escapeScale)
{
    model.Prepare();
    const auto offset = static_cast<std::int64_t>(reader.GetBits(kNormBits, kNormCount)) + kAdjustedSums;
    const auto index  = model.Find(offset);
    reader.Remove(model.Summed(index) - kAdjustedSums, model.Summed(index + 1) - model.Summed(index), kNormCount);
    if (!model.NoteCoded(index))
    {
        return std::nullopt;
    }
    std::int64_t value = 0;
    if (index != 0)
    {
        value = model.Value(index);
    }
    else if (model.SinglesLength() == model.SummedLength() || reader.GetBitsValue(1, 2) == 0)
    {
        const auto fresh = model.NewIndex();
        value            = reader.GetValue(escapeScale);
        model.SetValue(fresh, value);
    }
    else
    {
        const auto recent = reader.GetValue(static_cast<std::uint32_t>(model.SinglesLength() - model.SummedLength())) + model.SummedLength() + 1;
        model.NoteRepeat(recent);
        value = model.Value(recent);
    }
    if (reader.Failed() || value < 0)
    {
        return std::nullopt;
    }
    return static_cast<std::uint32_t>(value);
}

struct BlockModels
{
    BlockModels(std::uint32_t maximumOffsetAndByte, std::uint32_t uniqueOffsetAndByte, std::uint32_t uniqueLengths)
    : maximumByte(maximumOffsetAndByte & 0x1FFU)
    , maximumOffset(maximumOffsetAndByte >> 9U)
    , lowCount(std::min<std::uint32_t>(maximumOffset + 1, 1U << kLowBits))
    , middleCount(std::min<std::uint32_t>((maximumOffset >> kLowBits) + 1, 1U << kMiddleBits))
    , highCount((maximumOffset >> (kLowBits + kMiddleBits)) + 1)
    , offsetLow(static_cast<std::int64_t>(lowCount) - 1, lowCount)
    , offsetHigh(static_cast<std::int64_t>(highCount) - 1, ((uniqueOffsetAndByte >> 9U) >> (kLowBits + kMiddleBits)) + 1)
    , offsetMiddle(highCount)
    {
        const auto uniqueByte = uniqueOffsetAndByte & 0x1FFU;
        for (int index = 0; index < 4; ++index)
        {
            bytes.emplace_back(static_cast<std::int64_t>(maximumByte) - 1, uniqueByte);
        }
        std::uint32_t unique = 0;
        for (std::uint32_t group = 0; group < 4; ++group)
        {
            unique = (uniqueLengths >> ((3 - group) * 8)) & 0xFFU;
            for (std::uint32_t index = 0; index < kMaximumLengths / 4; ++index)
            {
                lengths.emplace_back(kMaximumLengths, unique);
            }
        }
        lengths.emplace_back(kMaximumLengths, unique);
    }

    std::uint32_t                     maximumByte;
    std::uint32_t                     maximumOffset;
    std::uint32_t                     lowCount;
    std::uint32_t                     middleCount;
    std::uint32_t                     highCount;
    std::vector<Model>                bytes;
    std::vector<Model>                lengths;
    Model                             offsetLow;
    Model                             offsetHigh;
    std::vector<std::optional<Model>> offsetMiddle;
};

bool decodeBlock(BlockModels& models, ArithmeticReader& reader, std::vector<std::byte>& output, std::size_t& position, std::size_t stop)
{
    std::uint32_t lastLength = 0;
    std::uint64_t decoded    = 0;
    while (position < stop)
    {
        const auto lengthSymbol = decodeSymbol(models.lengths[std::min(lastLength, kMaximumLengths)], reader, kMaximumLengths + 1);
        if (!lengthSymbol || *lengthSymbol > kMaximumLengths)
        {
            return false;
        }
        lastLength = *lengthSymbol;
        if (lastLength == 0)
        {
            const auto symbol = decodeSymbol(models.bytes[position & 3U], reader, models.maximumByte);
            if (!symbol)
            {
                return false;
            }
            output[position++] = static_cast<std::byte>(*symbol & 0xFFU);
            ++decoded;
            continue;
        }

        const auto maximumOffset = static_cast<std::uint32_t>(std::min<std::uint64_t>(models.maximumOffset, decoded));
        const auto length        = lastLength >= kMaximumLengths - 3 ? kLongLengths[lastLength - (kMaximumLengths - 3)] : lastLength + 1;
        const auto low           = decodeSymbol(models.offsetLow, reader, models.lowCount);
        const auto high          = decodeSymbol(models.offsetHigh, reader, (maximumOffset >> (kLowBits + kMiddleBits)) + 1);
        if (!low || !high || *high >= models.offsetMiddle.size())
        {
            return false;
        }
        auto& middleModel = models.offsetMiddle[*high];
        if (!middleModel)
        {
            middleModel.emplace(static_cast<std::int64_t>(models.middleCount) - 1, models.middleCount);
        }
        const auto middleScale = maximumOffset >= ((1U << kMiddleBits) << kLowBits) ? 1U << kMiddleBits : (maximumOffset >> kLowBits) + 1;
        const auto middle      = decodeSymbol(*middleModel, reader, middleScale);
        if (!middle)
        {
            return false;
        }
        const auto distance = static_cast<std::uint64_t>(*low) + 1 + (static_cast<std::uint64_t>(*middle) << kLowBits) + (static_cast<std::uint64_t>(*high) << (kLowBits + kMiddleBits));
        // A copy may run past the block end into the next one. Bytes before the output start stay zero.
        for (std::uint32_t index = 0; index < length; ++index, ++position)
        {
            if (position < output.size() && position >= distance)
            {
                output[position] = output[position - distance];
            }
        }
        decoded += length;
    }
    return true;
}

std::uint32_t headerWord(std::span<const std::byte> compressed, std::size_t index, bool bigEndian)
{
    std::uint32_t value = 0;
    for (std::size_t byte = 0; byte < 4; ++byte)
    {
        const auto shift = (bigEndian ? 3 - byte : byte) * 8;
        value |= std::to_integer<std::uint32_t>(compressed[index * 4 + byte]) << shift;
    }
    return value;
}

} // namespace

std::string_view Oodle1ErrorMessage(Oodle1Error error)
{
    switch (error)
    {
        case Oodle1Error::Truncated:
            return "The Oodle1 stream is shorter than its header.";
        case Oodle1Error::InvalidLayout:
            return "The Oodle1 section layout is out of order.";
        case Oodle1Error::Corrupt:
            return "The Oodle1 stream is damaged.";
    }
    return "Unknown Oodle1 error.";
}

std::expected<std::vector<std::byte>, Oodle1Error> DecodeOodle1(std::span<const std::byte> compressed, const Oodle1Layout& layout)
{
    if (layout.first16Bit > layout.first8Bit || layout.first8Bit > layout.expandedSize)
    {
        return std::unexpected(Oodle1Error::InvalidLayout);
    }
    std::vector<std::byte> output(layout.expandedSize);
    if (output.empty())
    {
        return output;
    }
    if (compressed.size() <= kOodle1HeaderBytes)
    {
        return std::unexpected(Oodle1Error::Truncated);
    }

    ArithmeticReader                   reader(compressed.subspan(kOodle1HeaderBytes));
    std::size_t                        position = 0;
    const std::array<std::uint32_t, 3> stops{ layout.first16Bit, layout.first8Bit, layout.expandedSize };
    for (std::size_t block = 0; block < stops.size(); ++block)
    {
        if (position >= stops[block])
        {
            continue;
        }
        BlockModels models(headerWord(compressed, block * 3, layout.bigEndianHeader),
                           headerWord(compressed, block * 3 + 1, layout.bigEndianHeader),
                           headerWord(compressed, block * 3 + 2, layout.bigEndianHeader));
        if (!decodeBlock(models, reader, output, position, stops[block]))
        {
            return std::unexpected(Oodle1Error::Corrupt);
        }
    }
    return output;
}

} // namespace rerevved::tools
