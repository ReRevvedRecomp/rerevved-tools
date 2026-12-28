#include "asset_manifest.h"
#include "cli/content_commands.h"
#include "fpk_table.h"
#include "fpk_writer.h"
#include "leader_library.h"
#include "synthetic_gr2.h"
#include "workshop/leader_viewer.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <span>
#include <sstream>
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

std::expected<AssetManifest, AssetManifestError> parse(std::string_view text)
{
    return ParseAssetManifest(std::as_bytes(std::span(text)));
}

constexpr std::string_view kManifest = "<Asset>\r\n"
                                       "<Model file=\"Hero_Model.gr2\"/>\r\n"
                                       "<Animation file=\"hero_wave.gr2\" name=\"Wave\" ec=\"10\" layer=\"camera\"/>\r\n"
                                       "<Texture file=\"missing.dds\"/>\r\n"
                                       "</Asset>\r\n";

void testManifestParsing()
{
    const auto manifest = parse(kManifest);
    expect(manifest.has_value() && manifest->elements.size() == 3 && manifest->root == "Asset", "manifest keeps every child element in order");
    const auto table = parse("<Attachments><Attachment file=\"a.xml\" civ=\"CHIN\" bone=\"Head\"/></Attachments>");
    expect(table.has_value() && table->root == "Attachments" && table->elements.size() == 1 && table->elements[0].name == "Attachment", "an attachment table is the same form under its own root");
    expect(!parse("<Attachments></Asset>").has_value() && !parse("<Other></Other>").has_value(), "a root must be known and closed by its own name");
    if (!manifest || manifest->elements.size() != 3)
    {
        return;
    }
    const auto& animation = manifest->elements[1];
    expect(animation.name == "Animation" && animation.attributes.size() == 4, "element keeps its name and attribute count");
    expect(animation.attributes[2].name == "ec" && animation.attributes[2].value == "10", "attribute order and raw value are preserved");
    const auto* layer = FindAssetManifestAttribute(animation, "layer");
    expect(layer != nullptr && *layer == "camera", "attribute lookup uses the exact name");
    expect(FindAssetManifestAttribute(animation, "Layer") == nullptr, "attribute lookup is case sensitive");

    const auto empty = parse("<Asset></Asset>");
    expect(empty.has_value() && empty->elements.empty(), "an empty manifest parses");
    expect(parse("<Asset><Texture file=\"what?.dds\"/></Asset>").has_value(), "a question mark inside a value is plain text");
}

void testManifestRejections()
{
    const auto errorOf = [](std::string_view text)
    {
        const auto manifest = parse(text);
        return manifest ? std::string_view("accepted") : AssetManifestErrorMessage(manifest.error());
    };
    constexpr std::string_view malformed   = "The asset manifest is not well formed.";
    constexpr std::string_view unsupported = "The asset manifest uses XML that this reader does not support.";

    expect(errorOf("") == malformed, "an empty input is malformed");
    expect(errorOf("<Asset><Model file=\"a\"/>") == malformed, "a missing root close is malformed");
    expect(errorOf("<Asset></Asset>x") == malformed, "trailing bytes are malformed");
    expect(errorOf("<Asset><Model file=\"a\"name=\"b\"/></Asset>") == malformed, "attributes need separating space");
    expect(errorOf("<Asset><Model file=\"a/></Asset>") == malformed, "an unterminated value is malformed");
    expect(errorOf("<Asset><Model file='a'/></Asset>") == malformed, "single quoted values are malformed");
    expect(errorOf("<?xml version=\"1.0\"?><Asset></Asset>") == unsupported, "a declaration is unsupported");
    expect(errorOf("<Asset><!-- note --></Asset>") == unsupported, "a comment is unsupported");
    expect(errorOf("<Asset><Model file=\"a&amp;b\"/></Asset>") == unsupported, "an entity is unsupported");
    expect(errorOf("<Asset><Model file=\"a\">text</Model></Asset>") == unsupported, "element content is unsupported");
    expect(errorOf("<Asset><Model file=\"\xE9\"/></Asset>") == unsupported, "a byte above ASCII is unsupported");
    expect(errorOf("<Asset><Model file=\"a\" file=\"b\"/></Asset>") == "An asset manifest element repeats an attribute.", "a repeated attribute is rejected");

    std::string attributes = "<Asset><Model";
    for (int index = 0; index < 17; ++index)
    {
        attributes += " a" + std::to_string(index) + "=\"\"";
    }
    expect(errorOf(attributes + "/></Asset>") == "An asset manifest element has more than 16 attributes.", "the seventeenth attribute is rejected");

    std::string elements = "<Asset>";
    for (int index = 0; index < 4096; ++index)
    {
        elements += "<A/>";
    }
    expect(parse(elements + "</Asset>").has_value(), "4096 elements are accepted");
    expect(errorOf(elements + "<A/></Asset>") == "The asset manifest has more than 4096 elements.", "the 4097th element is rejected");

    const std::string oversized(kAssetManifestMaximumBytes + 1, ' ');
    expect(errorOf(oversized) == "The asset manifest is larger than 64 KiB.", "an input over the byte limit is rejected");
}

struct CommandResult
{
    int         exitCode = 0;
    std::string out;
    std::string err;
};

CommandResult run(std::initializer_list<std::string_view> arguments)
{
    const std::vector<std::string_view> list(arguments);
    std::ostringstream                  out;
    std::ostringstream                  err;
    const int                           exitCode = RunContentCommand(list, out, err);
    return { exitCode, out.str(), err.str() };
}

void testCommands(const std::filesystem::path& scratch)
{
    const auto      token = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto      root  = scratch / ("rerevved-asset-cli-test-" + std::to_string(token));
    std::error_code error;
    expect(std::filesystem::create_directory(root, error) && !error, "create the owned content test directory");
    const auto archive = root / "leaders.fpk";
    const auto broken  = root / "broken.fpk";

    const FpkArchive source{ {
        { "hero.xml", bytesOf(kManifest) },
        { "hero_model.gr2", bytesOf("MODEL") },
        { "Hero_Wave.gr2", bytesOf("WAVE!!!") },
        { "bad.XML", bytesOf("<Asset>") },
    } };
    expect(writeFpkArchive(source, archive), "write the synthetic leader archive");
    expect(writeFpkArchive({ { { "only.bin", bytesOf("x") } } }, broken), "write the second synthetic archive");
    const auto archiveText = archive.string();

    const auto entries = run({ "entries", archiveText });
    expect(entries.exitCode == kContentExitSuccess && entries.err.empty(), "entries succeeds without diagnostics");
    expect(entries.out == "{\"archive\":\"leaders.fpk\",\"entryCount\":4,\"entries\":[\n"
                          "{\"index\":0,\"name\":\"hero.xml\",\"offset\":142,\"size\":152},\n"
                          "{\"index\":1,\"name\":\"hero_model.gr2\",\"offset\":294,\"size\":5},\n"
                          "{\"index\":2,\"name\":\"Hero_Wave.gr2\",\"offset\":299,\"size\":7},\n"
                          "{\"index\":3,\"name\":\"bad.XML\",\"offset\":306,\"size\":7}\n"
                          "]}\n",
           "entries prints every table record as JSON");

    const auto leaders = run({ "leaders", archiveText });
    expect(leaders.exitCode == kContentExitSuccess && leaders.err.empty(), "leaders succeeds without diagnostics");
    expect(leaders.out == "{\"archive\":\"leaders.fpk\",\"manifests\":[\n"
                          "{\"manifest\":\"hero.xml\",\"elements\":[\n"
                          " {\"element\":\"Model\",\"attributes\":{\"file\":\"Hero_Model.gr2\"},\"inArchive\":true,\"entrySize\":5},\n"
                          " {\"element\":\"Animation\",\"attributes\":{\"file\":\"hero_wave.gr2\",\"name\":\"Wave\",\"ec\":\"10\",\"layer\":\"camera\"},\"inArchive\":true,\"entrySize\":7},\n"
                          " {\"element\":\"Texture\",\"attributes\":{\"file\":\"missing.dds\"},\"inArchive\":false}\n"
                          "]},\n"
                          "{\"manifest\":\"bad.XML\",\"error\":\"The asset manifest is not well formed.\"}\n"
                          "]}\n",
           "leaders prints manifests, folded file matches and per manifest errors");

    const auto library = ReadLeaderLibrary(archive);
    expect(library.has_value() && library->entryCount == 4 && library->leaders.size() == 2, "the leader library lists one record per manifest");
    if (library && library->leaders.size() == 2)
    {
        const auto& hero = library->leaders[0];
        expect(hero.manifest == "hero.xml" && hero.error.empty() && hero.models.size() == 1 && hero.models[0].file == "Hero_Model.gr2" && hero.models[0].inArchive, "a model is matched without regard to letter case");
        expect(hero.clips.size() == 1 && hero.clips[0].name == "Wave" && hero.clips[0].layer == "camera" && hero.clips[0].source.file == "hero_wave.gr2" && hero.clips[0].source.inArchive, "a clip keeps its name, layer and file");
        expect(hero.textures.size() == 1 && !hero.textures[0].inArchive, "a file the archive does not hold is marked");
        expect(library->leaders[1].manifest == "bad.XML" && library->leaders[1].error == "The asset manifest is not well formed." && library->leaders[1].clips.empty(), "an unreadable manifest keeps its error");
    }
    const auto unlisted = ReadLeaderLibrary(broken);
    expect(unlisted.has_value() && unlisted->leaders.empty(), "an archive without manifests has no leaders");
    expect(ReadLeaderLibrary(root / "absent.fpk") == std::unexpected(std::string("absent.fpk is not a readable FPK archive.")), "an unreadable archive fails with the table reader's message");

    const auto none = run({ "leaders", broken.string() });
    expect(none.exitCode == kContentExitSuccess && none.out == "{\"archive\":\"broken.fpk\",\"manifests\":[\n]}\n", "an archive without manifests lists none");

    const auto missing = run({ "entries", (root / "absent.fpk").string() });
    expect(missing.exitCode == kContentExitFailure && missing.out.empty() && missing.err == "absent.fpk is not a readable FPK archive.\n",
           "an unreadable archive fails with the table reader's message and no JSON");

    for (const auto& usage : { run({}), run({ "entries" }), run({ "skeleton", archiveText }), run({ "entries", archiveText, "extra" }) })
    {
        expect(usage.exitCode == kContentExitUsage && usage.out.empty() && usage.err.starts_with("Usage: rerevved-asset-cli"), "unknown or incomplete commands print usage");
    }

    for (const auto& path : { archive, broken })
    {
        std::filesystem::remove(path, error);
    }
    expect(std::filesystem::remove(root, error) && !error, "remove only the named content test outputs and empty owned directory");
}

