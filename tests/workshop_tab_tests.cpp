#include "fpk_writer.h"
#include "workshop/leaders_tab.h"

#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace
{

using namespace rerevved::tools;

int failures = 0;

void expect(bool condition, std::string_view message)
{
    if (!condition)
    {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

std::vector<std::byte> bytesOf(std::string_view text)
{
    const auto bytes = std::as_bytes(std::span(text));
    return { bytes.begin(), bytes.end() };
}

bool writeFpkArchive(const FpkArchive& archive, const std::filesystem::path& destination)
{
    const auto encoded = EncodeFpkArchive(archive);
    if (!encoded)
    {
        return false;
    }
    std::ofstream output(destination, std::ios::binary | std::ios::noreplace);
    output.write(reinterpret_cast<const char*>(encoded->data()), static_cast<std::streamsize>(encoded->size()));
    output.close();
    return static_cast<bool>(output);
}

void testArchiveDialog(const std::filesystem::path& scratch)
{
    const auto      token = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto      root  = scratch / ("rerevved-workshop-tab-test-" + std::to_string(token));
    std::error_code error;
    expect(std::filesystem::create_directory(root, error) && !error, "create the owned workshop tab test directory");
    const auto                 archive  = root / "leaders.fpk";
    constexpr std::string_view manifest = "<Asset><Model file=\"hero.gr2\"/></Asset>";
    expect(writeFpkArchive({ { { "Archer_Helmet.xml", bytesOf(manifest) }, { "hero.xml", bytesOf(manifest) }, { "Hero_Wave.xml", bytesOf(manifest) } } }, archive), "write the synthetic archive");

    LeadersTabState state;
    UseArchiveDialogResult(state, std::unexpected(NativeDialogError::Unsupported));
    expect(state.pathModal.requested && state.pathModal.kind == PathModalKind::ArchiveFile && !state.library, "a system without a file dialog asks for a typed path");

    LeadersTabState other;
    UseArchiveDialogResult(other, std::unexpected(NativeDialogError::Failed));
    UseArchiveDialogResult(other, NativeDialogResult(std::optional<std::filesystem::path>()));
    expect(!other.pathModal.requested && !other.library && other.archive.empty(), "a dialog that failed or was cancelled opens nothing and asks for nothing");

    UseArchiveDialogResult(other, NativeDialogResult(std::optional<std::filesystem::path>(archive)));
    expect(other.library && other.library->leaders.size() == 3 && other.archive == archive && !other.pathModal.requested, "a chosen archive is opened");
    expect(other.visible == std::vector<std::size_t>({ 0, 1, 2 }) && other.visibleFilter.empty(), "a newly opened archive lists every leader");

    ShowLeader(other.viewer, other.archive, other.library->leaders[0]);
    const auto before = SurfaceSource(other);
    OpenLeaderArchive(other, archive);
    ShowLeader(other.viewer, other.archive, other.library->leaders[0]);
    expect(SurfaceSource(other) != before, "reopening an archive changes what the picture is drawn from");
    other.worn = "chin";
    expect(SurfaceSource(other) != before, "wearing another set changes what the picture is drawn from");

    const auto& library = *other.library;
    expect(ListLeadersMatching(library, "").size() == 3 && ListLeadersMatching(library, "HERO") == std::vector<std::size_t>({ 1, 2 }) && ListLeadersMatching(library, "helmet") == std::vector<std::size_t>({ 0 }) && ListLeadersMatching(library, "zzz").empty(),
           "the rows listed are the leaders whose name holds the filter, in any letter case");

    std::filesystem::remove(archive, error);
    expect(std::filesystem::remove(root, error) && !error, "remove only the named workshop tab test outputs and empty owned directories");
}

void testWornLabel()
{
    LeadersTabState state;
    state.sets = { AttachmentSet{ "afri", {} }, AttachmentSet{ "chin", {} } };
    state.worn = "chin";
    expect(WornSetLabel(state) == "CHIN", "the label names the set the unit wears");
    // The choice is kept for the next unit, so it can name a set the shown unit lacks.
    state.sets = { AttachmentSet{ "span", {} } };
    expect(WornSetLabel(state) == "Nothing", "a unit without the chosen set shows it wears nothing");
    state.sets.clear();
    expect(WornSetLabel(state) == "Nothing", "a unit without sets shows it wears nothing");
    state.sets = { AttachmentSet{ "", {} } };
    state.worn.clear();
    expect(WornSetLabel(state) == "Nothing", "no choice is nothing even when a set has no name");
}

} // namespace

int main(int argc, char** argv)
{
    const auto scratch = argc == 3 && std::string_view(argv[1]) == "--scratch-root"
                             ? std::filesystem::path(argv[2])
                             : std::filesystem::temp_directory_path();
    testArchiveDialog(scratch);
    testWornLabel();
    return failures == 0 ? 0 : 1;
}
