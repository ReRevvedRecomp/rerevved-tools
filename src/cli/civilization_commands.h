#pragma once

#include <iosfwd>
#include <span>
#include <string_view>

namespace rerevved::tools
{

[[nodiscard]] int RunCivilizationCommand(std::span<const std::string_view> arguments, std::ostream& out, std::ostream& err);

} // namespace rerevved::tools
