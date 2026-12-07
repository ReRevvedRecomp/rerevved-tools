#pragma once

#include <array>
#include <string>

namespace rerevved::tools
{

enum class PathModalKind
{
    OutputParent,
    ArchiveFile,
};

enum class PathModalAction
{
    None,
    Submit,
    Cancel,
};

struct PathModalState
{
    PathModalKind          kind = PathModalKind::OutputParent;
    std::array<char, 4096> path{};
    std::string            diagnostic;
    bool                   requested      = false;
    bool                   closeRequested = false;
};

void                          OpenPathModal(PathModalState& state, PathModalKind kind);
[[nodiscard]] PathModalAction DrawPathModal(PathModalState& state);
void                          ClosePathModal(PathModalState& state);

} // namespace rerevved::tools