void testByteEscapes(const std::filesystem::path& scratch)
{
    const auto      token = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto      root  = scratch / ("rerevved-asset-cli-escape-test-" + std::to_string(token));
    std::error_code error;
    expect(std::filesystem::create_directory(root, error) && !error, "create the owned escape test directory");
    const auto archive = root / "names.fpk";
    // One record named by the four bytes a, quote, backslash and 0xE9, then a one byte payload at offset 38.
    constexpr std::array<unsigned char, 39> bytes{ 6, 0, 0, 0, 'F', 'P', 'K', '_', 0, 0, 1, 0, 0, 0, 4, 0, 0, 0, 'a', '"', '\\', 0xE9, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 38, 0, 0, 0, 'x' };
    {
        std::ofstream file(archive, std::ios::binary);
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    const auto entries = run({ "entries", archive.string() });
    expect(entries.out == "{\"archive\":\"names.fpk\",\"entryCount\":1,\"entries\":[\n"
                          "{\"index\":0,\"name\":\"a\\\"\\\\\\u00E9\",\"offset\":38,\"size\":1}\n"
                          "]}\n",
           "quotes, backslashes and bytes outside printable ASCII are escaped");
    std::filesystem::remove(archive, error);
    expect(std::filesystem::remove(root, error) && !error, "remove only the named escape test output and empty owned directory");
}

void testGr2Commands(const std::filesystem::path& scratch)
{
    const auto      token = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto      root  = scratch / ("rerevved-asset-cli-gr2-test-" + std::to_string(token));
    std::error_code error;
    expect(std::filesystem::create_directory(root, error) && !error, "create the owned GR2 test directory");
    const auto models  = root / "models.fpk";
    const auto strings = root / "strings.fpk";

    const auto packed = synthetic_gr2::BuildDocument({ .bigEndian = true, .databaseCrc = 77 });
    expect(writeFpkArchive({ { { "hero.gr2", synthetic_gr2::BuildDocument().file }, { "packed.gr2", packed.file }, { "hat.gr2", synthetic_gr2::BuildRigidPiece().file }, { "bow.gr2", synthetic_gr2::BuildWeightedModel().file }, { "notes.txt", bytesOf("x") } } }, models), "write the synthetic model archive");
    expect(writeFpkArchive({ { { "StringDatabase.gsd", synthetic_gr2::BuildStringDatabase(packed.strings, 77) } } }, strings), "write the synthetic string archive");
    const auto modelsText  = models.string();
    const auto stringsText = strings.string();

    const auto skeleton = run({ "skeleton", modelsText, "hero.gr2" });
    expect(skeleton.exitCode == kContentExitSuccess && skeleton.err.empty(), "skeleton succeeds without diagnostics");
    expect(skeleton.out == "{\"archive\":\"models.fpk\",\"entry\":\"hero.gr2\",\"fromFileName\":\"hero.max\",\"skeletons\":[\n"
                           "{\"name\":\"Hero\",\"lodType\":2,\"boneCount\":4,\"bones\":[\n"
                           " {\"index\":0,\"name\":\"Root\",\"parent\":-1,\"flags\":0,\"lodError\":0,\"position\":[1,0.5,-2],\"orientation\":[0,0,0,1],\"scaleShear\":[1,0,0,0,1,0,0,0,1],\"inverseWorld\":[1,0,0,0,0,1,0,0,0,0,1,0,-1,0,0,1]},\n"
                           " {\"index\":1,\"name\":\"Spine\",\"parent\":0,\"flags\":1,\"lodError\":0,\"position\":[2,0.5,-2],\"orientation\":[0,0,0,1],\"scaleShear\":[1,0,0,0,1,0,0,0,1],\"inverseWorld\":[1,0,0,0,0,1,0,0,0,0,1,0,-2,0,0,1]},\n"
                           " {\"index\":2,\"name\":\"Head\",\"parent\":1,\"flags\":2,\"lodError\":0,\"position\":[3,0.5,-2],\"orientation\":[0,0,0,1],\"scaleShear\":[1,0,0,0,1,0,0,0,1],\"inverseWorld\":[1,0,0,0,0,1,0,0,0,0,1,0,-3,0,0,1]},\n"
                           " {\"index\":3,\"name\":\"Hand\",\"parent\":1,\"flags\":3,\"lodError\":0,\"position\":[4,0.5,-2],\"orientation\":[0,0,0,1],\"scaleShear\":[1,0,0,0,1,0,0,0,1],\"inverseWorld\":[1,0,0,0,0,1,0,0,0,0,1,0,-4,0,0,1]}\n"
                           "]}\n"
                           "]}\n",
           "skeleton prints every bone as JSON");

    const auto mesh = run({ "mesh", modelsText, "hero.gr2" });
    expect(mesh.exitCode == kContentExitSuccess && mesh.err.empty(), "mesh succeeds without diagnostics");
    expect(mesh.out == "{\"archive\":\"models.fpk\",\"entry\":\"hero.gr2\",\"fromFileName\":\"hero.max\",\"meshes\":[\n"
                       "{\"name\":\"Body\",\"vertexCount\":4,\"triangleCount\":2,\"weighted\":true,\"minimum\":[0,0,0],\"maximum\":[1,1,1],\"boneBindings\":[\"Root\",\"Spine\"],\"hasNormals\":true,\"hasTextureCoordinates\":true,"
                       "\"materials\":[{\"name\":\"Skin\",\"texture\":\"Hero_DIFF.dds\",\"textureSource\":\"C:\\\\art\\\\Hero\\\\Hero_DIFF.dds\"},{\"name\":\"Trim\",\"texture\":\"Trim_DIFF.dds\",\"textureSource\":\"art/Hero/Trim_DIFF.dds\"}],"
                       "\"groups\":[{\"material\":0,\"firstTriangle\":0,\"triangleCount\":1},{\"material\":1,\"firstTriangle\":1,\"triangleCount\":1}]},\n"
                       "{\"name\":\"Hat\",\"vertexCount\":3,\"triangleCount\":1,\"weighted\":false,\"minimum\":[0,0,0],\"maximum\":[2,2,0],\"boneBindings\":[\"Head\"],\"hasNormals\":false,\"hasTextureCoordinates\":false,\"materials\":[],\"groups\":[]}\n"
                       "]}\n",
           "mesh prints the size, bounds, bone bindings, materials and groups of every mesh");
    const auto meshValues = run({ "mesh", modelsText, "packed.gr2", stringsText, "--values" });
    expect(meshValues.exitCode == kContentExitSuccess && meshValues.out.find("\"indices\":[0,1,2,0,2,3]") != std::string::npos && meshValues.out.find("\"positions\":") != std::string::npos && meshValues.out.find("\"normals\":") != std::string::npos && meshValues.out.find("\"textureCoordinates\":") != std::string::npos,
           "mesh --values adds positions, normals, texture coordinates and indices");

    const auto clip = run({ "clip", modelsText, "PACKED.gr2", stringsText });
    expect(clip.exitCode == kContentExitSuccess && clip.err.empty(), "clip succeeds with a string archive and a folded entry name");
    expect(clip.out.starts_with("{\"archive\":\"models.fpk\",\"entry\":\"PACKED.gr2\",\"fromFileName\":\"hero.max\",\"animations\":[\n"
                                "{\"name\":\"Wave\",\"duration\":2.5,\"timeStep\":0.125,\"oversampling\":1,\"trackGroups\":[\"HeroTracks\"]}\n"
                                "],\"trackGroups\":[\n"
                                "{\"name\":\"HeroTracks\",\"vectorTrackCount\":0,\"textTrackCount\":0,\"transformTrackCount\":7,\"transformTracks\":[\n"
                                " {\"index\":0,\"name\":\"Root\",\"flags\":5,\"lodError\":0,\n"
                                "  \"orientation\":{\"codec\":\"D4nK16uC15u\",\"format\":8,\"degree\":2,\"dimension\":4,\"knotCount\":2,\"controlRows\":2},\n"
                                "  \"position\":{\"codec\":\"D3K16uC16u\",\"format\":11,\"degree\":1,\"dimension\":3,\"knotCount\":2,\"controlRows\":2},\n"
                                "  \"scaleShear\":{\"codec\":\"DaIdentity\",\"format\":1,\"degree\":0,\"dimension\":9,\"knotCount\":0,\"controlRows\":0}},\n"
                                " {\"index\":1,\"name\":\"Spine\",\"flags\":6,\"lodError\":0.5,\n"),
           "clip prints animations and a curve summary per track");
    expect(clip.out.ends_with("  \"scaleShear\":{\"codec\":\"D9I3K8uC8u\",\"format\":15,\"degree\":1,\"dimension\":9,\"knotCount\":2,\"controlRows\":2}}\n]}\n]}\n"), "clip closes its track list");
    expect(clip.out.find("\"knots\"") == std::string::npos, "clip prints no values unless asked");

    const auto values = run({ "clip", modelsText, "hero.gr2", "--values" });
    expect(values.exitCode == kContentExitSuccess, "clip takes --values without a string archive");
    expect(values.out.find("\"position\":{\"codec\":\"D3K16uC16u\",\"format\":11,\"degree\":1,\"dimension\":3,\"knotCount\":2,\"controlRows\":2,\"knots\":[0,2],\"controls\":[[2,3,9],[5,4,11]]}") != std::string::npos,
           "--values prints knots and one control row per knot");
    expect(values.out.find("\"position\":{\"codec\":\"D3Constant32f\",\"format\":3,\"degree\":0,\"dimension\":3,\"knotCount\":0,\"controlRows\":1,\"knots\":[],\"controls\":[[7,8,9]]}") != std::string::npos,
           "--values prints a constant curve as one row");
    expect(values.out.find("\"controlRows\":0,\"knots\":[],\"controls\":[]}") != std::string::npos, "--values prints an identity curve without values");

    const auto pose = run({ "pose", modelsText, "hero.gr2", "PACKED.gr2", "0", stringsText });
    expect(pose.exitCode == kContentExitSuccess && pose.err.empty(), "pose succeeds with a model and a clip entry");
    expect(pose.out.starts_with("{\"archive\":\"models.fpk\",\"model\":\"hero.gr2\",\"clip\":\"PACKED.gr2\",\"skeleton\":\"Hero\",\"animation\":\"Wave\",\"duration\":2.5,\"timeStep\":0.125,\"time\":0,\"boneCount\":4,\"trackedBones\":4,\"bones\":[\n"
                                " {\"index\":0,\"name\":\"Root\",\"parent\":-1,\"tracked\":true,\"position\":[2,3,9],\"world\":["),
           "pose prints the clip timing and each bone's world position");

    const auto failed = [&](std::initializer_list<std::string_view> arguments, std::string_view message)
    {
        const auto result = run(arguments);
        return result.exitCode == kContentExitFailure && result.out.empty() && result.err == std::string(message) + "\n";
    };
    expect(failed({ "skeleton", modelsText, "packed.gr2" }, "packed.gr2: The GR2 file needs a string database."), "a file that needs a string archive fails without one");
    expect(failed({ "skeleton", modelsText, "absent.gr2" }, "models.fpk has no entry named absent.gr2."), "a missing entry fails by name");
    expect(failed({ "clip", modelsText, "notes.txt" }, "notes.txt: The file is not a GR2 file."), "an entry that is not GR2 fails with the reader's message");
    expect(failed({ "clip", modelsText, "packed.gr2", modelsText }, "models.fpk has no entry named stringdatabase.gsd."), "a string archive without the database fails by name");
    expect(run({ "skeleton", modelsText, "packed.gr2", stringsText, "--values" }).exitCode == kContentExitUsage, "skeleton takes no --values option");
    expect(failed({ "pose", modelsText, "hero.gr2", "hero.gr2", "-1" }, "-1 is not a time in seconds."), "pose refuses a negative time");

    const auto storedPath = root / "stored.gr2";
    const auto store      = run({ "store", modelsText, "PACKED.gr2", storedPath.string() });
    expect(store.exitCode == kContentExitSuccess && store.err.empty() && store.out.starts_with("{\"entry\":\"PACKED.gr2\",\"file\":\"stored.gr2\",\"sourceBytes\":"), "store reports the new file and both sizes");
    std::error_code sizeError;
    expect(store.out.ends_with(std::format(",\"storedBytes\":{},\"ownStrings\":false}}\n", std::filesystem::file_size(storedPath, sizeError))) && !sizeError, "store writes the file it reports");
    expect(failed({ "store", modelsText, "packed.gr2", storedPath.string() }, "Could not create stored.gr2. The destination must be a new file."), "store never replaces a file");
    expect(failed({ "store", modelsText, "notes.txt", (root / "notes.gr2").string() }, "notes.txt: The file is not a GR2 file.") && !std::filesystem::exists(root / "notes.gr2"), "a refused entry writes nothing");
    expect(run({ "store", modelsText, "packed.gr2" }).exitCode == kContentExitUsage, "store needs a destination");
    const auto ownPath = root / "own.gr2";
    const auto own     = run({ "store", modelsText, "packed.gr2", ownPath.string(), stringsText });
    expect(own.exitCode == kContentExitSuccess && own.err.empty() && own.out.ends_with(",\"ownStrings\":true}\n") && std::filesystem::exists(ownPath), "store with a string archive writes a file with its own strings");
    expect(failed({ "store", modelsText, "packed.gr2", (root / "none.gr2").string(), modelsText }, "models.fpk has no entry named stringdatabase.gsd.") && !std::filesystem::exists(root / "none.gr2"),
           "store with a string archive that lacks the database writes nothing");
    const auto objPath   = root / "square.obj";
    const auto piecePath = root / "piece.gr2";
    {
        std::ofstream file(objPath, std::ios::binary);
        file << "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nvn 0 0 1\nf 1/1/1 2/2/1 3/3/1\nf 1/1/1 3/3/1 4/4/1\n";
    }
    const auto piece = run({ "piece", modelsText, "HAT.gr2", stringsText, objPath.string(), piecePath.string(), "Dummy_Helmet=Dummy_Weapon" });
    expect(piece.exitCode == kContentExitSuccess && piece.err.empty() &&
               piece.out == std::format("{{\"template\":\"HAT.gr2\",\"file\":\"piece.gr2\",\"vertexCount\":4,\"triangleCount\":2,\"bytes\":{}}}\n", std::filesystem::file_size(piecePath, sizeError)) && !sizeError,
           "piece reports the template, the new file and the mesh it wrote");
    expect(failed({ "piece", modelsText, "hat.gr2", stringsText, objPath.string(), piecePath.string() }, "Could not create piece.gr2. The destination must be a new file."), "piece never replaces a file");
    const auto nonePath = root / "none.gr2";
    expect(failed({ "piece", modelsText, "hero.gr2", stringsText, objPath.string(), nonePath.string() }, "hero.gr2: A GR2 mesh has an invalid vertex, index, group or bone binding layout.") && !std::filesystem::exists(nonePath), "a template that is not a rigid piece writes nothing");
    expect(failed({ "piece", modelsText, "hat.gr2", stringsText, modelsText, nonePath.string() }, "models.fpk is not an OBJ file of triangles with a position, texture coordinate and normal at every corner.") && !std::filesystem::exists(nonePath),
           "a mesh file that is not OBJ writes nothing");
    expect(failed({ "piece", modelsText, "hat.gr2", stringsText, objPath.string(), nonePath.string(), "Dummy_Helmet" }, "Dummy_Helmet is not a from=to pair.") && !std::filesystem::exists(nonePath), "a rename without both names writes nothing");
    expect(run({ "piece", modelsText, "hat.gr2", stringsText, objPath.string() }).exitCode == kContentExitUsage, "piece needs a destination");
    const auto groupedPath = root / "grip.obj";
    const auto handPath    = root / "hand.obj";
    const auto swapPath    = root / "swapped.gr2";
    {
        std::ofstream grip(groupedPath, std::ios::binary);
        grip << "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nvn 0 0 1\ng Grip\nf 1/1/1 2/2/1 3/3/1\nf 1/1/1 3/3/1 4/4/1\n";
        std::ofstream hand(handPath, std::ios::binary);
        hand << "v 0 0 0\nvt 0 0\nvn 0 0 1\ng Hand\nf 1/1/1 1/1/1 1/1/1\n";
    }
    const auto swap = run({ "swap", modelsText, "BOW.gr2", stringsText, "Bow", groupedPath.string(), swapPath.string() });
    expect(swap.exitCode == kContentExitSuccess && swap.err.empty() &&
               swap.out == std::format("{{\"template\":\"BOW.gr2\",\"mesh\":\"Bow\",\"file\":\"swapped.gr2\",\"vertexCount\":4,\"triangleCount\":2,\"vertexBones\":0,\"bones\":[\"Grip\"],\"bytes\":{}}}\n", std::filesystem::file_size(swapPath, sizeError)) && !sizeError,
           "swap reports the template, the mesh, the new file and the mesh it wrote");
    expect(failed({ "swap", modelsText, "bow.gr2", stringsText, "Bow", groupedPath.string(), swapPath.string() }, "Could not create swapped.gr2. The destination must be a new file."), "swap never replaces a file");
    expect(failed({ "swap", modelsText, "bow.gr2", stringsText, "Arrow", groupedPath.string(), nonePath.string() }, "bow.gr2 has no mesh named Arrow.") && !std::filesystem::exists(nonePath), "a mesh the template lacks writes nothing");
    expect(failed({ "swap", modelsText, "bow.gr2", stringsText, "Bow", handPath.string(), nonePath.string() }, "Bow is not bound to the bone Hand that hand.obj names.") && !std::filesystem::exists(nonePath),
           "a group naming an unbound bone writes nothing");
    expect(failed({ "swap", modelsText, "bow.gr2", stringsText, "Bow", objPath.string(), nonePath.string() }, "square.obj is not an OBJ file of triangles in named groups with a position, texture coordinate and normal at every corner.") &&
               !std::filesystem::exists(nonePath),
           "an OBJ file without groups writes nothing");
    expect(failed({ "swap", modelsText, "hat.gr2", stringsText, "Hat", groupedPath.string(), nonePath.string() }, "hat.gr2: A GR2 mesh has an invalid vertex, index, group or bone binding layout.") && !std::filesystem::exists(nonePath), "a rigid piece is not a weighted template");
    expect(run({ "swap", modelsText, "bow.gr2", stringsText, "Bow", groupedPath.string() }).exitCode == kContentExitUsage, "swap needs a destination");
    const auto boneObjPath  = root / "bones.obj";
    const auto boneSwapPath = root / "bones.gr2";
    const auto boneArchive  = root / "bones.fpk";
    const auto writeBones   = [&](std::string_view lines)
    {
        std::ofstream file(boneObjPath, std::ios::binary | std::ios::trunc);
        file << "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nvn 0 0 1\n"
             << lines << "g Grip\nf 1/1/1 2/2/1 3/3/1\ng String\nf 1/1/1 3/3/1 4/4/1\n";
    };
    writeBones("#bone 1 String\n#bone 3 String\n");
    const auto bones = run({ "swap", modelsText, "bow.gr2", stringsText, "Bow", boneObjPath.string(), boneSwapPath.string() });
    expect(bones.exitCode == kContentExitSuccess && bones.err.empty() &&
               bones.out == std::format("{{\"template\":\"bow.gr2\",\"mesh\":\"Bow\",\"file\":\"bones.gr2\",\"vertexCount\":4,\"triangleCount\":2,\"vertexBones\":2,\"bones\":[\"Grip\",\"String\"],\"bytes\":{}}}\n", std::filesystem::file_size(boneSwapPath, sizeError)) && !sizeError,
           "swap reports the vertices that #bone lines gave a bone");
    std::vector<std::byte> boneBytes;
    {
        std::ifstream file(boneSwapPath, std::ios::binary);
        for (char ch; file.get(ch);)
        {
            boneBytes.push_back(static_cast<std::byte>(ch));
        }
    }
    expect(writeFpkArchive({ { { "bones.gr2", boneBytes } } }, boneArchive), "write the archive of the bone model");
    const auto boneMesh = run({ "mesh", boneArchive.string(), "bones.gr2", "--values" });
    expect(boneMesh.exitCode == kContentExitSuccess && boneMesh.out.find("\"boneIndices\":[[1,0,0,0],[0,0,0,0],[1,0,0,0],[1,0,0,0]],\"boneWeights\":[[255,0,0,0],[255,0,0,0],[255,0,0,0],[255,0,0,0]]") != std::string::npos,
           "mesh --values lists the bone of every vertex, the named ones with full weight on the named binding");
    for (const auto& [lines, message] : std::initializer_list<std::pair<std::string_view, std::string_view>>{ { "#bone 1 Hand\n", "Bow is not bound to the bone Hand that bones.obj names." },
                                                                                                              { "#bone 1\n", "bones.obj has a #bone line that is not \"#bone\", a position number and a bone name." },
                                                                                                              { "#bone 5 Grip\n", "bones.obj has a #bone line that names a position the file does not have." },
                                                                                                              { "#bone 2 Grip\n#bone 2 String\n", "bones.obj has more than one #bone line for a position." } })
    {
        writeBones(lines);
        expect(failed({ "swap", modelsText, "bow.gr2", stringsText, "Bow", boneObjPath.string(), nonePath.string() }, message) && !std::filesystem::exists(nonePath), "a #bone line that cannot be used writes nothing");
    }
    const auto posesPath   = root / "poses.json";
    const auto badPath     = root / "bad.json";
    const auto bigPath     = root / "big.json";
    const auto ghostPath   = root / "ghost.json";
    const auto clipPath    = root / "animated.gr2";
    const auto localPath   = root / "local.json";
    const auto bothPath    = root / "both.json";
    const auto localClip   = root / "local.gr2";
    const auto clipArchive = root / "animated.fpk";
    const auto badPoses    = "bad.json is not a JSON file of frames, each with a time in seconds and bones of a name and a world or local matrix of 16 numbers.";
    {
        const auto frames = [](std::string_view name)
        {
            return std::format(R"({{"frames":[{{"time":0,"bones":[{{"name":"{0}","world":[1,0,0,0,0,1,0,0,0,0,1,0,1,2,3,1]}}]}},{{"time":2.5,"bones":[{{"name":"{0}","world":[1,0,0,0,0,1,0,0,0,0,1,0,3,2,3,1]}}]}}]}})", name);
        };
        std::ofstream(posesPath, std::ios::binary) << frames("Root");
        std::ofstream(ghostPath, std::ios::binary) << frames("Ghost");
        std::ofstream(badPath, std::ios::binary) << R"({"frames":[{"time":0,"bones":[{"name":"Root","world":[1,2]}]}]})";
        std::ofstream(bigPath, std::ios::binary).put('{');
    }
    std::filesystem::resize_file(bigPath, 16 * 1024 * 1024 + 1, error);
    expect(!error, "size the oversized poses file");
    const auto animate = run({ "animate", modelsText, "hero.gr2", "PACKED.gr2", stringsText, posesPath.string(), clipPath.string() });
    expect(animate.exitCode == kContentExitSuccess && animate.err.empty() &&
               animate.out == std::format("{{\"template\":\"PACKED.gr2\",\"file\":\"animated.gr2\",\"frameCount\":2,\"replacedTracks\":1,\"bytes\":{}}}\n", std::filesystem::file_size(clipPath, sizeError)) && !sizeError,
           "animate reports the template, the new file, the frame count and the tracks it replaced");
    std::vector<std::byte> clipBytes;
    {
        std::ifstream file(clipPath, std::ios::binary);
        for (char ch; file.get(ch);)
        {
            clipBytes.push_back(static_cast<std::byte>(ch));
        }
    }
    expect(writeFpkArchive({ { { "animated.gr2", clipBytes } } }, clipArchive), "write the archive of the new clip");
    const auto animated = run({ "clip", clipArchive.string(), "animated.gr2" });
    expect(animated.exitCode == kContentExitSuccess && animated.err.empty() && animated.out.find("\"name\":\"Wave\",\"duration\":2.5") != std::string::npos && animated.out.find("\"codec\":\"D3K16uC16u\",\"format\":11,\"degree\":1,\"dimension\":3,\"knotCount\":2") != std::string::npos,
           "clip reads the new file");
    expect(failed({ "animate", modelsText, "hero.gr2", "packed.gr2", stringsText, posesPath.string(), clipPath.string() }, "Could not create animated.gr2. The destination must be a new file."), "animate never replaces a file");
    expect(failed({ "animate", modelsText, "hero.gr2", "packed.gr2", stringsText, badPath.string(), nonePath.string() }, badPoses) && !std::filesystem::exists(nonePath), "a poses file that is not valid writes nothing");
    expect(failed({ "animate", modelsText, "hero.gr2", "packed.gr2", stringsText, bigPath.string(), nonePath.string() }, "big.json is not a JSON file of frames, each with a time in seconds and bones of a name and a world or local matrix of 16 numbers.") && !std::filesystem::exists(nonePath),
           "a poses file over 16 MiB writes nothing");
    {
        const auto cells = std::string("[1,0,0,0,0,1,0,0,0,0,1,0,1,2,3,1]");
        std::ofstream(localPath, std::ios::binary) << R"({"frames":[{"time":0,"bones":[{"name":"Root","local":)" << cells << R"(}]},{"time":2.5,"bones":[{"name":"Root","local":)" << cells << R"(}]}]})";
        std::ofstream(bothPath, std::ios::binary) << R"({"frames":[{"time":0,"bones":[{"name":"Root","world":)" << cells << R"(,"local":)" << cells << R"(}]},{"time":2.5,"bones":[{"name":"Root","world":)" << cells << R"(,"local":)" << cells << R"(}]}]})";
        const auto local = run({ "animate", modelsText, "hero.gr2", "PACKED.gr2", stringsText, localPath.string(), localClip.string() });
        expect(local.exitCode == kContentExitSuccess && local.err.empty() && local.out.find("\"replacedTracks\":1") != std::string::npos, "animate takes a bone given by its local matrix");
        expect(failed({ "animate", modelsText, "hero.gr2", "packed.gr2", stringsText, bothPath.string(), nonePath.string() }, "packed.gr2: Root must give exactly one of world or local, the same in every frame; a local bone's parent must be unlisted or local, and a world bone's parent must not be a local bone.") && !std::filesystem::exists(nonePath),
               "a bone that gives world and local writes nothing");
    }
    expect(failed({ "animate", modelsText, "hero.gr2", "packed.gr2", stringsText, ghostPath.string(), nonePath.string() }, "packed.gr2: Ghost is not a bone of the skeleton.") && !std::filesystem::exists(nonePath), "a bone the skeleton lacks writes nothing");
    expect(failed({ "animate", modelsText, "hero.gr2", "notes.txt", stringsText, posesPath.string(), nonePath.string() }, "notes.txt: The file is not a GR2 file.") && !std::filesystem::exists(nonePath), "a template that is not GR2 writes nothing");
    expect(run({ "animate", modelsText, "hero.gr2", "packed.gr2", stringsText, posesPath.string() }).exitCode == kContentExitUsage, "animate needs a destination");
    expect(failed({ "pose", modelsText, "hero.gr2", "absent.gr2", "0" }, "models.fpk has no entry named absent.gr2."), "pose fails by name on a missing clip");
    expect(run({ "pose", modelsText, "hero.gr2", "hero.gr2" }).exitCode == kContentExitUsage, "pose needs a time");

    const auto hideList    = root / "hide.json";
    const auto emptyList   = root / "empty.json";
    const auto hidePath    = root / "hidden.gr2";
    const auto hideArchive = root / "hidden.fpk";
    {
        std::ofstream list(hideList, std::ios::binary);
        list << " [1] \n";
        std::ofstream empty(emptyList, std::ios::binary);
        empty << "[]";
    }
    const auto hide = run({ "hide", modelsText, "PACKED.gr2", "Body", hideList.string(), stringsText, hidePath.string() });
    expect(hide.exitCode == kContentExitSuccess && hide.err.empty() &&
               hide.out == std::format("{{\"template\":\"PACKED.gr2\",\"mesh\":\"Body\",\"file\":\"hidden.gr2\",\"hiddenTriangles\":1,\"bytes\":{}}}\n", std::filesystem::file_size(hidePath, sizeError)) && !sizeError,
           "hide reports the template, the mesh, the new file and the count it hid");
    std::vector<std::byte> hiddenBytes;
    {
        std::ifstream file(hidePath, std::ios::binary);
        for (char ch; file.get(ch);)
        {
            hiddenBytes.push_back(static_cast<std::byte>(ch));
        }
    }
    expect(writeFpkArchive({ { { "hidden.gr2", hiddenBytes } } }, hideArchive), "write the archive of the hidden model");
    const auto hiddenMesh = run({ "mesh", hideArchive.string(), "hidden.gr2", "--values" });
    expect(hiddenMesh.exitCode == kContentExitSuccess && hiddenMesh.out.find("\"triangleCount\":2") != std::string::npos && hiddenMesh.out.find("\"indices\":[0,1,2,0,0,0]") != std::string::npos, "mesh reads the hidden triangle as degenerate and the other as before");
    expect(failed({ "hide", modelsText, "packed.gr2", "Body", hideList.string(), stringsText, hidePath.string() }, "Could not create hidden.gr2. The destination must be a new file."), "hide never replaces a file");
    expect(failed({ "hide", modelsText, "packed.gr2", "Arrow", hideList.string(), stringsText, nonePath.string() }, "packed.gr2 has no mesh named Arrow.") && !std::filesystem::exists(nonePath), "a mesh the model lacks writes nothing");
    expect(failed({ "hide", modelsText, "packed.gr2", "Body", emptyList.string(), stringsText, nonePath.string() }, "packed.gr2: The list of triangles is empty.") && !std::filesystem::exists(nonePath), "an empty list writes nothing");
    expect(failed({ "hide", modelsText, "packed.gr2", "Body", posesPath.string(), stringsText, nonePath.string() }, "poses.json is not a JSON array of triangle numbers.") && !std::filesystem::exists(nonePath), "a file that is not a list of numbers writes nothing");
    expect(failed({ "hide", modelsText, "hat.gr2", "Hat", hideList.string(), stringsText, nonePath.string() }, "hat.gr2: Triangle 1 is past the last triangle of the mesh.") && !std::filesystem::exists(nonePath), "a triangle past the last one writes nothing");
    expect(run({ "hide", modelsText, "packed.gr2", "Body", hideList.string(), stringsText }).exitCode == kContentExitUsage, "hide needs a destination");

    for (const auto& path : { models, strings, storedPath, ownPath, objPath, piecePath, groupedPath, handPath, swapPath, posesPath, badPath, bigPath, ghostPath, clipPath, clipArchive, localPath, bothPath, localClip, hideList, emptyList, hidePath, hideArchive, boneObjPath, boneSwapPath, boneArchive })
    {
        std::filesystem::remove(path, error);
    }
    expect(std::filesystem::remove(root, error) && !error, "remove only the named GR2 test outputs and empty owned directory");
}

bool near(float left, float right)
{
    return std::abs(left - right) < 1e-3F;
}

void testCamera()
{
    OrbitCamera camera{ .yaw = 0.0F, .pitch = 0.0F, .target = { 1.0F, 2.0F, 3.0F }, .scale = 10.0F };
    const auto  origin = ProjectPoint(camera, { 1.0F, 2.0F, 3.0F }, { 100.0F, 50.0F });
    expect(near(origin[0], 100.0F) && near(origin[1], 50.0F), "the target projects to the centre");
    const auto side = ProjectPoint(camera, { 5.0F, 3.0F, 3.0F }, { 100.0F, 50.0F });
    expect(near(side[0], 110.0F) && near(side[1], 50.0F), "at yaw 0 the Y axis runs right and depth along X is dropped");
    const auto above = ProjectPoint(camera, { 1.0F, 2.0F, 5.0F }, { 100.0F, 50.0F });
    expect(near(above[0], 100.0F) && near(above[1], 30.0F), "the Z axis runs up the screen");

    PanCameraBy(camera, 20.0F, 10.0F);
    const auto panned = ProjectPoint(camera, { 1.0F, 2.0F, 3.0F }, { 100.0F, 50.0F });
    expect(near(panned[0], 120.0F) && near(panned[1], 60.0F), "a pan moves the scene with the pointer");
    OrbitCameraBy(camera, 0.0F, 100000.0F);
    expect(camera.pitch > 1.0F && camera.pitch < 1.5708F, "the pitch stops short of straight down");
    ZoomCameraBy(camera, 1.0F);
    expect(near(camera.scale, 11.0F), "one wheel step zooms by a tenth");

    std::vector<std::array<float, 3>> points;
    for (int index = 0; index < 19; ++index)
    {
        points.push_back({ static_cast<float>(index % 3) - 1.0F, 0.0F, static_cast<float>(index % 5) - 2.0F });
    }
    points.push_back({ 5000.0F, 5000.0F, 5000.0F });
    OrbitCamera fitted;
    FitCamera(fitted, points, 100.0F);
    expect(std::abs(fitted.target[0]) <= 1.0F && std::abs(fitted.target[2]) <= 2.0F && fitted.scale > 20.0F, "a distant point does not move or widen the fitted view");
    expect(MatchesAssetFilter("Archer_Helmet_CHIN", "helmet_ch") && MatchesAssetFilter("archer", "") && !MatchesAssetFilter("archer", "archers"), "the list filter matches a part of a name in any letter case");
    OrbitCamera untouched;
    FitCamera(untouched, {}, 100.0F);
    expect(near(untouched.scale, 1.0F), "fitting no points leaves the camera alone");
}

std::vector<std::byte> plainDds(std::uint32_t width, std::uint32_t height, std::array<std::uint8_t, 3> colour)
{
    std::vector<std::byte> file(128 + static_cast<std::size_t>(width) * height * 4);
    const auto             word = [&](std::size_t offset, std::uint32_t value)
    {
        for (std::size_t byte = 0; byte < 4; ++byte)
        {
            file[offset + byte] = static_cast<std::byte>((value >> (byte * 8)) & 0xFFU);
        }
    };
    word(0, 0x20534444);
    word(4, 124);
    word(8, 0x100F);
    word(12, height);
    word(16, width);
    word(20, width * 4);
    word(76, 32);
    word(80, 0x41);
    word(88, 32);
    word(92, 0x00FF0000);
    word(96, 0x0000FF00);
    word(100, 0x000000FF);
    word(104, 0xFF000000);
    word(108, 0x1000);
    for (std::size_t pixel = 128; pixel < file.size(); pixel += 4)
    {
        file[pixel]     = static_cast<std::byte>(colour[2]);
        file[pixel + 1] = static_cast<std::byte>(colour[1]);
        file[pixel + 2] = static_cast<std::byte>(colour[0]);
        file[pixel + 3] = static_cast<std::byte>(255);
    }
    return file;
}

void testRaster()
{
    const auto pixel = [](const RasterTarget& target, std::uint32_t x, std::uint32_t y)
    {
        const auto* at = target.rgba.data() + (static_cast<std::size_t>(y) * target.width + x) * 4;
        return std::array<int, 4>{ at[0], at[1], at[2], at[3] };
    };
    RasterTarget target;
    ResetRasterTarget(target, 8, 8, { 1, 2, 3, 4 });
    expect(target.rgba.size() == 256 && target.depth.size() == 64 && pixel(target, 7, 7) == std::array<int, 4>{ 1, 2, 3, 4 }, "a reset target holds its fill colour");

    const std::array<RasterVertex, 3>  half{ RasterVertex{ 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.5F }, RasterVertex{ 8.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.5F }, RasterVertex{ 0.0F, 8.0F, 1.0F, 0.0F, 0.0F, 0.5F } };
    const std::array<std::uint32_t, 3> one{ 0, 1, 2 };
    DrawRasterTriangles(target, half, one, nullptr);
    expect(pixel(target, 1, 1) == std::array<int, 4>{ 88, 95, 107, 255 }, "a triangle without a texture is plain grey scaled by its light");
    expect(pixel(target, 6, 6) == std::array<int, 4>{ 1, 2, 3, 4 }, "a pixel outside the triangle keeps the fill");
    const std::array<std::uint32_t, 3> reversed{ 0, 2, 1 };
    ResetRasterTarget(target, 8, 8);
    DrawRasterTriangles(target, half, reversed, nullptr);
    expect(pixel(target, 1, 1)[3] == 255, "a triangle is drawn whichever way it winds");

    RasterTexture red{ { RasterImage{ 1, 1, { 255, 0, 0, 255 } } } };
    RasterTexture green{ { RasterImage{ 1, 1, { 0, 255, 0, 255 } } } };
    const auto    full = [](float depth)
    {
        return std::array<RasterVertex, 3>{ RasterVertex{ -8.0F, -8.0F, depth }, RasterVertex{ 24.0F, -8.0F, depth }, RasterVertex{ -8.0F, 24.0F, depth } };
    };
    for (const bool nearFirst : { false, true })
    {
        ResetRasterTarget(target, 8, 8);
        DrawRasterTriangles(target, full(nearFirst ? 5.0F : 2.0F), one, nearFirst ? &red : &green);
        DrawRasterTriangles(target, full(nearFirst ? 2.0F : 5.0F), one, nearFirst ? &green : &red);
        expect(pixel(target, 3, 3) == std::array<int, 4>{ 255, 0, 0, 255 }, "the nearer surface wins a pixel in either drawing order");
    }

    RasterTexture                     pair{ { RasterImage{ 2, 1, { 0, 0, 0, 255, 255, 255, 255, 255 } } } };
    const std::array<RasterVertex, 3> mapped{ RasterVertex{ 0.0F, 0.0F, 1.0F, 1.0F, 0.0F }, RasterVertex{ 16.0F, 0.0F, 1.0F, 3.0F, 0.0F }, RasterVertex{ 0.0F, 16.0F, 1.0F, 1.0F, 0.0F } };
    ResetRasterTarget(target, 8, 8);
    DrawRasterTriangles(target, mapped, one, &pair);
    expect(pixel(target, 2, 0)[0] < 60 && pixel(target, 5, 0)[0] > 195, "a texture coordinate past 1 repeats the texture");
    expect(pixel(target, 0, 0)[0] > 60 && pixel(target, 0, 0)[0] < 195, "a point between two texels blends them, across the repeat too");

    RasterTexture                     levels{ { RasterImage{ 4, 4, std::vector<std::uint8_t>(64, 255) }, RasterImage{ 2, 2, { 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255 } }, RasterImage{ 1, 1, { 255, 255, 255, 255 } } } };
    const std::array<RasterVertex, 3> small{ RasterVertex{ 0.0F, 0.0F, 1.0F, 0.0F, 0.0F }, RasterVertex{ 2.0F, 0.0F, 1.0F, 1.0F, 0.0F }, RasterVertex{ 0.0F, 2.0F, 1.0F, 0.0F, 1.0F } };
    ResetRasterTarget(target, 8, 8);
    DrawRasterTriangles(target, small, one, &levels);
    expect(pixel(target, 0, 0) == std::array<int, 4>{ 0, 0, 255, 255 }, "a shrunken texture is read from a smaller level");

    // Stored alpha as a team colour mask: 0 takes the whole tint and 255 takes none.
    RasterTexture cloth{ { RasterImage{ 1, 1, { 200, 100, 50, 0 } } } };
    RasterTexture skin{ { RasterImage{ 1, 1, { 200, 100, 50, 255 } } } };
    ResetRasterTarget(target, 8, 8);
    DrawRasterTriangles(target, full(2.0F), one, &cloth, RasterAlpha::Tint, { 1.0F, 0.0F, 0.5F });
    expect(pixel(target, 3, 3) == std::array<int, 4>{ 200, 0, 25, 255 }, "a masked texel is multiplied by the team colour");
    ResetRasterTarget(target, 8, 8);
    DrawRasterTriangles(target, full(2.0F), one, &skin, RasterAlpha::Tint, { 1.0F, 0.0F, 0.5F });
    expect(pixel(target, 3, 3) == std::array<int, 4>{ 200, 100, 50, 255 }, "an unmasked texel keeps its own colour");
    ResetRasterTarget(target, 8, 8);
    DrawRasterTriangles(target, full(2.0F), one, &cloth);
    expect(pixel(target, 3, 3) == std::array<int, 4>{ 200, 100, 50, 255 }, "stored alpha is ignored unless a meaning is chosen");

    RasterTexture glass{ { RasterImage{ 1, 1, { 255, 0, 0, 128 } } } };
    ResetRasterTarget(target, 8, 8, { 1, 2, 3, 4 });
    DrawRasterTriangles(target, full(5.0F), one, &cloth, RasterAlpha::Cover);
    expect(pixel(target, 3, 3) == std::array<int, 4>{ 1, 2, 3, 4 }, "a clear texel leaves the picture as it was");
    DrawRasterTriangles(target, full(2.0F), one, &green, RasterAlpha::Cover);
    expect(pixel(target, 3, 3) == std::array<int, 4>{ 0, 255, 0, 255 }, "a clear texel does not hide a farther surface drawn later");
    DrawRasterTriangles(target, full(5.0F), one, &glass, RasterAlpha::Cover);
    const auto blended = pixel(target, 3, 3);
    expect(blended[0] > 120 && blended[0] < 136 && blended[1] > 120 && blended[1] < 136 && blended[2] == 0 && blended[3] == 255, "a half clear texel blends with what is behind it");

    RasterTexture thirds{ { RasterImage{ 3, 1, { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255 } } } };
    for (const float coordinate : { 1e30F, -1e30F, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN() })
    {
        const std::array<RasterVertex, 3> far{ RasterVertex{ -8.0F, -8.0F, 1.0F, coordinate, 0.0F }, RasterVertex{ 24.0F, -8.0F, 1.0F, coordinate, 0.0F }, RasterVertex{ -8.0F, 24.0F, 1.0F, coordinate, 0.0F } };
        ResetRasterTarget(target, 8, 8);
        DrawRasterTriangles(target, far, one, &thirds);
        const auto at = pixel(target, 3, 3);
        expect(at[0] > 120 && at[0] < 136 && at[1] == 0 && at[2] > 120 && at[2] < 136 && at[3] == 255, "a texture coordinate that is huge or not finite is wrapped before it picks a texel");
    }
    const std::array<RasterVertex, 3> spread{ RasterVertex{ 0.0F, 0.0F, 1.0F, 0.0F, 0.0F }, RasterVertex{ 8.0F, 0.0F, 1.0F, 3e38F, 0.0F }, RasterVertex{ 0.0F, 8.0F, 1.0F, 0.0F, 3e38F } };
    RasterTexture                     deep{ { RasterImage{ 4, 4, std::vector<std::uint8_t>(64, 255) }, RasterImage{ 2, 2, std::vector<std::uint8_t>(16, 255) }, RasterImage{ 1, 1, { 0, 0, 255, 255 } } } };
    ResetRasterTarget(target, 8, 8);
    DrawRasterTriangles(target, spread, one, &deep);
    expect(pixel(target, 1, 1) == std::array<int, 4>{ 0, 0, 255, 255 }, "a triangle whose texels vastly outnumber its pixels reads the smallest level");

    const std::array<std::uint32_t, 3> stray{ 0, 1, 9 };
    ResetRasterTarget(target, 8, 8);
    DrawRasterTriangles(target, half, stray, nullptr);
    expect(pixel(target, 1, 1)[3] == 0, "an index past the vertices draws nothing");
}

void testAttachments(const std::filesystem::path& scratch)
{
    const auto      token = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto      root  = scratch / ("rerevved-attachment-test-" + std::to_string(token));
    std::error_code error;
    expect(std::filesystem::create_directory(root, error) && !error, "create the owned attachment test directory");
    const auto archive  = root / "units.fpk";
    const auto manifest = [](std::string_view model, bool clip)
    {
        return bytesOf(std::format("<Asset>\r\n<Model file=\"{}\"/>\r\n{}</Asset>\r\n", model, clip ? "<Animation file=\"hero.gr2\" name=\"Wave\"/>\r\n" : ""));
    };
    constexpr std::string_view table = "<Attachments>\r\n"
                                       "<Attachment file=\"HAT_PIECE.xml\" civ=\"CHIN\" bone=\"dummy_helmet\"/>\r\n"
                                       "<Attachment file=\"Rider_Lance.xml\" civ=\"Chin\" bone=\"Spine\"/>\r\n"
                                       "<Attachment file=\"gone_piece.xml\" civ=\"AFRI\" bone=\"Dummy_Helmet\"/>\r\n"
                                       "<Attachment file=\"nowhere.xml\" civ=\"SPAN\" bone=\"Dummy_Helmet\"/>\r\n"
                                       "</Attachments>\r\n";
    const FpkArchive           input{ {
        { "hero.xml", manifest("hero.gr2", true) },
        { "hero.gr2", synthetic_gr2::BuildDocument({ .fourthBone = "Dummy_Helmet" }).file },
        { "hat.gr2", synthetic_gr2::BuildDocument().file },
        { "Hero_Attachments.xml", bytesOf(table) },
        { "hat_piece.xml", manifest("hat.gr2", false) },
        { "rider_lance.xml", manifest("hat.gr2", false) },
        { "gone_piece.xml", manifest("absent.gr2", false) },
        { "hero_helmet_span.xml", manifest("hat.gr2", false) },
    } };
    expect(writeFpkArchive(input, archive), "write the synthetic unit archive");
    const auto check = [&]
    {
        const auto library = ReadLeaderLibrary(archive);
        expect(library.has_value() && library->leaders.size() == 5 && library->leaders[0].manifest == "hero.xml" && library->attachmentTables.size() == 1 && library->attachmentTables[0].manifest == "Hero_Attachments.xml" &&
                   library->attachmentTables[0].rows.size() == 4 && library->attachmentTables[0].rows[1].manifest == "Rider_Lance.xml" && library->attachmentTables[0].rows[1].civilization == "Chin" && library->attachmentTables[0].rows[1].bone == "Spine",
               "an attachment table is read apart from the manifests");
        if (!library || library->leaders.size() != 5)
        {
            return;
        }
        LeaderViewer viewer;
        ShowLeader(viewer, archive, library->leaders[0]);
        const auto sets = ListAttachmentSets(viewer, *library);
        expect(sets.size() == 2 && sets[0].name == "afri" && sets[1].name == "chin" && sets[1].items.size() == 2 && sets[1].items[0].file == "hat.gr2" && sets[1].items[0].bone == "dummy_helmet" && sets[1].items[1].bone == "Spine",
               "a unit's attachment sets are the rows of its table by civilization code, in name order");
        LeaderViewer piece;
        ShowLeader(piece, archive, library->leaders[1]);
        expect(ListAttachmentSets(piece, *library).empty(), "a model without a table of its name wears nothing");
        if (sets.size() != 2 || viewer.meshes.size() != 2 || viewer.pose.world.size() != 4)
        {
            return;
        }
        const auto bare  = viewer.meshPoints;
        const auto parts = viewer.parts.size();
        const auto yaw   = viewer.camera.yaw;
        WearAttachments(viewer, &sets[1]);
        expect(viewer.wornError.empty() && viewer.ownMeshes == 2 && viewer.meshes.size() == 6 && viewer.parts.size() == parts * 3 && viewer.meshPoints.size() == bare.size() * 3, "wearing a set adds its meshes after the unit's own");
        const auto& bone = viewer.pose.world[3];
        const auto& worn = viewer.meshPoints[bare.size()];
        const auto& rest = viewer.meshes[2].positions[0];
        expect((bone[12] != 0.0F || bone[13] != 0.0F || bone[14] != 0.0F) && std::abs(worn[0] - rest[0] - bone[12]) < 1e-4F && std::abs(worn[1] - rest[1] - bone[13]) < 1e-4F && std::abs(worn[2] - rest[2] - bone[14]) < 1e-4F,
               "a worn mesh stands on the bone its row names, in any letter case, in its stored shape");
        expect(std::equal(bare.begin(), bare.end(), viewer.meshPoints.begin()) && LeaderFitPoints(viewer, {}).size() == bare.size() && viewer.camera.yaw == yaw, "wearing leaves the unit's own meshes and the fit alone");
        ShowLeaderClip(viewer, library->leaders[0], 0);
        SetLeaderViewerTime(viewer, 0.5F);
        expect(viewer.meshes.size() == 6 && viewer.meshPoints.size() == bare.size() * 3, "a worn set stays on through a clip");
        WearAttachments(viewer, &sets[0]);
        expect(viewer.meshes.size() == 2 && viewer.wornError == "The archive has no entry named absent.gr2.", "an attachment that cannot be read is reported and not worn");
        WearAttachments(viewer, nullptr);
        expect(viewer.meshes.size() == 2 && viewer.wornError.empty() && viewer.parts.size() == parts, "wearing nothing leaves the unit's own meshes");
    };
    check();
    std::filesystem::remove(archive, error);
    std::filesystem::remove(root, error);
}

void testLeaderViewer(const std::filesystem::path& scratch)
{
    const auto      token = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto      root  = scratch / ("rerevved-leader-viewer-test-" + std::to_string(token));
    const auto      alone = root / "alone";
    std::error_code error;
    expect(std::filesystem::create_directory(root, error) && !error && std::filesystem::create_directory(alone, error) && !error, "create the owned viewer test directories");
    const auto leaders = root / "leaders.fpk";
    const auto strings = root / "Pregame.FPK";
    const auto lonely  = alone / "leaders.fpk";

    constexpr std::string_view manifest = "<Asset>\r\n"
                                          "<Model file=\"HERO.gr2\"/>\r\n"
                                          "<Animation file=\"packed.gr2\" name=\"Wave\"/>\r\n"
                                          "<Animation file=\"absent.gr2\" name=\"Gone\"/>\r\n"
                                          "<Animation file=\"notes.gr2\" name=\"Notes\"/>\r\n"
                                          "</Asset>\r\n";
    const auto                 packed   = synthetic_gr2::BuildDocument({ .bigEndian = true, .databaseCrc = 77 });
    const FpkArchive           input{ { { "hero.xml", bytesOf(manifest) }, { "hero.gr2", synthetic_gr2::BuildDocument().file }, { "HERO_diff.dds", plainDds(2, 2, { 200, 100, 50 }) }, { "packed.gr2", packed.file }, { "notes.gr2", bytesOf("x") } } };
    expect(writeFpkArchive(input, leaders) && writeFpkArchive(input, lonely), "write the synthetic leader archives");
    expect(writeFpkArchive({ { { "StringDatabase.gsd", synthetic_gr2::BuildStringDatabase(packed.strings, 77) }, { "trim_diff.dds", plainDds(2, 2, { 10, 20, 30 }) } } }, strings), "write the synthetic string archive beside one of them");

    const auto library = ReadLeaderLibrary(leaders);
    expect(library.has_value() && library->leaders.size() == 1, "the synthetic archive lists one leader");
    if (library && library->leaders.size() == 1)
    {
        const auto&  record = library->leaders[0];
        LeaderViewer viewer;
        ShowLeader(viewer, leaders, record);
        expect(viewer.skeleton.has_value() && viewer.modelError.empty() && viewer.fitPending && viewer.modelFile == "HERO.gr2", "the model loads by a name in another letter case");
        auto joints = LeaderJointPositions(viewer);
        expect(joints.size() == 4 && near(joints[0][0], 1.0F) && near(joints[0][1], 0.5F) && near(joints[0][2], -2.0F), "without a clip the bones stand in the stored pose");
        expect(viewer.meshes.size() == 2 && viewer.meshPoints.size() == 7 && viewer.triangleCount == 3 && viewer.meshEdges.size() == 8 && viewer.meshError.empty(), "the model's meshes load with each triangle edge listed once");
        expect(viewer.meshPoints.size() == 7 && near(viewer.meshPoints[4][0], 3.0F) && near(viewer.meshPoints[4][1], 1.5F) && near(viewer.meshPoints[4][2], -6.0F), "without a clip the mesh stands on the stored pose");
        expect(LeaderFitPoints(viewer, joints).size() == 7, "a fit frames the mesh when the model has one");
        const auto restingMesh = viewer.meshPoints;
        expect(viewer.parts.size() == 3 && viewer.parts[0].indexCount == 3 && viewer.parts[1].firstIndex == 3 && viewer.parts[1].firstVertex == 0 && viewer.parts[2].firstVertex == 4 && viewer.parts[2].indexCount == 3,
               "each triangle group and each mesh without groups is one part");
        expect(viewer.textures.size() == 2 && viewer.textures[0].name == "hero_diff.dds" && viewer.textures[0].image && viewer.textures[0].image->levels.size() == 1 && viewer.parts[0].texture == 0, "a texture is read from the archive by its material's file name in any letter case");
        expect(viewer.textures.size() == 2 && viewer.textures[1].image && viewer.textures[1].image->levels.size() == 1 && viewer.parts[1].texture == 1 && viewer.textureError.empty(), "a texture the archive lacks is read from another archive in its folder");
        expect(viewer.parts.size() == 3 && viewer.parts[2].texture == kNoModelTexture, "a mesh without a material has no texture");
        expect(viewer.textures.size() == 2 && viewer.textures[0].solidShare == 1.0F && viewer.parts[0].teamColoured, "a texture records how much of it is solid and a part takes team colour unless its material says otherwise");
        RasterTarget picture;
        ResetRasterTarget(picture, 64, 64);
        FitCamera(viewer.camera, viewer.meshPoints, 24.0F);
        RenderLeaderViewer(viewer, picture, 1.0F);
        std::size_t covered = 0;
        bool        tinted  = false;
        for (std::size_t at = 0; at < picture.rgba.size(); at += 4)
        {
            covered += picture.rgba[at + 3] == 255 ? 1 : 0;
            tinted = tinted || (picture.rgba[at + 3] == 255 && picture.rgba[at] > picture.rgba[at + 1] + 20 && picture.rgba[at + 1] > picture.rgba[at + 2] + 10);
        }
        expect(covered > 20 && covered < 64 * 64 && tinted, "the render draws the posed meshes with their textures over part of the picture");
        expect(LeaderClipDuration(viewer) == 0.0F && !viewer.playing, "without a clip nothing plays");
        AdvanceLeaderViewer(viewer, 1.0F);
        expect(viewer.time == 0.0F, "time does not move without a clip");

        ShowLeaderClip(viewer, record, 0);
        expect(viewer.clip.has_value() && viewer.clipError.empty() && viewer.clipIndex == 0 && viewer.playing && viewer.strings.has_value(), "a clip that names strings by index loads with the string archive beside the leader archive");
        expect(near(LeaderClipDuration(viewer), 2.5F), "the clip gives its duration");
        joints = LeaderJointPositions(viewer);
        expect(joints.size() == 4 && near(joints[0][0], 2.0F) && near(joints[0][1], 3.0F) && near(joints[0][2], 9.0F), "the clip poses the root at its first key");
        expect(viewer.meshPoints.size() == 7 && near(viewer.meshPoints[0][2], 9.0F) && !near(viewer.meshPoints[0][2], restingMesh[0][2]),
               "the mesh follows the bones of the clip");
        AdvanceLeaderViewer(viewer, 3.0F);
        expect(near(viewer.time, 0.5F), "playback wraps at the end of the clip");
        const auto moved = LeaderJointPositions(viewer);
        expect(moved.size() == 4 && !near(moved[0][0], joints[0][0]), "advancing moves the pose");
        viewer.playing = false;
        AdvanceLeaderViewer(viewer, 1.0F);
        expect(near(viewer.time, 0.5F), "a paused clip stays where it is");
        SetLeaderViewerTime(viewer, 1.25F);
        expect(near(viewer.time, 1.25F), "a scrub sets the time");

        ShowLeaderClip(viewer, record, 1);
        expect(!viewer.clip && viewer.clipIndex == 1 && !viewer.playing && viewer.clipError == "The archive has no entry named absent.gr2.", "a clip the archive does not hold reports its name");
        joints = LeaderJointPositions(viewer);
        expect(joints.size() == 4 && near(joints[0][0], 1.0F), "a failed clip leaves the stored pose");
        ShowLeaderClip(viewer, record, 2);
        expect(viewer.clipError == "notes.gr2: The file is not a GR2 file.", "a clip that is not GR2 reports the reader's message");
        ShowLeaderClip(viewer, record, kNoLeaderClip);
        expect(viewer.clipIndex == kNoLeaderClip && viewer.clipError.empty(), "clearing the clip returns to the stored pose");

        LeaderViewer apart;
        ShowLeader(apart, lonely, record);
        ShowLeaderClip(apart, record, 0);
        expect(apart.textureError == "The texture Trim_DIFF.dds was not found." && apart.textures.size() == 2 && !apart.textures[1].image, "a texture that no archive holds is reported once and drawn plain");
        expect(apart.skeleton.has_value() && !apart.clip && apart.clipError == "packed.gr2 names its strings by index. Its string archive, Pregame.FPK, was not found beside the leader archive.", "a clip without its string archive says what is missing");

        LeaderRecord empty;
        empty.manifest = "empty.xml";
        ShowLeader(viewer, leaders, empty);
        expect(!viewer.skeleton && viewer.modelError == "The manifest names no model." && LeaderJointPositions(viewer).empty() && viewer.meshes.empty() && viewer.meshPoints.empty() && viewer.meshEdges.empty(),
               "a manifest without a model has nothing to draw");
    }

    for (const auto& path : { leaders, strings, lonely })
    {
        std::filesystem::remove(path, error);
    }
    expect(std::filesystem::remove(alone, error) && !error && std::filesystem::remove(root, error) && !error, "remove only the named viewer test outputs and empty owned directories");
}

std::uint32_t wordAt(const std::vector<std::byte>& bytes, std::size_t at)
{
    std::uint32_t value = 0;
    for (std::size_t byte = 0; byte < 4; ++byte)
    {
        value |= std::to_integer<std::uint32_t>(bytes[at + byte]) << (byte * 8);
    }
    return value;
}

void shareRange(std::vector<std::byte>& archive, std::size_t first, std::size_t second)
{
    std::array<std::size_t, 2> records{};
    std::size_t                cursor = 14;
    for (std::size_t entry = 0; entry <= std::max(first, second); ++entry)
    {
        const auto padded = (wordAt(archive, cursor) + 3U) & ~3U;
        if (entry == first || entry == second)
        {
            records[entry == first ? 0 : 1] = cursor + 4 + padded;
        }
        cursor += 4 + padded + 16;
    }
    for (std::size_t byte = 0; byte < 8; ++byte)
    {
        archive[records[1] + 8 + byte] = archive[records[0] + 8 + byte];
    }
}

void writeFile(const std::filesystem::path& path, std::span<const std::byte> bytes)
{
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void testViewerLimits(const std::filesystem::path& scratch)
{
    const auto      token = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto      root  = scratch / ("rerevved-viewer-limits-test-" + std::to_string(token));
    const auto      crowd = root / "crowd";
    const auto      wide  = root / "wide";
    std::error_code error;
    expect(std::filesystem::create_directory(root, error) && !error && std::filesystem::create_directory(crowd, error) && !error && std::filesystem::create_directory(wide, error) && !error, "create the owned viewer limit test directories");
    const auto                 shared   = root / "shared.fpk";
    const auto                 budget   = root / "budget.fpk";
    const auto                 leaders  = crowd / "leaders.fpk";
    const auto                 odd      = wide / "leaders.fpk";
    const auto                 oddFile  = wide / std::filesystem::path(std::u8string(u8"中文.txt"));
    constexpr std::string_view manifest = "<Asset>\r\n<Model file=\"hero.gr2\"/>\r\n</Asset>\r\n";
    const auto                 gr2      = synthetic_gr2::BuildDocument().file;
    const auto                 crowded  = [&](std::vector<std::byte> second)
    {
        return FpkArchive{ { { "hero.xml", bytesOf(manifest) }, { "hero.gr2", gr2 }, { "HERO_diff.dds", plainDds(2, 2, { 200, 100, 50 }) }, { "trim_diff.dds", std::move(second) } } };
    };
    const auto       encoded  = EncodeFpkArchive(crowded(plainDds(2, 2, { 200, 100, 50 })));
    const FpkArchive distinct = crowded(plainDds(2, 2, { 10, 20, 30 }));
    expect(encoded.has_value() && writeFpkArchive(distinct, budget), "write the synthetic archives for the viewer limits");
    if (encoded)
    {
        auto bytes = *encoded;
        shareRange(bytes, 2, 3);
        writeFile(shared, bytes);
    }

    const auto sharedLibrary = ReadLeaderLibrary(shared);
    if (sharedLibrary && sharedLibrary->leaders.size() == 1)
    {
        LeaderViewer viewer;
        ShowLeader(viewer, shared, sharedLibrary->leaders[0]);
        expect(viewer.textures.size() == 2 && viewer.textures[0].image && viewer.textures[0].image == viewer.textures[1].image && viewer.textureBytes == 16, "names that share an archive range share one decode");
    }
    else
    {
        expect(false, "the archive with a shared range lists one leader");
    }

    const auto budgetLibrary = ReadLeaderLibrary(budget);
    if (budgetLibrary && budgetLibrary->leaders.size() == 1)
    {
        LeaderViewer viewer;
        ShowLeader(viewer, budget, budgetLibrary->leaders[0]);
        expect(viewer.textures.size() == 2 && viewer.textures[0].image && viewer.textures[1].image && viewer.textures[0].image != viewer.textures[1].image && viewer.textureBytes == 32 && viewer.textureError.empty(), "distinct ranges are decoded apart and both cost");
        // Two 2 by 2 textures of one level hold 16 bytes each, so a budget of exactly 32 holds both.
        viewer.textureBudget = 32;
        ShowLeader(viewer, budget, budgetLibrary->leaders[0]);
        expect(viewer.textures.size() == 2 && viewer.textures[0].image && viewer.textures[1].image && viewer.textureBytes == 32 && viewer.textureError.empty(), "the budget is charged what the textures hold, not an estimate");
        for (const std::uint64_t allowed : { 20ULL, 16ULL })
        {
            viewer.textureBudget = allowed;
            ShowLeader(viewer, budget, budgetLibrary->leaders[0]);
            expect(viewer.textures.size() == 2 && viewer.textures[0].image && !viewer.textures[1].image && viewer.textureBytes == 16 && viewer.textureError.find("memory") != std::string::npos && viewer.textureError == viewer.textures[1].error,
                   "a texture past the budget is left plain and says why");
        }
    }
    else
    {
        expect(false, "the archive for the texture budget lists one leader");
    }

    std::vector<FpkArchiveEntry> names;
    for (std::size_t index = 0; index < 100; ++index)
    {
        names.push_back({ std::format("e{:07}", index), bytesOf("x") });
    }
    std::vector<std::filesystem::path> siblings;
    for (std::size_t index = 0; index < 5; ++index)
    {
        siblings.push_back(crowd / std::format("s{}.fpk", index));
        expect(writeFpkArchive(FpkArchive{ names }, siblings.back()), "write a synthetic sibling archive");
    }
    const FpkArchive lacking{ { { "hero.xml", bytesOf(manifest) }, { "hero.gr2", gr2 }, { "HERO_diff.dds", plainDds(2, 2, { 1, 2, 3 }) } } };
    expect(writeFpkArchive(lacking, leaders) && writeFpkArchive(lacking, odd), "write the synthetic archives that lack the trim texture");
    const auto crowdLibrary = ReadLeaderLibrary(leaders);
    if (crowdLibrary && crowdLibrary->leaders.size() == 1)
    {
        LeaderViewer viewer;
        ShowLeader(viewer, leaders, crowdLibrary->leaders[0]);
        expect(viewer.siblings && viewer.siblings->size() == 5 && viewer.textureError == "The texture Trim_DIFF.dds was not found.", "every other archive in the folder is read within the budget");
        viewer.siblingBudget = 5000;
        viewer.siblings.reset();
        ShowLeader(viewer, leaders, crowdLibrary->leaders[0]);
        expect(viewer.siblings && viewer.siblings->size() == 1, "reading the other archives stops once their tables have taken the budget");
    }
    else
    {
        expect(false, "the archive in the crowded folder lists one leader");
    }

    writeFile(oddFile, bytesOf("x"));
    const auto oddLibrary = ReadLeaderLibrary(odd);
    if (oddLibrary && oddLibrary->leaders.size() == 1)
    {
        LeaderViewer viewer;
        try
        {
            ShowLeader(viewer, odd, oddLibrary->leaders[0]);
            expect(viewer.skeleton.has_value() && viewer.siblings && viewer.siblings->empty(), "a file name outside the code page is passed over while the folder is scanned");
        }
        catch (const std::exception&)
        {
            expect(false, "a file name outside the code page does not throw while the folder is scanned");
        }
    }
    else
    {
        expect(false, "the archive beside the odd file name lists one leader");
    }

    const auto units      = root / "units.fpk";
    const auto pieceNamed = [&](std::string_view model)
    {
        return bytesOf(std::format("<Asset>\r\n<Model file=\"{}\"/>\r\n</Asset>\r\n", model));
    };
    constexpr std::string_view table = "<Attachments>\r\n"
                                       "<Attachment file=\"a_piece.xml\" civ=\"CHIN\" bone=\"Dummy_Helmet\"/>\r\n"
                                       "<Attachment file=\"b_piece.xml\" civ=\"AFRI\" bone=\"Dummy_Helmet\"/>\r\n"
                                       "</Attachments>\r\n";
    const FpkArchive           unitInput{ {
        { "hero.xml", pieceNamed("hero.gr2") },
        { "hero.gr2", synthetic_gr2::BuildDocument({ .fourthBone = "Dummy_Helmet" }).file },
        { "Hero_Attachments.xml", bytesOf(table) },
        { "a_piece.xml", pieceNamed("a.gr2") },
        { "b_piece.xml", pieceNamed("b.gr2") },
        { "a.gr2", synthetic_gr2::BuildDocument({ .skinTexture = "art/A_DIFF.dds" }).file },
        { "b.gr2", synthetic_gr2::BuildDocument({ .skinTexture = "art/B_DIFF.dds" }).file },
        { "HERO_diff.dds", plainDds(2, 2, { 1, 1, 1 }) },
        { "trim_diff.dds", plainDds(2, 2, { 2, 2, 2 }) },
        { "a_diff.dds", plainDds(2, 2, { 3, 3, 3 }) },
        { "b_diff.dds", plainDds(2, 2, { 4, 4, 4 }) },
    } };
    expect(writeFpkArchive(unitInput, units), "write the synthetic unit archive with two sets");
    const auto unitLibrary = ReadLeaderLibrary(units);
    if (unitLibrary && !unitLibrary->leaders.empty())
    {
        LeaderViewer viewer;
        ShowLeader(viewer, units, unitLibrary->leaders[0]);
        viewer.textureBudget = 48;
        ShowLeader(viewer, units, unitLibrary->leaders[0]);
        const auto sets = ListAttachmentSets(viewer, *unitLibrary);
        expect(sets.size() == 2 && sets[0].name == "afri" && sets[1].name == "chin" && viewer.textureBytes == 32 && viewer.textureError.empty(), "the unit alone holds its two textures");
        if (sets.size() == 2)
        {
            for (const auto* set : { &sets[1], &sets[0], &sets[1], &sets[0] })
            {
                WearAttachments(viewer, set);
                expect(viewer.wornError.empty() && viewer.textures.size() == 3 && viewer.textureBytes == 48 && viewer.textureError.empty(), "a set that fits shows its textures after the set before it was taken off");
            }
            WearAttachments(viewer, nullptr);
            expect(viewer.textures.size() == 2 && viewer.textureBytes == 32, "wearing nothing lets the set's texture go");
        }
    }
    else
    {
        expect(false, "the unit archive lists its manifests");
    }

    for (const auto& path : { shared, budget, leaders, odd, oddFile, units })
    {
        std::filesystem::remove(path, error);
    }
    for (const auto& path : siblings)
    {
        std::filesystem::remove(path, error);
    }
    for (const auto& path : { crowd, wide, root })
    {
        expect(std::filesystem::remove(path, error) && !error, "remove only the named viewer limit test outputs and empty owned directories");
    }
}

} // namespace

std::string textOf(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
}

void testExportCommands(const std::filesystem::path& scratch)
{
    const auto      token = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto      root  = scratch / ("rerevved-asset-cli-export-test-" + std::to_string(token));
    std::error_code error;
    expect(std::filesystem::create_directory(root, error) && !error, "create the owned export test directory");
    const auto models  = root / "models.fpk";
    const auto strings = root / "strings.fpk";
    const auto packed  = synthetic_gr2::BuildDocument({ .bigEndian = true, .databaseCrc = 77 });
    expect(writeFpkArchive({ { { "packed.gr2", packed.file },
                               { "hatfirst.gr2", synthetic_gr2::BuildDocument({ .hatFirst = true }).file },
                               { "gap.gr2", synthetic_gr2::BuildDocument({ .secondGroupTriangles = 0 }).file },
                               { "twins.gr2", synthetic_gr2::BuildDocument({ .skinName = "Mat", .trimName = "Mat" }).file },
                               { "images.gr2", synthetic_gr2::BuildDocument({ .skinTexture = "Skin A.dds", .trimTexture = "Skin_A.dds" }).file },
                               { "none.gr2", synthetic_gr2::BuildDocument({ .skinName = "None" }).file },
                               { "nonefirst.gr2", synthetic_gr2::BuildDocument({ .hatFirst = true, .skinName = "None" }).file },
                               { "hero_diff.dds", plainDds(2, 1, { 200, 100, 50 }) },
                               { "notes.txt", bytesOf("x") } } },
                           models),
           "write the synthetic export archive");
    expect(writeFpkArchive({ { { "StringDatabase.gsd", synthetic_gr2::BuildStringDatabase(packed.strings, 77) } } }, strings), "write the synthetic string archive");
    const auto modelsText  = models.string();
    const auto stringsText = strings.string();
    const auto failed      = [&](std::initializer_list<std::string_view> arguments, std::string_view message)
    {
        const auto result = run(arguments);
        return result.exitCode == kContentExitFailure && result.out.empty() && result.err == std::string(message) + "\n";
    };

    const auto objPath = root / "hero.obj";
    const auto mtlPath = root / "hero.mtl";
    const auto obj     = run({ "obj", modelsText, "PACKED.gr2", stringsText, objPath.string() });
    expect(obj.exitCode == kContentExitSuccess && obj.err.empty() &&
               obj.out == "{\"entry\":\"PACKED.gr2\",\"file\":\"hero.obj\",\"materialFile\":\"hero.mtl\",\"meshCount\":2,\"vertexCount\":7,\"triangleCount\":3,"
                          "\"materials\":[{\"name\":\"Skin\",\"texture\":\"Hero_DIFF.dds\"},{\"name\":\"Trim\",\"texture\":\"Trim_DIFF.dds\"}]}\n",
           "obj reports both new files, the mesh sizes and each material's texture entry");
    const auto text = textOf(objPath);
    expect(text.starts_with("mtllib hero.mtl\no Body\nv ") && text.find("usemtl Skin\nf 1/1/1 2/2/2 3/3/3\nusemtl Trim\nf 1/1/1 3/3/3 4/4/4\no Hat\nv ") != std::string::npos, "obj writes each triangle group under its material");
    expect(text.ends_with("\nf 5 6 7\n"), "a mesh without normals and texture coordinates keeps counting vertices after the mesh before it");
    expect(text.ends_with("usemtl None\nf 5 6 7\n"), "a mesh without groups does not inherit the material before it");
    expect(textOf(mtlPath) == "newmtl Skin\nmap_Kd Hero_DIFF.png\nnewmtl Trim\nmap_Kd Trim_DIFF.png\nnewmtl None\n", "the material file names a PNG image per texture entry and an image-less material for triangles without one");

    // Hat comes first and writes no texture coordinates or normals, so Body's indices of each kind start at 1 while its positions start at 4.
    const auto hatPath = root / "hatfirst.obj";
    expect(run({ "obj", modelsText, "hatfirst.gr2", stringsText, hatPath.string() }).exitCode == kContentExitSuccess, "obj writes a model whose first mesh has no texture coordinates");
    const auto hatText = textOf(hatPath);
    expect(hatText.find("usemtl Skin\nf 4/1/1 5/2/2 6/3/3\nusemtl Trim\nf 4/1/1 6/3/3 7/4/4\n") != std::string::npos, "texture coordinate and normal indices count separately from position indices");

    const auto gapPath = root / "gap.obj";
    expect(run({ "obj", modelsText, "gap.gr2", stringsText, gapPath.string() }).exitCode == kContentExitSuccess, "obj writes a model with triangles outside every group");
    expect(textOf(gapPath).find("usemtl Skin\nf 1/1/1 2/2/2 3/3/3\nusemtl Trim\nusemtl None\nf 1/1/1 3/3/3 4/4/4\n") != std::string::npos, "a triangle outside every group is written without a material");

    const auto twinPath = root / "twins.obj";
    expect(run({ "obj", modelsText, "twins.gr2", stringsText, twinPath.string() }).exitCode == kContentExitSuccess, "obj writes a model whose materials share a name");
    expect(textOf(root / "twins.mtl").starts_with("newmtl Mat\nmap_Kd Hero_DIFF.png\nnewmtl Mat_2\nmap_Kd Trim_DIFF.png\n") && textOf(twinPath).find("usemtl Mat\nf 1/1/1 2/2/2 3/3/3\nusemtl Mat_2\nf 1/1/1 3/3/3 4/4/4\n") != std::string::npos,
           "materials with one name get distinct OBJ names");

    const auto imagesPath = root / "images.obj";
    expect(run({ "obj", modelsText, "images.gr2", stringsText, imagesPath.string() }).exitCode == kContentExitSuccess, "obj writes a model whose texture names are alike");
    expect(textOf(root / "images.mtl") == "newmtl Skin\nmap_Kd Skin_A.png\nnewmtl Trim\nmap_Kd Skin_A_2.png\nnewmtl None\n", "different texture entries get different image names");

    const auto nonePath  = root / "none.obj";
    const auto noneFirst = root / "nonefirst.obj";
    expect(run({ "obj", modelsText, "none.gr2", stringsText, nonePath.string() }).exitCode == kContentExitSuccess && run({ "obj", modelsText, "nonefirst.gr2", stringsText, noneFirst.string() }).exitCode == kContentExitSuccess,
           "obj writes models with a material called None");
    expect(textOf(root / "none.mtl") == "newmtl None\nmap_Kd Hero_DIFF.png\nnewmtl Trim\nmap_Kd Trim_DIFF.png\nnewmtl None_2\n" && textOf(nonePath).ends_with("usemtl None_2\nf 5 6 7\n"), "a material called None keeps its name and image");
    expect(textOf(root / "nonefirst.mtl") == "newmtl None\nnewmtl None_2\nmap_Kd Hero_DIFF.png\nnewmtl Trim\nmap_Kd Trim_DIFF.png\n", "a material called None is renamed when triangles without one came first");
    expect(failed({ "obj", modelsText, "packed.gr2", stringsText, objPath.string() }, "Could not create hero.obj. The destination must be a new file."), "obj never replaces a file");
    const auto otherPath = root / "other.obj";
    std::filesystem::copy_file(mtlPath, root / "other.mtl", error);
    expect(failed({ "obj", modelsText, "packed.gr2", stringsText, otherPath.string() }, "Could not create other.mtl. The destination must be a new file.") && !std::filesystem::exists(otherPath), "obj writes nothing over an existing material file");
    expect(failed({ "obj", modelsText, "notes.txt", stringsText, (root / "notes.obj").string() }, "notes.txt: The file is not a GR2 file.") && !std::filesystem::exists(root / "notes.mtl"), "a refused entry writes neither file");
    expect(run({ "obj", modelsText, "packed.gr2", stringsText }).exitCode == kContentExitUsage, "obj needs a destination");

    const auto      pngPath = root / "hero.png";
    const auto      png     = run({ "png", modelsText, "HERO_diff.dds", pngPath.string() });
    std::error_code sizeError;
    expect(png.exitCode == kContentExitSuccess && png.err.empty() && png.out == std::format("{{\"entry\":\"HERO_diff.dds\",\"file\":\"hero.png\",\"width\":2,\"height\":1,\"bytes\":{}}}\n", std::filesystem::file_size(pngPath, sizeError)) && !sizeError,
           "png reports the new file and its size");
    expect(textOf(pngPath).starts_with("\x89PNG\r\n\x1A\n"), "png writes a PNG file");
    expect(failed({ "png", modelsText, "hero_diff.dds", pngPath.string() }, "Could not create hero.png. The destination must be a new file."), "png never replaces a file");
    const auto refused = run({ "png", modelsText, "notes.txt", (root / "notes.png").string() });
    expect(refused.exitCode == kContentExitFailure && refused.out.empty() && refused.err.starts_with("notes.txt: ") && !std::filesystem::exists(root / "notes.png"), "an entry that is not DDS writes nothing");
    expect(failed({ "png", modelsText, "absent.dds", (root / "absent.png").string() }, "models.fpk has no entry named absent.dds."), "png fails by name on a missing entry");

    for (const auto& path : { models, strings, objPath, mtlPath, root / "other.mtl", pngPath, hatPath, root / "hatfirst.mtl", gapPath, root / "gap.mtl", twinPath, root / "twins.mtl", imagesPath, root / "images.mtl", nonePath, root / "none.mtl", noneFirst, root / "nonefirst.mtl" })
    {
        std::filesystem::remove(path, error);
    }
    expect(std::filesystem::remove(root, error) && !error, "remove only the named export test outputs and empty owned directory");
}

void testLibraryDuplicates(const std::filesystem::path& scratch)
{
    const auto      token = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto      root  = scratch / ("rerevved-asset-cli-duplicate-test-" + std::to_string(token));
    std::error_code error;
    expect(std::filesystem::create_directory(root, error) && !error, "create the owned duplicate test directory");
    const auto                 archive   = root / "leaders.fpk";
    constexpr std::string_view tableText = "<Attachments>\r\n<Attachment file=\"Hero_Helmet_CHIN.xml\" civ=\"CHIN\" bone=\"Dummy_Helmet\"/>\r\n</Attachments>\r\n";
    expect(writeFpkArchive({ { { "a.xml", bytesOf(kManifest) }, { "b.xml", bytesOf(kManifest) }, { "t1.xml", bytesOf(tableText) }, { "t2.xml", bytesOf(tableText) }, { "c.xml", bytesOf(kManifest) } } }, archive), "write the synthetic archive of equal manifests");
    const auto separate = ReadLeaderLibrary(archive);
    expect(separate.has_value() && separate->leaders.size() == 3 && separate->attachmentTables.size() == 2, "manifests stored apart are each read");

    // Entry b names the bytes of entry a, and t2 those of t1. A name and its padding take 8 bytes, a record 16 and
    // its length 4, and the header 14, so entry k's size and offset sit at 34 + 28k.
    std::vector<char> bytes;
    {
        std::ifstream in(archive, std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    expect(bytes.size() > 34 + 28 * 4 + 8, "the archive holds its table");
    std::copy_n(bytes.begin() + 34, 8, bytes.begin() + 34 + 28);
    std::copy_n(bytes.begin() + 34 + 28 * 2, 8, bytes.begin() + 34 + 28 * 3);
    {
        std::ofstream out(archive, std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    const auto library = ReadLeaderLibrary(archive);
    expect(library.has_value() && library->entryCount == 5 && library->leaders.size() == 3 && library->leaders[0].manifest == "a.xml" && library->leaders[1].manifest == "b.xml" && library->leaders[2].manifest == "c.xml" &&
               library->leaders[1].models.size() == 1 && library->leaders[1].models[0].file == "Hero_Model.gr2",
           "entries that name the same bytes each keep their name and the shared manifest");
    expect(library.has_value() && library->attachmentTables.size() == 2 && library->attachmentTables[0].manifest == "t1.xml" && library->attachmentTables[1].manifest == "t2.xml" && library->attachmentTables[1].rows.size() == 1 &&
               library->attachmentTables[1].rows[0].bone == "Dummy_Helmet",
           "attachment tables that name the same bytes are each found under their own name");

    std::filesystem::remove(archive, error);
    expect(std::filesystem::remove(root, error) && !error, "remove only the named duplicate test output and empty owned directory");
}

void testTableNames()
{
    const auto missing = ReadFpkTable(std::filesystem::path(u"\x3042\x3044.fpk"));
    expect(!missing && missing.error() == "\xE3\x81\x82\xE3\x81\x84.fpk is not a readable FPK archive.", "an archive named outside the code page is reported by its UTF-8 name");
}

int main(int argc, char** argv)
{
    const auto scratch = argc == 3 && std::string_view(argv[1]) == "--scratch-root"
                             ? std::filesystem::path(argv[2])
                             : std::filesystem::temp_directory_path();
    testManifestParsing();
    testManifestRejections();
    testCommands(scratch);
    testByteEscapes(scratch);
    testGr2Commands(scratch);
    testExportCommands(scratch);
    testLibraryDuplicates(scratch);
    testTableNames();
    testCamera();
    testRaster();
    testAttachments(scratch);
    testLeaderViewer(scratch);
    testViewerLimits(scratch);
    return failures == 0 ? 0 : 1;
}
