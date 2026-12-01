#pragma once

#include <iosfwd>
#include <span>
#include <string>
#include <string_view>

namespace rerevved::tools
{

inline constexpr int kContentExitSuccess = 0;
inline constexpr int kContentExitFailure = 1;
inline constexpr int kContentExitUsage   = 2;

[[nodiscard]] int RunContentCommand(std::span<const std::string_view> arguments, std::ostream& out, std::ostream& err);

namespace detail
{

[[nodiscard]] std::string QuoteContentText(std::string_view text);

} // namespace detail

} // namespace rerevved::tools
