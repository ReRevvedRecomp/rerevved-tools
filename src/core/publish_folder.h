#pragma once

#include "asset_pack_writer.h"

namespace rerevved::tools
{

// Publish a staging directory without replacing even an empty destination.
std::expected<void, AssetPackError> PublishNewFolder(const std::filesystem::path& source, const std::filesystem::path& destination);

} // namespace rerevved::tools
