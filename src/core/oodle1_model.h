#pragma once

// Ported from blendergranny io_scene_gr2/gr2/decompress/oodle1.py, commit
// aec91bbd8e244d82277d1f5435dc20feff3086f9, under licenses/blendergranny-LICENSE.txt.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace rerevved::tools::oodle1
{

inline constexpr std::int64_t kNormBits     = 14;
inline constexpr std::int64_t kNormCount    = 1 << kNormBits;
inline constexpr std::int64_t kAdjustedSums = kNormCount << 1;

// Adaptive symbol frequencies. Slot 0 is the escape that introduces a symbol the table does not hold yet.
class Model
{
public:
    Model(std::int64_t maxValue, std::int64_t uniqueCount)
    : uniqueCount(uniqueCount)
    {
        const auto size = static_cast<std::size_t>(std::max<std::int64_t>({ maxValue, uniqueCount, 0 }) + 16);
        values.assign(size + 32, 0);
        singleCounts.assign(size + 16, 0);
        summedCounts.assign(size + 32, kNormCount + kAdjustedSums);
        rescaleTotal  = std::min<std::int64_t>(std::max<std::int64_t>(maxValue * 32, 256), 15160);
        updateMaximum = maxValue * 2;
        if (updateMaximum < 128)
        {
            updateMaximum = 128;
        }
        else
        {
            updateMaximum = std::min(updateMaximum, (rescaleTotal >> 1) - 32);
        }
        updateMaximum   = std::max<std::int64_t>(updateMaximum, 0);
        singleCounts[0] = 4;
        summedCounts[0] = kAdjustedSums;
    }

    void Prepare()
    {
        if (singlesTotal < updateTotal)
        {
            return;
        }
        if (updateTotal >= rescaleTotal)
        {
            rescale();
        }
        updateCounts();
    }

    [[nodiscard]] std::size_t Find(std::int64_t offset) const
    {
        std::size_t low  = 0;
        std::size_t high = summedLength + 1;
        while (low < high)
        {
            const auto middle = (low + high + 1) >> 1U;
            if (summedCounts[middle] > offset)
            {
                high = middle - 1;
            }
            else
            {
                low = middle;
            }
        }
        return low;
    }

    [[nodiscard]] std::int64_t Summed(std::size_t index) const
    {
        return index < summedCounts.size() ? summedCounts[index] : kNormCount + kAdjustedSums;
    }

    [[nodiscard]] std::int64_t Value(std::size_t index) const
    {
        return index < values.size() ? values[index] : 0;
    }

    [[nodiscard]] std::size_t SummedLength() const
    {
        return summedLength;
    }

    [[nodiscard]] std::size_t SinglesLength() const
    {
        return singlesLength;
    }

    [[nodiscard]] bool NoteCoded(std::size_t index)
    {
        if (index >= singleCounts.size())
        {
            return false;
        }
        ++singleCounts[index];
        ++singlesTotal;
        return true;
    }

    void NoteRepeat(std::size_t index)
    {
        if (index < singleCounts.size())
        {
            singleCounts[index] += 2;
            singlesTotal += 2;
        }
    }

    [[nodiscard]] std::size_t NewIndex()
    {
        if (singlesLength >= singleCounts.size() - 1)
        {
            return 0;
        }
        ++singlesLength;
        singleCounts[singlesLength] += 2;
        singlesTotal += 2;
        if (static_cast<std::int64_t>(singlesLength) == uniqueCount)
        {
            singlesTotal -= singleCounts[0];
            singleCounts[0] = 0;
        }
        return singlesLength;
    }

    void SetValue(std::size_t index, std::int64_t value)
    {
        if (index < values.size())
        {
            values[index] = value;
        }
    }

private:
    void rescale()
    {
        singleCounts[0] >>= 1;
        singlesTotal              = singleCounts[0];
        std::int64_t maximum      = 0;
        std::size_t  maximumIndex = 0;
        std::size_t  index        = 1;
        while (index <= singlesLength)
        {
            while (singleCounts[index] <= 1)
            {
                if (index < singlesLength)
                {
                    singleCounts[index]         = singleCounts[singlesLength];
                    singleCounts[singlesLength] = 0;
                    values[index]               = values[singlesLength];
                    --singlesLength;
                }
                else
                {
                    singleCounts[index] = 0;
                    --singlesLength;
                    break;
                }
            }
            if (index > singlesLength)
            {
                break;
            }
            singleCounts[index] >>= 1;
            singlesTotal += singleCounts[index];
            if (singleCounts[index] > maximum)
            {
                maximum      = singleCounts[index];
                maximumIndex = index;
            }
            ++index;
        }
        if (maximum != 0 && singlesLength != 0 && maximumIndex != singlesLength)
        {
            std::swap(singleCounts[singlesLength], singleCounts[maximumIndex]);
            std::swap(values[singlesLength], values[maximumIndex]);
        }
        if (static_cast<std::int64_t>(singlesLength) != uniqueCount && singleCounts[0] == 0)
        {
            ++singleCounts[0];
            ++singlesTotal;
        }
    }

    void updateCounts()
    {
        const auto   adjust = (kNormCount * 8) / std::max<std::int64_t>(singlesTotal, 1);
        std::int64_t total  = ((singleCounts[0] * adjust) >> 3) + kAdjustedSums;
        summedCounts[0]     = kAdjustedSums;
        for (std::size_t index = 1;; ++index)
        {
            summedCounts[index] = total;
            if (index > singlesLength)
            {
                break;
            }
            total += (singleCounts[index] * adjust) >> 3;
        }
        const auto nextRange = updateRange << 1;
        if (nextRange > updateMaximum)
        {
            updateTotal = singlesTotal + updateMaximum;
        }
        else
        {
            updateRange = nextRange;
            updateTotal = singlesTotal + nextRange;
        }
        summedLength = singlesLength;
        for (std::size_t pad = 1; pad < 8; ++pad)
        {
            summedCounts[summedLength + pad] = kNormCount + kAdjustedSums;
        }
    }

    std::vector<std::int64_t> values;
    std::vector<std::int64_t> singleCounts;
    std::vector<std::int64_t> summedCounts;
    std::int64_t              uniqueCount   = 0;
    std::int64_t              singlesTotal  = 4;
    std::int64_t              updateTotal   = 8;
    std::int64_t              updateRange   = 4;
    std::int64_t              rescaleTotal  = 0;
    std::int64_t              updateMaximum = 0;
    std::size_t               singlesLength = 0;
    std::size_t               summedLength  = 0;
};

} // namespace rerevved::tools::oodle1
