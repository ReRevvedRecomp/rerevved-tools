#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string_view>
#include <vector>

namespace rerevved::tools
{

inline constexpr std::size_t kOodle1HeaderBytes = 36;

enum class Oodle1Error
{
    Truncated,
    InvalidLayout,
    Corrupt,
};

// A Granny section holds three runs: 32 bit values up to first16Bit, 16 bit values up to first8Bit, then bytes.
struct Oodle1Layout
{
    std::uint32_t first16Bit      = 0;
    std::uint32_t first8Bit       = 0;
    std::uint32_t expandedSize    = 0;
    bool          bigEndianHeader = false;
};

[[nodiscard]] std::string_view Oodle1ErrorMessage(Oodle1Error error);

[[nodiscard]] std::expected<std::vector<std::byte>, Oodle1Error> DecodeOodle1(std::span<const std::byte> compressed, const Oodle1Layout& layout);

} // namespace rerevved::tools
