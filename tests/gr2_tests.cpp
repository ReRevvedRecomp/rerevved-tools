#include "gr2_document.h"
#include "gr2_pose.h"
#include "gr2_writer.h"
#include "oodle1.h"
#include "synthetic_gr2.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <expected>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{

using namespace rerevved::tools;
using synthetic_gr2::BuildDocument;
using synthetic_gr2::BuildRigidPiece;
using synthetic_gr2::BuildStringDatabase;
using synthetic_gr2::BuildWeightedModel;
using synthetic_gr2::DocumentOptions;
using synthetic_gr2::EncodeOodle1;
using synthetic_gr2::Get32;
using synthetic_gr2::kHeaderOffset;
using synthetic_gr2::kSectionTableOffset;
using synthetic_gr2::Put32;

int failures = 0;

void expect(bool condition, std::string_view message)
{
    if (!condition)
    {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

bool near(std::span<const float> actual, std::initializer_list<double> expected)
{
    if (actual.size() != expected.size())
    {
        return false;
    }
    std::size_t index = 0;
    for (const double value : expected)
    {
        if (std::abs(actual[index++] - value) > 1e-6)
        {
            return false;
        }
    }
    return true;
}

bool curveIs(const Gr2Curve& curve, std::string_view codec, int format, int degree, std::uint32_t dimension, std::initializer_list<double> knots, std::initializer_list<double> controls)
{
    return curve.codec == codec && curve.format == format && curve.degree == degree && curve.dimension == dimension && near(curve.knots, knots) && near(curve.controls, controls);
}

std::string_view documentError(std::span<const std::byte> bytes, const Gr2StringDatabase* strings = nullptr)
{
    const auto document = ParseGr2Document(bytes, strings);
    return document ? std::string_view("accepted") : Gr2ErrorMessage(document.error());
}

std::string_view documentError(const DocumentOptions& options)
{
    return documentError(BuildDocument(options).file);
}

void expectDocument(const Gr2Document& document, const std::string& profile)
{
    const auto check = [&](bool condition, std::string_view message)
    {
        expect(condition, profile + ": " + std::string(message));
    };
    check(document.fromFileName == "hero.max", "the source file name is read");
    check(document.skeletons.size() == 1 && document.trackGroups.size() == 1 && document.animations.size() == 1, "one skeleton, track group and animation are read");
    if (document.skeletons.size() != 1 || document.trackGroups.size() != 1 || document.animations.size() != 1)
    {
        return;
    }

    const auto& skeleton = document.skeletons[0];
    check(skeleton.name == "Hero" && skeleton.lodType == 2 && skeleton.bones.size() == 4, "the skeleton keeps its name, LOD type and bone count");
    const auto& group = document.trackGroups[0];
    check(group.name == "HeroTracks" && group.vectorTrackCount == 0 && group.textTrackCount == 0 && group.transformTracks.size() == 7, "the track group keeps its name and track counts");
    if (skeleton.bones.size() != 4 || group.transformTracks.size() != 7)
    {
        return;
    }
    const std::initializer_list<std::string_view> names{ "Root", "Spine", "Head", "Hand" };
    const std::initializer_list<std::int32_t>     parents{ -1, 0, 1, 1 };
    for (std::size_t index = 0; index < 4; ++index)
    {
        check(skeleton.bones[index].name == names.begin()[index] && skeleton.bones[index].parentIndex == parents.begin()[index], "bone names and parents are in stored order");
        check(group.transformTracks[index].name == names.begin()[index] && group.transformTracks[index].flags == static_cast<std::int32_t>(index) + 5, "track names and flags are in stored order");
    }
    const auto& head = skeleton.bones[2];
    check(head.transform.flags == 2 && near(head.transform.position, { 3.0, 0.5, -2.0 }) && near(head.transform.orientation, { 0.0, 0.0, 0.0, 1.0 }), "a bone transform keeps flags, position and orientation");
    check(near(head.transform.scaleShear, { 1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0 }), "a bone transform keeps its scale and shear matrix");
    check(near(head.inverseWorld, { 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, -3.0, 0.0, 0.0, 1.0 }), "a bone keeps its inverse world matrix");

    const auto& root  = group.transformTracks[0];
    const auto& spine = group.transformTracks[1];
    const auto& hand  = group.transformTracks[3];
    check(curveIs(root.orientation, "D4nK16uC15u", 8, 2, 4, { 0.0, 3.0 }, { 2.1579845e-05, 1.0789922e-05, -0.35354799, 0.9354164, -0.9478597, -0.1767713, -0.26516774, 5.394961e-06 }),
          "a 15 bit quaternion curve rebuilds the dropped component with its sign");
    check(curveIs(root.position, "D3K16uC16u", 11, 1, 3, { 0.0, 2.0 }, { 2.0, 3.0, 9.0, 5.0, 4.0, 11.0 }), "a 16 bit vector curve applies knot scale, control scales and offsets");
    check(curveIs(root.scaleShear, "DaIdentity", 1, 0, 9, {}, {}), "an identity curve stores no values");
    check(curveIs(spine.orientation, "D4nK8uC7u", 10, 2, 4, { 0.0, 1.0 }, { 0.00556777, 0.00556777, 0.00556777, 0.99995351, -0.86368656, -0.35076952, 0.36190504, 0.00556777 }),
          "a 7 bit quaternion curve rebuilds the dropped component with its sign");
    check(curveIs(spine.position, "D3K8uC8u", 12, 1, 3, { 0.0, 0.5, 1.5 }, { 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9.0 }), "an 8 bit vector curve reads one control row per knot");
    check(curveIs(spine.scaleShear, "DaConstant32f", 2, 0, 9, {}, { 2.0, 0.0, 0.0, 0.0, 2.0, 0.0, 0.0, 0.0, 2.0 }), "a constant array curve has one control row");
    const auto& headTrack = group.transformTracks[2];
    check(curveIs(headTrack.orientation, "D4Constant32f", 4, 0, 4, {}, { 0.0, 1.0, 0.0, 0.0 }), "a constant quaternion curve has one control row");
    check(curveIs(headTrack.position, "D3I1K8uC8u", 16, 1, 3, { 0.0, 2.0 }, { 11.0, 22.0, 33.0, 13.0, 26.0, 39.0 }), "a shared value curve drives all three components from one value");
    check(curveIs(headTrack.scaleShear, "DaK32fC32f", 0, 1, 9, { 0.0, 1.0 }, { 1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 3.0, 0.0, 0.0, 0.0, 3.0, 0.0, 0.0, 0.0, 3.0 }),
          "a keyed float curve reads its knots and one control row per knot");
    check(curveIs(hand.position, "D3Constant32f", 3, 0, 3, {}, { 7.0, 8.0, 9.0 }), "a constant vector curve has one control row");
    check(curveIs(hand.orientation, "DaK8uC8u", 7, 1, 4, { 0.0, 1.0 }, { 0.0, 1.0, 1.0, 4.0, 1.0, 2.0, 4.0, 2.0 }), "a byte array curve applies one scale and offset per component");
    check(curveIs(hand.scaleShear, "DaKeyframes32f", 0, 0, 9, {}, { 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9.0, 11.0, 12.0, 13.0, 14.0, 15.0, 16.0, 17.0, 18.0, 19.0 }),
          "a keyframe curve reads one control row per keyframe and no knots");
    const auto& jaw = group.transformTracks[4];
    check(jaw.name == "Jaw" && curveIs(jaw.orientation, "DaK16uC16u", 6, 1, 4, { 0.0, 2.0 }, { 0.0, 1.0, 1.0, 4.0, 1.0, 2.0, 4.0, 2.0 }), "a 16 bit array curve applies one scale and offset per component");
    check(curveIs(jaw.scaleShear, "D9I1K16uC16u", 12, 1, 9, { 0.0, 3.0 }, { 2.0, 0.0, 0.0, 0.0, 2.0, 0.0, 0.0, 0.0, 2.0, 3.0, 0.0, 0.0, 0.0, 3.0, 0.0, 0.0, 0.0, 3.0 }),
          "a 16 bit uniform scale curve fills the diagonal from one value");
    check(curveIs(group.transformTracks[5].scaleShear, "D9I1K8uC8u", 14, 1, 9, { 0.0, 2.0 }, { 1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 2.0, 0.0, 0.0, 0.0, 2.0, 0.0, 0.0, 0.0, 2.0 }),
          "an 8 bit uniform scale curve fills the diagonal from one value");
    check(curveIs(group.transformTracks[6].scaleShear, "D9I3K8uC8u", 15, 1, 9, { 0.0, 1.0 }, { 1.0, 0.0, 0.0, 0.0, 2.0, 0.0, 0.0, 0.0, 4.0, 2.0, 0.0, 0.0, 0.0, 4.0, 0.0, 0.0, 0.0, 7.0 }),
          "a diagonal scale curve reads one value per diagonal cell");

    const auto& animation = document.animations[0];
    check(animation.name == "Wave" && animation.duration == 2.5F && animation.timeStep == 0.125F && animation.oversampling == 1.0F, "the animation keeps its name and timing");
    check(animation.trackGroups == std::vector<std::string>{ "HeroTracks" }, "the animation names its track groups");

    check(document.meshes.size() == 2, "two meshes are read");
    if (document.meshes.size() != 2)
    {
        return;
    }
    const auto& body = document.meshes[0];
    const auto& hat  = document.meshes[1];
    check(body.name == "Body" && body.positions.size() == 4 && near(body.positions[1], { 1.0, 0.0, 0.0 }) && near(body.positions[3], { 0.0, 0.0, 1.0 }), "a mesh keeps its name and vertex positions");
    check(body.indices == std::vector<std::uint32_t>{ 0, 1, 2, 0, 2, 3 }, "16 bit indices are read");
    check(body.boneBindings == std::vector<std::string>{ "Root", "Spine" }, "a mesh names the bones it follows");
    check(body.boneWeights.size() == 4 && body.boneWeights[1] == std::array<std::uint8_t, 4>{ 128, 127, 0, 0 } && body.boneIndices[1] == std::array<std::uint8_t, 4>{ 0, 1, 0, 0 }, "vertex weights and bone indices keep their stored order");
    check(hat.name == "Hat" && hat.positions.size() == 3 && hat.indices == std::vector<std::uint32_t>{ 0, 1, 2 } && hat.boneBindings == std::vector<std::string>{ "Head" }, "32 bit indices are read");
    check(hat.boneWeights.empty() && hat.boneIndices.empty(), "a mesh without vertex weights has none");
    check(body.normals.size() == 4 && near(body.normals[2], { 0.0, 0.0, 1.0 }) && body.textureCoordinates.size() == 4 && near(body.textureCoordinates[1], { 0.5, 0.0 }) && near(body.textureCoordinates[2], { 0.0, 0.5 }),
          "a vertex keeps its normal and texture coordinate");
    check(body.materials.size() == 2 && body.materials[0].name == "Skin" && body.materials[0].textureSource == "C:\\art\\Hero\\Hero_DIFF.dds", "a material names its own texture source");
    check(body.materials.size() == 2 && body.materials[1].name == "Trim" && body.materials[1].textureSource == "art/Hero/Trim_DIFF.dds", "a material without a texture takes the first one its maps reach");
    check(body.materials.size() == 2 && Gr2FileNameOf(body.materials[0].textureSource) == "Hero_DIFF.dds" && Gr2FileNameOf(body.materials[1].textureSource) == "Trim_DIFF.dds" && Gr2FileNameOf("plain.dds") == "plain.dds",
          "a texture source ends in its file name after either slash");
    check(body.groups.size() == 2 && body.groups[0].material == 0 && body.groups[0].firstTriangle == 0 && body.groups[0].triangleCount == 1 && body.groups[1].material == 1 && body.groups[1].firstTriangle == 1 && body.groups[1].triangleCount == 1,
          "triangle groups keep their material and range");
    check(hat.normals.empty() && hat.textureCoordinates.empty() && hat.materials.empty() && hat.groups.empty(), "a mesh that stores no normals, texture coordinates, materials or groups has none");

    const auto stored = PoseGr2Skeleton(skeleton, nullptr, 0.0F, 0.0F);
    check(stored.has_value(), "the stored pose is placed");
    if (!stored)
    {
        return;
    }
    const auto skinned = SkinGr2Mesh(body, skeleton, stored->world);
    check(skinned.has_value() && skinned->size() == 4 && near((*skinned)[0], { 0.0, 0.5, -2.0 }) && near((*skinned)[2], { 1.0, 2.0, -4.0 }), "a vertex moves with the one bone that carries it");
    check(skinned.has_value() && skinned->size() == 4 && near((*skinned)[1], { 1.4980392, 0.7490196, -2.9960784 }), "a vertex shared by two bones is placed by their weights");
    const auto rigid = SkinGr2Mesh(hat, skeleton, stored->world);
    check(rigid.has_value() && rigid->size() == 3 && near((*rigid)[1], { 5.0, 1.5, -6.0 }), "a mesh without weights follows its first bone as a whole");
    auto stray            = hat;
    stray.boneBindings[0] = "Nose";
    check(SkinGr2Mesh(stray, skeleton, stored->world) == std::unexpected(Gr2Error::InvalidMesh), "a binding to a bone the skeleton lacks is refused");
    check(SkinGr2Mesh(hat, skeleton, std::span(stored->world).first(3)) == std::unexpected(Gr2Error::InvalidMesh), "one world matrix is needed per bone");
}

void testProfiles()
{
    const auto stored   = BuildDocument();
    const auto document = ParseGr2Document(stored.file);
    expect(document.has_value(), "a little-endian stored file with pointer strings parses");
    if (document)
    {
        expectDocument(*document, "stored");
    }

    const auto packed   = BuildDocument({ .bigEndian = true, .databaseCrc = 77 });
    const auto database = ParseGr2StringDatabase(BuildStringDatabase(packed.strings, 77));
    expect(database.has_value() && database->crc == 77 && database->strings == packed.strings, "a string database returns its CRC and strings in order");
    if (!database)
    {
        return;
    }
    const auto indexed = ParseGr2Document(packed.file, &*database);
    expect(indexed.has_value(), "a big-endian Oodle1 file with database strings parses");
    if (indexed)
    {
        expectDocument(*indexed, "packed");
    }

    expect(documentError(packed.file) == "The GR2 file needs a string database.", "a file that names a database is refused without one");
    auto other = *database;
    other.crc  = 78;
    expect(documentError(packed.file, &other) == "The string database does not match the GR2 file.", "a database with another CRC is refused");
    auto shorter = *database;
    shorter.strings.pop_back();
    expect(documentError(packed.file, &shorter) == "A GR2 string is unterminated or its index is out of range.", "a string index past the database is refused");
}

void testStringDatabase()
{
    const std::vector<std::string> strings{ "", "Bone", std::string(2000, 'x') };
    const auto                     database = ParseGr2StringDatabase(BuildStringDatabase(strings, 5));
    expect(database.has_value() && database->strings == strings, "empty and long database strings are kept whole");

    const auto document = ParseGr2StringDatabase(BuildDocument().file);
    expect(!document && Gr2ErrorMessage(document.error()) == "A GR2 object lacks an expected member.", "a file without a Strings member is not a database");
}

void testFileErrors()
{
    constexpr bool kLittle = false;
    constexpr bool kBig    = true;
    const auto     stored  = BuildDocument().file;
    const auto     packed  = BuildDocument({ .bigEndian = true }).file;
    const auto     patched = [](std::vector<std::byte> bytes, std::size_t offset, std::uint32_t value, bool bigEndian)
    {
        Put32(bytes, offset, value, bigEndian);
        return bytes;
    };
    constexpr std::string_view unsupported = "The GR2 file uses a version, pointer size or compression that this reader does not support.";
    constexpr std::string_view truncated   = "The GR2 file is shorter than its header describes.";

    expect(documentError(std::vector<std::byte>(kGr2MaximumFileBytes + 1)) == "The GR2 file is larger than this reader accepts.", "a file over the byte limit is refused");
    expect(documentError(std::vector<std::byte>(16)) == "The file is not a GR2 file." && documentError(std::vector<std::byte>(64)) == "The file is not a GR2 file.", "bytes without a GR2 signature are refused");
    expect(documentError(patched(stored, 0, 0x5E499BE5, kLittle)) == "The file is not a GR2 file.", "a damaged signature is refused");
    auto wide = stored;
    for (const auto [index, word] : { std::pair{ 0, 0x5E499BE5U }, std::pair{ 1, 0x141F636FU }, std::pair{ 2, 0xA9EB131EU }, std::pair{ 3, 0xC4EDBE90U } })
    {
        Put32(wide, static_cast<std::size_t>(index) * 4, word, kLittle);
    }
    expect(documentError(wide) == unsupported, "a 64 bit file is unsupported");
    expect(documentError(patched(stored, kHeaderOffset, 6, kLittle)) == unsupported, "another format version is unsupported");
    expect(documentError(patched(stored, kSectionTableOffset, 2, kLittle)) == unsupported, "a little-endian compressed section is unsupported");
    expect(documentError(patched(packed, kSectionTableOffset, 1, kBig)) == unsupported, "another compression is unsupported");
    expect(documentError(patched(packed, kSectionTableOffset, 0, kBig)) == "A GR2 section has an invalid layout.", "a stored section whose size is not its expanded size is refused");

    expect(documentError(std::span(stored).first(stored.size() - 1)) == truncated, "a file shorter than its stated size is refused");
    expect(documentError(std::span(stored).first(40)) == truncated, "a file that ends inside its header is refused");
    expect(documentError(patched(stored, kSectionTableOffset + 4, 0x7FFFFFFF, kLittle)) == truncated, "section data outside the file is refused");
    expect(documentError(patched(stored, kSectionTableOffset + 20, Get32(stored, kSectionTableOffset + 24, kLittle) + 4, kLittle)) == "A GR2 section has an invalid layout.", "a 16 bit run that starts after the byte run is refused");
    expect(documentError(patched(packed, kSectionTableOffset + 12, 5 * 1024 * 1024, kBig)) == "The GR2 file is larger than this reader accepts.", "sections that expand past the limit are refused");
    expect(documentError(patched(packed, kSectionTableOffset + 8, kOodle1HeaderBytes, kBig)) == "A GR2 section cannot be expanded.", "a section stream that ends after its header is refused");

    const auto pointerTable = Get32(stored, kSectionTableOffset + 28, kLittle);
    expect(documentError(patched(stored, pointerTable + 8, 0x7FFFFFFF, kLittle)) == "A GR2 pointer fixup is out of range.", "a fixup target outside its section is refused");
    expect(documentError(patched(stored, pointerTable + 4, 8, kLittle)) == "A GR2 pointer fixup is out of range.", "a fixup target in a ninth section is refused");
    expect(documentError(patched(stored, pointerTable, 0x7FFFFFFF, kLittle)) == "A GR2 pointer fixup is out of range.", "a fixup source outside its section is refused");
    const auto marshalledTable = Get32(packed, kSectionTableOffset + 36, kBig);
    expect(documentError(patched(packed, marshalledTable + 4, 0, kBig)) == "A GR2 marshalling fixup is invalid.", "a marshalled object before the byte run is refused");
    expect(documentError(patched(packed, marshalledTable, 20001, kBig)) == "A GR2 marshalling fixup is invalid.", "more than 20000 marshalled objects are refused");

    const auto sectionSize = Get32(stored, kSectionTableOffset + 12, kLittle);
    expect(documentError(patched(stored, kHeaderOffset + 32, sectionSize, kLittle)) == "A GR2 reference is missing or out of range.", "a root object outside its section is refused");
    expect(documentError(patched(stored, kHeaderOffset + 24, sectionSize - 4, kLittle)) == "A GR2 type definition is invalid.", "a type definition that runs off its section is refused");
}

void testDocumentErrors()
{
    expect(documentError({ .bonesMember = "Bonez" }) == "A GR2 object lacks an expected member.", "a skeleton without a Bones member is refused");
    expect(documentError({ .boneCount = kGr2MaximumBones }) != "A GR2 array is longer than this reader accepts.", "1024 bones are within the limit");
    expect(documentError({ .boneCount = kGr2MaximumBones + 1 }) == "A GR2 array is longer than this reader accepts.", "the 1025th bone is refused");
    expect(documentError({ .nullSkeletonArray = true }) == "A GR2 reference is missing or out of range.", "a counted array without a pointer is refused");
    expect(documentError({ .firstCurveHeader = "CurveDataHeader_D9I3K16uC16u" }) == "The GR2 file uses a curve format that this reader does not support.", "an unknown curve codec is unsupported");
    expect(documentError({ .firstCurveHeader = "Header_D4nK16uC15u" }) == "A GR2 curve is invalid.", "a curve type without the header member is refused");
    expect(documentError({ .nullFirstCurve = true }) == "A GR2 curve is invalid.", "a track without curve data is refused");
    expect(documentError({ .identityDimension = 3 }) == "A GR2 curve is invalid.", "an identity curve of the wrong dimension is refused");
    expect(documentError({ .keyframeDimension = 4 }) == "A GR2 curve is invalid.", "a keyframe curve of the wrong dimension is refused");
    expect(documentError({ .firstParent = 1 }) == "A GR2 skeleton has an invalid bone hierarchy.", "a parent cycle is refused");
    expect(documentError({ .firstParent = 4 }) == "A GR2 skeleton has an invalid bone hierarchy." && documentError({ .firstParent = -2 }) == "A GR2 skeleton has an invalid bone hierarchy.", "a parent index outside the skeleton is refused");
    expect(documentError({ .firstMeshIndex = 4 }) == "A GR2 mesh has an invalid vertex, index, group or bone binding layout.", "a triangle index past the vertices is refused");
    expect(documentError({ .meshIndexCount = 5 }) == "A GR2 mesh has an invalid vertex, index, group or bone binding layout.", "an index count that is not whole triangles is refused");
    expect(documentError({ .secondGroupTriangles = 2 }) == "A GR2 mesh has an invalid vertex, index, group or bone binding layout.", "a triangle group past the triangles is refused");
    const auto bare = ParseGr2Document(BuildDocument({ .meshes = false }).file);
    expect(bare.has_value() && bare->meshes.empty() && bare->skeletons.size() == 1, "a file without a Meshes member has no meshes");
    expect(documentError({ .firstPosition = std::numeric_limits<float>::quiet_NaN() }) == "A GR2 value is not a finite number.", "a NaN bone position is refused");
}

std::vector<std::byte> patternBytes(std::size_t size)
{
    std::vector<std::byte> bytes;
    std::uint32_t          state = 12345;
    while (bytes.size() < size)
    {
        state = state * 1664525U + 1013904223U;
        if ((state >> 28U) < 6)
        {
            for (const char ch : std::string_view("granny section "))
            {
                bytes.push_back(static_cast<std::byte>(ch));
            }
        }
        else
        {
            bytes.push_back(static_cast<std::byte>(state >> 24U));
        }
    }
    bytes.resize(size);
    return bytes;
}

void testOodle1()
{
    const auto data = patternBytes(6000);
    for (const bool bigEndianHeader : { false, true })
    {
        const auto encoded = EncodeOodle1(data, 2000, 4000, bigEndianHeader);
        const auto decoded = DecodeOodle1(encoded, { 2000, 4000, 6000, bigEndianHeader });
        expect(encoded.size() < data.size() && decoded.has_value() && *decoded == data, "three encoded runs decode to the source bytes");
    }
    const auto single = DecodeOodle1(EncodeOodle1(data, 0, 0, false), { 0, 0, 6000, false });
    expect(single.has_value() && *single == data, "a section with only a byte run decodes");

    // This stream was decoded to the same text by the decoder this one is derived from. Its runs end at 8 and 16,
    // and its copies include one that overlaps its own output.
    constexpr std::array<unsigned char, 66> known{ 0x00, 0xFF, 0x0F, 0x00, 0x00, 0xFF, 0x0F, 0x00, 0x41, 0x41, 0x41, 0x41, 0x00, 0xFF, 0x0F, 0x00, 0x00, 0xFF, 0x0F, 0x00, 0x41, 0x41, 0x41, 0x41, 0x00, 0xFF, 0x0F, 0x00, 0x00, 0xFF, 0x0F, 0x00, 0x41, 0x41, 0x41, 0x41, 0x01, 0x80, 0xC2, 0x14, 0xEA, 0xDA, 0x06, 0xD1, 0x50, 0x2E, 0xC3, 0xE1, 0xE7, 0x87, 0xFA, 0xA6, 0xF8, 0x45, 0x84, 0xEA, 0x62, 0x54, 0x90, 0x01, 0x84, 0x29, 0xC4, 0x52, 0xCB, 0x12 };
    constexpr std::string_view              knownText = "abcabcabcabc granny granny granny!";
    const auto                              knownOut  = DecodeOodle1(std::as_bytes(std::span(known)), { 8, 16, static_cast<std::uint32_t>(knownText.size()), false });
    expect(knownOut.has_value() && std::ranges::equal(*knownOut, std::as_bytes(std::span(knownText))), "a reference checked stream decodes to its known text");

    const auto empty = DecodeOodle1({}, { 0, 0, 0, false });
    expect(empty.has_value() && empty->empty(), "an empty section needs no stream");
    const auto truncated = DecodeOodle1(std::span(data).first(kOodle1HeaderBytes), { 0, 0, 4, false });
    expect(!truncated && Oodle1ErrorMessage(truncated.error()) == "The Oodle1 stream is shorter than its header.", "a stream that ends after its header is refused");
    const auto disordered = DecodeOodle1(data, { 8, 4, 16, false });
    expect(!disordered && Oodle1ErrorMessage(disordered.error()) == "The Oodle1 section layout is out of order.", "a 16 bit run that starts after the byte run is refused");
    const auto damaged = DecodeOodle1(std::vector<std::byte>(kOodle1HeaderBytes + 1), { 0, 0, 4, false });
    expect(!damaged && Oodle1ErrorMessage(damaged.error()) == "The Oodle1 stream is damaged.", "a stream its header cannot describe is refused");
    const auto whole = EncodeOodle1(data, 2000, 4000, true);
    const auto cut   = DecodeOodle1(std::span(whole).first(whole.size() - 8), { 2000, 4000, 6000, true });
    expect(!cut && Oodle1ErrorMessage(cut.error()) == "The Oodle1 stream is damaged.", "a stream that ends before its last bytes fails instead of ending in zeros");
}

} // namespace

Gr2Curve curveOf(std::uint8_t degree, std::uint32_t dimension, std::vector<float> knots, std::vector<float> controls)
{
    Gr2Curve curve;
    curve.degree    = degree;
    curve.dimension = dimension;
    curve.knots     = std::move(knots);
    curve.controls  = std::move(controls);
    return curve;
}

bool evaluatesTo(const Gr2Curve& curve, float time, float timeStep, std::initializer_list<double> expected)
{
    std::vector<float> values(curve.dimension);
    return EvaluateGr2Curve(curve, time, timeStep, values).has_value() && near(values, expected);
}

void testCurveEvaluation()
{
    expect(evaluatesTo(curveOf(0, 3, {}, {}), 1.0F, 0.5F, { 0.0, 0.0, 0.0 }), "a three value curve without controls is zero");
    expect(evaluatesTo(curveOf(0, 4, {}, {}), 1.0F, 0.5F, { 0.0, 0.0, 0.0, 1.0 }), "a four value curve without controls is the identity quaternion");
    expect(evaluatesTo(curveOf(0, 9, {}, {}), 1.0F, 0.5F, { 1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0 }), "a nine value curve without controls is the identity matrix");
    expect(evaluatesTo(curveOf(0, 3, {}, { 7.0F, 8.0F, 9.0F }), 5.0F, 0.5F, { 7.0, 8.0, 9.0 }), "a constant curve gives its one row at any time");

    const auto keyframes = curveOf(0, 3, {}, { 0.0F, 0.0F, 0.0F, 2.0F, 4.0F, 6.0F });
    expect(evaluatesTo(keyframes, 0.25F, 0.5F, { 1.0, 2.0, 3.0 }), "keyframe rows one time step apart are blended linearly");
    expect(evaluatesTo(keyframes, 9.0F, 0.5F, { 2.0, 4.0, 6.0 }), "a time past the last keyframe gives the last row");

    const auto linear = curveOf(1, 3, { 0.0F, 2.0F }, { 2.0F, 3.0F, 9.0F, 5.0F, 4.0F, 11.0F });
    expect(evaluatesTo(linear, 0.0F, 0.0F, { 2.0, 3.0, 9.0 }) && evaluatesTo(linear, 1.0F, 0.0F, { 3.5, 3.5, 10.0 }), "a degree 1 curve blends the two rows around the time");
    expect(evaluatesTo(curveOf(0, 1, { 0.0F, 1.0F, 2.0F }, { 5.0F, 6.0F, 7.0F }), 0.5F, 0.0F, { 6.0 }), "a degree 0 curve gives the row of the first knot past the time");
    // Knots 0, 1, 2, 3 at time 1.5 weigh rows 0, 1 and 2 by 0.125, 0.75 and 0.125.
    expect(evaluatesTo(curveOf(2, 1, { 0.0F, 1.0F, 2.0F, 3.0F }, { 0.0F, 1.0F, 4.0F, 9.0F }), 1.5F, 0.0F, { 1.25 }), "a degree 2 curve blends three rows");
    expect(evaluatesTo(curveOf(1, 4, { 0.0F, 1.0F }, { 0.0F, 0.0F, 0.0F, 1.0F, 1.0F, 0.0F, 0.0F, 0.0F }), 0.5F, 0.0F, { 0.70710678, 0.0, 0.0, 0.70710678 }), "a blended quaternion is normalized");
    // The second key is a quarter turn about Z with every sign flipped: the same rotation, so halfway is an eighth turn.
    const float quarter = 0.70710678F;
    expect(evaluatesTo(curveOf(1, 4, { 0.0F, 1.0F }, { 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, -quarter, -quarter }), 0.5F, 0.0F, { 0.0, 0.0, 0.38268343, 0.92387953 }), "quaternion keys of opposite sign blend along the shorter arc");

    std::array<float, 3> three{};
    std::array<float, 4> four{};
    expect(EvaluateGr2Curve(curveOf(3, 3, { 0.0F, 1.0F }, { 0.0F, 0.0F, 0.0F, 1.0F, 1.0F, 1.0F }), 0.5F, 0.0F, three) == std::unexpected(Gr2Error::UnsupportedCurve), "a degree 3 curve is unsupported");
    expect(EvaluateGr2Curve(curveOf(1, 3, { 0.0F }, { 0.0F, 0.0F, 0.0F, 1.0F, 1.0F, 1.0F }), 0.5F, 0.0F, three) == std::unexpected(Gr2Error::InvalidCurve), "a keyed curve needs one row per knot");
    expect(EvaluateGr2Curve(linear, 0.5F, 0.0F, four) == std::unexpected(Gr2Error::InvalidCurve), "the output must hold one value per component");
}

void testPose()
{
    const float h = 0.70710678F;
    Gr2Skeleton skeleton;
    Gr2Bone     tip;
    Gr2Bone     root;
    tip.name                = "Tip";
    tip.parentIndex         = 1;
    tip.transform.position  = { 2.0F, 0.0F, 0.0F };
    root.name               = "Root";
    root.transform.position = { 1.0F, 0.0F, 0.0F };
    for (auto* bone : { &tip, &root })
    {
        bone->transform.orientation = { 0.0F, 0.0F, 0.0F, 1.0F };
        bone->transform.scaleShear  = { 1.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 1.0F };
    }
    root.transform.orientation = { 0.0F, 0.0F, h, h };
    skeleton.bones             = { tip, root };

    const auto stored = PoseGr2Skeleton(skeleton, nullptr, 0.0F, 0.0F);
    expect(stored.has_value(), "a skeleton whose parent follows its child is posed");
    if (stored)
    {
        expect(near(stored->world[1], { 0.0, 1.0, 0.0, 0.0, -1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 1.0, 0.0, 0.0, 1.0 }), "a world matrix keeps its translation in cells 12 to 14");
        expect(near(std::span(stored->world[0]).subspan(12, 3), { 1.0, 2.0, 0.0 }), "a child is placed through its parent's rotation");
        expect(stored->tracked == std::vector<std::uint8_t>{ 0, 0 }, "no bone is tracked without a track group");
    }

    Gr2TrackGroup group;
    const auto    track = [](std::string_view name, std::vector<float> position, std::vector<float> orientation, std::vector<float> scaleShear)
    {
        Gr2TransformTrack item;
        item.name        = name;
        item.position    = curveOf(0, 3, {}, std::move(position));
        item.orientation = curveOf(0, 4, {}, std::move(orientation));
        item.scaleShear  = curveOf(0, 9, {}, std::move(scaleShear));
        return item;
    };
    group.transformTracks = { track("Ghost", {}, {}, {}), track("Root", { 1.0F, 0.0F, 0.0F }, { 0.0F, 0.0F, h, h }, { 2.0F, 0.0F, 0.0F, 0.0F, 2.0F, 0.0F, 0.0F, 0.0F, 2.0F }) };
    const auto partly     = PoseGr2Skeleton(skeleton, &group, 0.0F, 0.0F);
    expect(partly.has_value() && partly->tracked == std::vector<std::uint8_t>{ 0, 1 } && near(std::span(partly->world[0]).subspan(12, 3), { 1.0, 4.0, 0.0 }),
           "an untracked bone keeps its stored transform under a tracked parent's scale");
    group.transformTracks.push_back(track("Tip", { 0.0F, 3.0F, 0.0F }, {}, {}));
    const auto posed = PoseGr2Skeleton(skeleton, &group, 0.0F, 0.0F);
    expect(posed.has_value() && posed->tracked == std::vector<std::uint8_t>{ 1, 1 } && near(std::span(posed->world[0]).subspan(12, 3), { -5.0, 0.0, 0.0 }), "tracks replace the stored transforms of the bones they name");

    skeleton.bones[1].parentIndex = 0;
    expect(PoseGr2Skeleton(skeleton, nullptr, 0.0F, 0.0F) == std::unexpected(Gr2Error::InvalidSkeleton), "a parent cycle is refused");
    skeleton.bones[1].parentIndex = -1;
    expect(Gr2WorldTransforms(skeleton, {}) == std::unexpected(Gr2Error::InvalidSkeleton), "one local transform is needed per bone");
}

void testStoredSections()
{
    const auto packed = BuildDocument({ .bigEndian = true, .databaseCrc = 77 });
    const auto stored = StoreGr2Sections(packed.file);
    expect(stored.has_value(), "a packed file is written with stored sections");
    if (!stored)
    {
        return;
    }
    const Gr2StringDatabase database{ 77, packed.strings };
    const auto              document = ParseGr2Document(*stored, &database);
    expect(document.has_value(), "the stored file reads");
    if (document)
    {
        expectDocument(*document, "stored from packed");
    }
    bool          uncompressed = true;
    std::uint32_t expanded     = 0;
    for (std::uint32_t index = 0; index < 8; ++index)
    {
        const auto record = kSectionTableOffset + index * 44;
        uncompressed      = uncompressed && Get32(*stored, record, true) == 0 && Get32(*stored, record + 8, true) == Get32(*stored, record + 12, true);
        expanded += Get32(*stored, record + 12, true);
    }
    expect(uncompressed && expanded > 0, "every section record states no compression and its expanded size");
    expect(Get32(*stored, 0, true) == 0xB595110E && Get32(*stored, kHeaderOffset + 56, true) == 77, "byte order and the string database CRC are kept");
    expect(Get32(*stored, kHeaderOffset + 4, true) == stored->size(), "the header states the new file size");
    std::uint32_t crc = 0xFFFFFFFFU;
    for (std::size_t at = kSectionTableOffset; at < stored->size(); ++at)
    {
        crc ^= std::to_integer<std::uint32_t>((*stored)[at]);
        for (int bit = 0; bit < 8; ++bit)
        {
            crc = (crc & 1U) != 0 ? (crc >> 1U) ^ 0xEDB88320U : crc >> 1U;
        }
    }
    expect(Get32(*stored, kHeaderOffset + 8, true) == ~crc, "the header CRC covers the section table and everything after it");

    const auto again = StoreGr2Sections(*stored);
    expect(again.has_value() && *again == *stored, "storing a stored file changes nothing");
    const auto little = BuildDocument().file;
    const auto same   = StoreGr2Sections(little);
    const auto reread = same ? ParseGr2Document(*same) : std::unexpected(Gr2Error::NotGr2);
    expect(reread.has_value(), "a little-endian stored file is written and reads");
    if (reread)
    {
        expectDocument(*reread, "stored from stored");
    }
    auto damaged = packed.file;
    Put32(damaged, kSectionTableOffset + 8, kOodle1HeaderBytes, true);
    const auto refused = StoreGr2Sections(damaged);
    expect(!refused && refused.error() == Gr2Error::InvalidCompression && !StoreGr2Sections(std::vector<std::byte>(64)), "a file the reader refuses is not written");
}

void testOwnStrings()
{
    const auto              packed = BuildDocument({ .bigEndian = true, .databaseCrc = 77 });
    const Gr2StringDatabase database{ 77, packed.strings };
    const auto              own = EmbedGr2Strings(packed.file, database);
    expect(own.has_value(), "a packed file is written with its own strings");
    if (!own)
    {
        return;
    }
    expect(Get32(*own, kHeaderOffset + 56, true) == 0, "the file names no string database");
    const auto document = ParseGr2Document(*own);
    expect(document.has_value(), "the file reads without a string database");
    if (document)
    {
        expectDocument(*document, "own strings");
    }
    const auto    stored = StoreGr2Sections(packed.file);
    std::size_t   total  = 0;
    std::uint32_t slots  = 0;
    for (const auto& text : packed.strings)
    {
        total += text.size() + 1;
    }
    if (stored)
    {
        const auto grew = Get32(*own, kSectionTableOffset + 12, true) - Get32(*stored, kSectionTableOffset + 12, true);
        slots           = Get32(*own, kSectionTableOffset + 32, true) - Get32(*stored, kSectionTableOffset + 32, true);
        expect(grew > 0 && grew <= total + 3 && Get32(*own, kSectionTableOffset + 12, true) % 4 == 0, "each distinct string is added once, padded to four bytes");
    }
    expect(slots > packed.strings.size(), "every string slot gains a pointer fixup, type member names among them");
    bool ordered = true;
    for (std::uint32_t fixup = 1; fixup < Get32(*own, kSectionTableOffset + 32, true); ++fixup)
    {
        const auto table = Get32(*own, kSectionTableOffset + 28, true);
        ordered          = ordered && Get32(*own, table + (fixup - 1) * 12, true) < Get32(*own, table + fixup * 12, true);
    }
    expect(ordered, "pointer fixups stay in order of their slot");

    const auto again = EmbedGr2Strings(*own, database);
    expect(again.has_value() && *again == *own, "a file with its own strings is written unchanged");
    expect(EmbedGr2Strings(packed.file, { 78, packed.strings }) == std::unexpected(Gr2Error::StringDatabaseMismatch), "another string database is refused");
    auto shorter = database;
    shorter.strings.resize(1);
    expect(EmbedGr2Strings(packed.file, shorter) == std::unexpected(Gr2Error::InvalidString), "a string index past the database is refused");
}

void testRigidPiece()
{
    const auto         template_ = BuildRigidPiece();
    const Gr2RigidMesh square{ { { { 0, 0, 0 }, { 0, 0, 2 }, { 0, 0 } }, { { 1, 0, 0 }, { 0, 0, 2 }, { 1, 0 } }, { { 1, 1, 0 }, { 0, 0, 2 }, { 1, 1 } }, { { 0, 1, 0 }, { 0, 0, 2 }, { 0, 1 } } }, { 0, 1, 2, 0, 2, 3 } };
    const auto         piece = ReplaceGr2RigidMesh(template_.file, square, std::vector<Gr2StringChange>{ { "Dummy_Helmet", "Dummy_Weapon" } });
    expect(piece.has_value(), "a rigid piece is written with another mesh");
    if (!piece)
    {
        return;
    }
    const auto word = [&](std::uint32_t section, std::uint32_t field)
    {
        return Get32(*piece, kSectionTableOffset + section * 44 + field, false);
    };
    const auto data0 = word(0, 4);
    const auto data1 = word(1, 4);
    expect(word(1, 12) == 4 * 60 && word(1, 20) == 4 * 60 && word(1, 24) == 4 * 60, "the vertex section holds four vertices of 32 bit values");
    const std::array<float, 15> third{ 1, 1, 0, 0, 0, 1, -1, 0, 0, 0, -1, 0, 1, 1, 0 };
    bool                        vertex = true;
    for (std::size_t value = 0; value < third.size(); ++value)
    {
        vertex = vertex && std::bit_cast<float>(Get32(*piece, data1 + 2 * 60 + value * 4, false)) == third[value];
    }
    expect(vertex, "a vertex holds its position, unit normal, tangent and binormal against the texture axes, and texture coordinate");
    const auto first16 = word(0, 20);
    bool       indices = word(0, 24) - first16 == 12;
    for (std::size_t index = 0; index < square.indices.size(); ++index)
    {
        indices = indices && std::to_integer<std::uint32_t>((*piece)[data0 + first16 + index * 2]) == square.indices[index] && (*piece)[data0 + first16 + index * 2 + 1] == std::byte{ 0 };
    }
    expect(indices, "the 16 bit run holds exactly the new indices");
    expect(Get32(*piece, data0 + template_.vertexCount, false) == 4 && Get32(*piece, data0 + template_.indexCount, false) == 6 && Get32(*piece, data0 + template_.triCount, false) == 2 &&
               Get32(*piece, data0 + template_.triCount - 4, false) == 0,
           "the vertex, index and triangle counts are the new mesh's and the group starts at triangle 0");
    const std::array<float, 6> box{ 0, 0, 0, 1, 1, 0 };
    bool                       bounds = true;
    for (std::size_t value = 0; value < box.size(); ++value)
    {
        bounds = bounds && std::bit_cast<float>(Get32(*piece, data0 + template_.boxMinimum + value * 4, false)) == box[value];
    }
    expect(bounds, "the bone binding box is the positions' bounds");
    std::string name;
    for (std::uint32_t fixup = 0; fixup < word(0, 32); ++fixup)
    {
        const auto at = word(0, 28) + fixup * 12;
        if (Get32(*piece, at, false) == template_.boneName)
        {
            for (auto text = data0 + Get32(*piece, at + 8, false); (*piece)[text] != std::byte{ 0 }; ++text)
            {
                name.push_back(std::to_integer<char>((*piece)[text]));
            }
        }
    }
    expect(name == "Dummy_Weapon", "a renamed string is found through its slot's fixup");
    const auto again = ReplaceGr2RigidMesh(*piece, square);
    expect(again.has_value() && *again == *piece, "a written piece is a template for the same mesh again");

    const auto refused = [&](const std::vector<std::byte>& file, const Gr2RigidMesh& mesh, Gr2Error error)
    {
        const auto result = ReplaceGr2RigidMesh(file, mesh);
        return !result && result.error() == error;
    };
    expect(refused(BuildRigidPiece("TextureCoordinates1").file, square, Gr2Error::InvalidMesh), "a template with another vertex layout is refused");
    expect(refused(BuildRigidPiece("TextureCoordinates0", 2).file, square, Gr2Error::InvalidMesh), "a template with two meshes is refused");
    expect(refused(BuildDocument().file, square, Gr2Error::InvalidMesh), "a file that is not a rigid piece is refused");
    expect(refused(BuildDocument({ .bigEndian = true, .databaseCrc = 77 }).file, square, Gr2Error::MissingStringDatabase), "a template that names a string database is refused");
    auto bad       = square;
    bad.indices[5] = 4;
    expect(refused(template_.file, bad, Gr2Error::InvalidMesh), "an index past the vertices is refused");
    bad = square;
    bad.indices.pop_back();
    expect(refused(template_.file, bad, Gr2Error::InvalidMesh), "an index count that is not whole triangles is refused");
    bad                    = square;
    bad.vertices[0].normal = {};
    expect(refused(template_.file, bad, Gr2Error::InvalidMesh), "a vertex without a normal is refused");
    bad                         = square;
    bad.vertices[0].position[1] = std::numeric_limits<float>::infinity();
    expect(refused(template_.file, bad, Gr2Error::NonFiniteValue), "a position that is not finite is refused");

    const auto obj = ParseObjRigidMesh("# square\no Square\nv 0 0 0\nv 1 0 0\nv 1 1 0\r\nv 0 1 0\nvt 0 1\nvt 1 1\nvt 1 0 0\nvt 0 0\nvn 0 0 2\ns off\nf 1/1/1 2/2/1 3/3/1\nf 1/1/1 3/3/1 4/4/1\n");
    expect(obj.has_value() && obj->indices == square.indices && obj->vertices.size() == 4, "corners that agree share a vertex");
    expect(obj.has_value() && obj->vertices.size() == 4 && obj->vertices[2].position == square.vertices[2].position && obj->vertices[2].normal == square.vertices[2].normal && obj->vertices[2].textureCoordinate == square.vertices[2].textureCoordinate &&
               obj->vertices[3].textureCoordinate == square.vertices[3].textureCoordinate,
           "an OBJ vertex keeps its position and normal and has its V coordinate flipped");
    for (const std::string_view text : { "", "v 0 0 0\nvt 0 0\nvn 0 0 1\nf 1/1/1 1/1/1 1/1/1 1/1/1\n", "v 0 0 0\nvt 0 0\nvn 0 0 1\nf 1//1 1//1 1//1\n", "v 0 0 0\nvt 0 0\nvn 0 0 1\nf 1/1/1 1/1/1 2/1/1\n", "v 0 0\n", "v 0 0 x\n", "v 0 0 0\nvt 0 0\nvn 0 0 1\nf 1/1/1 1/1/1 0/1/1\n", "v 0 0 0\nvt 0 0\nvn 0 0 1\nf 1/1 1/1 1/1\n" })
    {
        expect(!ParseObjRigidMesh(text), "an OBJ text without whole triangles of position, texture coordinate and normal is refused: " + std::string(text));
    }
}

void testWeightedMesh()
{
    const auto model  = BuildWeightedModel();
    const auto before = ParseGr2Document(model.file);
    expect(before.has_value() && before->meshes.size() == 2, "the weighted model reads");
    if (!before || before->meshes.size() != 2)
    {
        return;
    }
    // A unit square in the XY plane facing +Z. Mesh bone 0 is String and bone 1 is Grip, the template's bindings
    // in the other order. The third corner is shared, with String's weight in the second slot.
    const Gr2WeightedMesh square{ { "String", "Grip" },
                                  { { { 0, 0, 0 }, { 0, 0, 2 }, { 0, 0 }, { 1, 0, 0, 0 }, { 255, 0, 0, 0 } },
                                    { { 1, 0, 0 }, { 0, 0, 2 }, { 1, 0 }, { 1, 0, 0, 0 }, { 255, 0, 0, 0 } },
                                    { { 1, 1, 0 }, { 0, 0, 2 }, { 1, 1 }, { 1, 0, 0, 0 }, { 55, 200, 0, 0 } },
                                    { { 0, 1, 0 }, { 0, 0, 2 }, { 0, 1 }, { 0, 0, 0, 0 }, { 255, 0, 0, 0 } } },
                                  { 0, 1, 2, 0, 2, 3 } };
    const auto            written = ReplaceGr2WeightedMesh(model.file, "Bow", square);
    expect(written.has_value(), "a weighted mesh is swapped for another");
    if (!written)
    {
        return;
    }
    const auto after = ParseGr2Document(*written);
    expect(after.has_value() && after->meshes.size() == 2, "the written model reads");
    if (!after || after->meshes.size() != 2)
    {
        return;
    }
    const auto& bow = after->meshes[0];
    expect(bow.name == "Bow" && bow.positions == std::vector<std::array<float, 3>>{ { 0, 0, 0 }, { 1, 0, 0 }, { 1, 1, 0 }, { 0, 1, 0 } } && bow.indices == std::vector<std::uint32_t>{ 0, 1, 2, 0, 2, 3 } &&
               bow.normals == std::vector<std::array<float, 3>>(4, { 0, 0, 1 }) && bow.textureCoordinates == std::vector<std::array<float, 2>>{ { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } },
           "the mesh holds the new positions, indices, unit normals and texture coordinates");
    expect(bow.boneBindings == std::vector<std::string>{ "Grip", "String" } && bow.groups.size() == 1 && bow.groups[0].firstTriangle == 0 && bow.groups[0].triangleCount == 2, "the bindings stay and the group covers the new triangles");
    using Lanes = std::vector<std::array<std::uint8_t, 4>>;
    expect(bow.boneWeights == Lanes{ { 255, 0, 0, 0 }, { 255, 0, 0, 0 }, { 200, 55, 0, 0 }, { 255, 0, 0, 0 } } && bow.boneIndices == Lanes{ { 0, 0, 0, 0 }, { 0, 0, 0, 0 }, { 1, 0, 0, 0 }, { 1, 0, 0, 0 } },
           "each vertex names template bindings, largest weight first");
    const auto& body = after->meshes[1];
    const auto& old  = before->meshes[1];
    expect(body.positions == old.positions && body.indices == old.indices && body.boneWeights == old.boneWeights && body.boneIndices == old.boneIndices && body.boneBindings == old.boneBindings,
           "the mesh after it in both runs reads as before");

    const auto word = [&](std::uint32_t field)
    {
        return Get32(*written, kSectionTableOffset + field, false);
    };
    const auto data   = word(4);
    const auto floats = [&](std::uint32_t at)
    {
        std::array<float, 6> values{};
        for (std::uint32_t value = 0; value < 6; ++value)
        {
            values[value] = std::bit_cast<float>(Get32(*written, data + at + value * 4, false));
        }
        return values;
    };
    expect(floats(model.gripBox) == std::array<float, 6>{ -10, 0, 0, -9, 1, 0 }, "a bone's box bounds the vertices weighted to it in its own space");
    expect(floats(model.stringBox) == std::array<float, 6>{ -1, 0, 0, -1, 1, 0 }, "a vertex shared by two bones counts toward both boxes");
    expect(floats(model.bodyBox) == std::array<float, 6>{ 7, 7, 7, 7, 7, 7 }, "another mesh's boxes are kept");
    bool marshalled = word(40) == 2;
    for (std::uint32_t index = 0; marshalled && index < 2; ++index)
    {
        const auto at = word(36) + index * 16;
        marshalled    = Get32(*written, at, false) == (index == 0 ? 4U : 3U) && Get32(*written, at + 4, false) == (index == 0 ? model.bowVertices : model.bodyVertices + 68);
    }
    expect(marshalled, "the swapped vertex array's marshalling count is its new length and the next array's fixup moves with it");
    const auto again = ReplaceGr2WeightedMesh(*written, "Bow", square);
    expect(again.has_value() && *again == *written, "a written model is a template for the same mesh again");

    const auto refused = [&](const std::vector<std::byte>& file, std::string_view name, const Gr2WeightedMesh& mesh, Gr2Error error)
    {
        const auto result = ReplaceGr2WeightedMesh(file, name, mesh);
        return !result && result.error() == error;
    };
    expect(refused(model.file, "Arrow", square, Gr2Error::InvalidMesh), "a mesh name the template lacks is refused");
    expect(refused(BuildRigidPiece().file, "Hat", square, Gr2Error::InvalidMesh), "a mesh without the weighted vertex layout is refused");
    expect(refused(BuildDocument().file, "Body", square, Gr2Error::InvalidMesh), "a weighted mesh of another vertex layout is refused");
    expect(refused(BuildDocument({ .bigEndian = true, .databaseCrc = 77 }).file, "Body", square, Gr2Error::MissingStringDatabase), "a template that names a string database is refused");
    auto bad  = square;
    bad.bones = { "String", "Hand" };
    expect(refused(model.file, "Bow", bad, Gr2Error::InvalidMesh), "a bone the mesh is not bound to is refused");
    bad                        = square;
    bad.vertices[2].weights[1] = 199;
    expect(refused(model.file, "Bow", bad, Gr2Error::InvalidMesh), "weights that do not sum to 255 are refused");
    bad                      = square;
    bad.vertices[0].bones[0] = 2;
    expect(refused(model.file, "Bow", bad, Gr2Error::InvalidMesh), "a weighted lane past the mesh's bones is refused");
    bad                         = square;
    bad.vertices[1].position[0] = std::numeric_limits<float>::quiet_NaN();
    expect(refused(model.file, "Bow", bad, Gr2Error::NonFiniteValue), "a position that is not finite is refused");

    const auto obj = ParseObjWeightedMesh("v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nvt 0 1\nvt 1 1\nvt 1 0\nvt 0 0\nvn 0 0 1\ng Bip01 R Hand \r\nf 1/1/1 2/2/1 3/3/1\ng String\nf 1/1/1 3/3/1 4/4/1\n");
    expect(obj.has_value() && obj->bones == std::vector<std::string>{ "Bip01 R Hand", "String" } && obj->vertices.size() == 6 && obj->indices == std::vector<std::uint16_t>{ 0, 1, 2, 3, 4, 5 },
           "each g line names a bone, spaces included, and corners in different groups do not share a vertex");
    expect(obj.has_value() && obj->vertices.size() == 6 && obj->vertices[4].position == std::array<float, 3>{ 1, 1, 0 } && obj->vertices[4].bones == std::array<std::uint8_t, 4>{ 1, 0, 0, 0 } &&
               obj->vertices[4].weights == std::array<std::uint8_t, 4>{ 255, 0, 0, 0 },
           "a face follows its group's bone as a whole");
    for (const std::string_view text : { "v 0 0 0\nvt 0 0\nvn 0 0 1\nf 1/1/1 1/1/1 1/1/1\n", "v 0 0 0\nvt 0 0\nvn 0 0 1\ng Grip\ng\nf 1/1/1 1/1/1 1/1/1\n" })
    {
        expect(!ParseObjWeightedMesh(text), "a face outside every group is refused: " + std::string(text));
    }
    const auto rigid = ParseObjRigidMesh("g Grip\nv 0 0 0\nvt 0 0\nvn 0 0 1\nf 1/1/1 1/1/1 1/1/1\ng String\nf 1/1/1 1/1/1 1/1/1\n");
    expect(rigid.has_value() && rigid->vertices.size() == 1 && rigid->indices.size() == 6, "a rigid mesh ignores groups");
}

std::vector<std::byte> withWord(std::vector<std::byte> file, std::uint32_t offset, std::uint32_t value)
{
    Put32(file, Get32(file, kSectionTableOffset + 4, false) + offset, value, false);
    return file;
}

std::vector<std::byte> repointed(std::vector<std::byte> file, std::uint32_t slot, std::uint32_t section, std::uint32_t offset)
{
    const auto table = Get32(file, kSectionTableOffset + 28, false);
    bool       found = false;
    for (std::uint32_t fixup = 0; fixup < Get32(file, kSectionTableOffset + 32, false); ++fixup)
    {
        const auto at = table + fixup * 12;
        if (Get32(file, at, false) == slot)
        {
            Put32(file, at + 4, section, false);
            Put32(file, at + 8, offset, false);
            found = true;
        }
    }
    expect(found, "the pointer to repoint has a fixup");
    return file;
}

std::vector<std::byte> withSectionsSwapped(std::vector<std::byte> file)
{
    const auto other = [](std::uint32_t section)
    {
        return section < 2 ? 1 - section : section;
    };
    for (std::uint32_t index = 0; index < 8; ++index)
    {
        const auto record = kSectionTableOffset + index * 44;
        for (std::uint32_t fixup = 0; fixup < Get32(file, record + 32, false); ++fixup)
        {
            const auto at = Get32(file, record + 28, false) + fixup * 12 + 4;
            Put32(file, at, other(Get32(file, at, false)), false);
        }
    }
    for (const std::uint32_t reference : { kHeaderOffset + 20, kHeaderOffset + 28 })
    {
        Put32(file, reference, other(Get32(file, reference, false)), false);
    }
    std::swap_ranges(file.begin() + kSectionTableOffset, file.begin() + kSectionTableOffset + 44, file.begin() + kSectionTableOffset + 44);
    return file;
}

std::vector<std::byte> withBigSection(std::vector<std::byte> file, std::uint32_t size)
{
    const auto packed = EncodeOodle1(std::vector<std::byte>(size), 0, 0, true);
    const auto record = kSectionTableOffset + 7 * 44;
    Put32(file, record, 2, true);
    Put32(file, record + 4, static_cast<std::uint32_t>(file.size()), true);
    Put32(file, record + 8, static_cast<std::uint32_t>(packed.size()), true);
    Put32(file, record + 12, size, true);
    Put32(file, record + 20, 0, true);
    Put32(file, record + 24, 0, true);
    file.insert(file.end(), packed.begin(), packed.end());
    Put32(file, kHeaderOffset + 4, static_cast<std::uint32_t>(file.size()), true);
    return file;
}

bool failsWith(const std::expected<std::vector<std::byte>, Gr2Error>& result, Gr2Error error)
{
    return !result && result.error() == error;
}

void testReaderLimits()
{
    expect(documentError({ .vectorTracks = 1 }) == "A GR2 reference is missing or out of range.", "a track group that counts vector tracks without an array is refused");
    expect(documentError({ .textTracks = 1 }) == "A GR2 reference is missing or out of range.", "a track group that counts text tracks without an array is refused");
    expect(documentError({ .vectorTracks = 1, .vectorTracksAtEnd = true }) == "A GR2 reference is missing or out of range.", "a track group whose counted array does not fit its section is refused");

    const auto cyclic = ParseGr2Document(BuildDocument({ .selfMaps = 64 }).file);
    expect(cyclic.has_value() && cyclic->materialVisits == 64, "maps that lead back to their own material are searched once");

    // Skin and Trim both reach one hub of 60 maps. The second binding finds what the first learned: 1 visit of the
    // hub and 60 of its maps, then 1 more of the hub, where a search per binding makes 122.
    const auto shared = ParseGr2Document(BuildDocument({ .hubMaps = 60 }).file);
    expect(shared.has_value() && shared->meshes.size() == 2 && shared->meshes[0].materials.size() == 2 && shared->materialVisits == 62, "bindings that reach one shared graph search it once");

    const auto packed = BuildDocument({ .bigEndian = true, .databaseCrc = 77 });
    const auto padded = [&](std::size_t extra)
    {
        const std::array<std::string_view, 18> growing{ "Hero", "HeroTracks", "Wave", "hero.max", "Body", "Hat", "Skin", "Trim", "TrimMap", "Bump", "Diffuse", "Root", "Spine", "Head", "Hand", "Jaw", "Brow", "Cheek" };
        Gr2StringDatabase                      database{ 77, packed.strings };
        for (auto& text : database.strings)
        {
            if (std::ranges::find(growing, text) != growing.end())
            {
                text.append(extra, ' ');
            }
        }
        return documentError(packed.file, &database);
    };
    expect(padded(60000) == "accepted", "long strings within the total budget are read");
    expect(padded(400000) == "The GR2 file is larger than this reader accepts.", "slots that name long strings are bounded by their total");
}

void testWriterLimits()
{
    const auto big = withBigSection(BuildDocument({ .bigEndian = true }).file, 3 * 1024 * 1024);
    expect(ParseGr2Document(big).has_value(), "a big-endian file that expands past the file limit still reads");
    expect(failsWith(StoreGr2Sections(big), Gr2Error::TooLarge), "stored sections that pass the file limit are refused");
    expect(failsWith(EmbedGr2Strings(big, {}), Gr2Error::TooLarge), "a file without a database that passes the limit once stored is refused");
}

void testRigidWriterLimits()
{
    const auto         template_ = BuildRigidPiece();
    const Gr2RigidMesh square{ { { { 0, 0, 0 }, { 0, 0, 2 }, { 0, 0 } }, { { 1, 0, 0 }, { 0, 0, 2 }, { 1, 0 } }, { { 1, 1, 0 }, { 0, 0, 2 }, { 1, 1 } }, { { 0, 1, 0 }, { 0, 0, 2 }, { 0, 1 } } }, { 0, 1, 2, 0, 2, 3 } };
    const Gr2RigidMesh triangle{ { { { 0, 0, 0 }, { 0, 0, 2 }, { 0, 0 } }, { { 1, 0, 0 }, { 0, 0, 2 }, { 1, 0 } }, { { 1, 1, 0 }, { 0, 0, 2 }, { 1, 1 } } }, { 0, 1, 2 } };

    const auto small = ReplaceGr2RigidMesh(template_.file, triangle);
    const auto again = small ? ReplaceGr2RigidMesh(*small, triangle) : std::unexpected(Gr2Error::InvalidMesh);
    expect(small.has_value() && again.has_value() && *again == *small, "a piece with one triangle is a template for itself");

    const auto bigTemplate = BuildRigidPiece("TextureCoordinates0", 1, true);
    const auto bigPiece    = ReplaceGr2RigidMesh(bigTemplate.file, square);
    const auto bigAgain    = bigPiece ? ReplaceGr2RigidMesh(*bigPiece, square) : std::unexpected(Gr2Error::InvalidMesh);
    expect(bigPiece.has_value() && bigAgain.has_value() && *bigAgain == *bigPiece, "a big-endian piece is written without a marshalling fixup its vertices no longer fit");

    const auto swapped = withSectionsSwapped(template_.file);
    expect(ReplaceGr2RigidMesh(swapped, square).has_value(), "a template whose vertices are in section 0 is written when nothing is renamed");
    expect(failsWith(ReplaceGr2RigidMesh(swapped, square, std::vector<Gr2StringChange>{ { "Dummy_Helmet", "Dummy_Weapon" } }), Gr2Error::InvalidMesh), "a rename in a template whose vertices are in section 0 is refused");

    const auto sectionSize = Get32(template_.file, kSectionTableOffset + 12, false);
    const auto indexStart  = Get32(template_.file, kSectionTableOffset + 20, false);
    expect(failsWith(ReplaceGr2RigidMesh(repointed(template_.file, template_.groupsPointer, 0, sectionSize - 2), square), Gr2Error::InvalidMesh), "a triangle group that runs past its section is refused");
    expect(failsWith(ReplaceGr2RigidMesh(repointed(template_.file, template_.groupsPointer, 0, indexStart), square), Gr2Error::InvalidMesh), "a triangle group inside the replaced indices is refused");
    expect(failsWith(ReplaceGr2RigidMesh(repointed(template_.file, template_.bindingsPointer, 0, indexStart), square), Gr2Error::InvalidMesh), "a bone binding inside the replaced indices is refused");
    expect(failsWith(ReplaceGr2RigidMesh(repointed(template_.file, template_.groupsPointer, 0, sectionSize - 1), square, std::vector<Gr2StringChange>{ { "Dummy_Helmet", "Dummy_Weapon" } }), Gr2Error::InvalidMesh),
           "a triangle group that starts at the last byte cannot be written over the text a rename added");
    expect(failsWith(ReplaceGr2RigidMesh(BuildRigidPiece("TextureCoordinates0", 1, false, true).file, triangle), Gr2Error::InvalidMesh), "a referenced value after the indices is not taken for padding");
}

void testWeightedWriterLimits()
{
    const auto            model = BuildWeightedModel();
    const Gr2WeightedMesh square{ { "String", "Grip" },
                                  { { { 0, 0, 0 }, { 0, 0, 2 }, { 0, 0 }, { 1, 0, 0, 0 }, { 255, 0, 0, 0 } },
                                    { { 1, 0, 0 }, { 0, 0, 2 }, { 1, 0 }, { 1, 0, 0, 0 }, { 255, 0, 0, 0 } },
                                    { { 1, 1, 0 }, { 0, 0, 2 }, { 1, 1 }, { 1, 0, 0, 0 }, { 55, 200, 0, 0 } },
                                    { { 0, 1, 0 }, { 0, 0, 2 }, { 0, 1 }, { 0, 0, 0, 0 }, { 255, 0, 0, 0 } } },
                                  { 0, 1, 2, 0, 2, 3 } };
    expect(ReplaceGr2WeightedMesh(model.file, "Bow", square).has_value(), "the weighted template is written");
    const auto sectionSize = Get32(model.file, kSectionTableOffset + 12, false);
    expect(failsWith(ReplaceGr2WeightedMesh(repointed(model.file, model.bowGroups, 0, sectionSize - 2), "Bow", square), Gr2Error::InvalidMesh), "a triangle group that runs past its section is refused");
    expect(failsWith(ReplaceGr2WeightedMesh(repointed(model.file, model.bowGroups, 0, model.bowVertices), "Bow", square), Gr2Error::InvalidMesh), "a triangle group at the start of the replaced vertices is refused");
    expect(failsWith(ReplaceGr2WeightedMesh(withWord(model.file, model.bowVertexCount, 0), "Bow", square), Gr2Error::InvalidMesh), "a template mesh without vertices is refused");
    expect(failsWith(ReplaceGr2WeightedMesh(withWord(model.file, model.bowIndexCount, 0), "Bow", square), Gr2Error::InvalidMesh), "a template mesh without indices is refused");
}

int main()
{
    testReaderLimits();
    testWriterLimits();
    testRigidWriterLimits();
    testWeightedWriterLimits();
    testWeightedMesh();
    testRigidPiece();
    testProfiles();
    testStoredSections();
    testOwnStrings();
    testStringDatabase();
    testFileErrors();
    testDocumentErrors();
    testOodle1();
    testCurveEvaluation();
    testPose();
    return failures == 0 ? 0 : 1;
}
