#pragma once

#include <cstddef>
#include <span>
#include <string>

namespace rerevved::tools
{

// Lowercase hex SHA-256 digest of the bytes.
[[nodiscard]] std::string CalculateMapBundleSha256(std::span<const std::byte> bytes);

} // namespace rerevved::tools
