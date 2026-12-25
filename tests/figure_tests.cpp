#include "asset_manifest.h"
#include "cli/content_commands.h"
#include "core/figure_math.h"
#include "core/gr2_image.h"
#include "figure_gr2.h"
#include "figure_model.h"
#include "gr2_document.h"
#include "gr2_pose.h"
#include "leader_figure.h"
#include "leader_library.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <limits>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <stb_image_write.h>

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

bool near(double actual, double expected, double tolerance = 1e-4)
{
    return std::abs(actual - expected) <= tolerance;
}

bool nearAll(std::span<const float> actual, std::initializer_list<double> expected, double tolerance = 1e-4)
{
    if (actual.size() != expected.size())
    {
        return false;
    }
    std::size_t index = 0;
    for (const double value : expected)
    {
        if (!near(actual[index++], value, tolerance))
        {
            return false;
        }
    }
    return true;
}

// ---- A synthetic glTF binary: a three joint armature with a two primitive mesh, built here from numbers only. ----

class GlbBuilder
{
public:
    int AddView(const void* data, std::size_t size, int component, std::size_t count, std::string_view type, std::string_view limits = {}, std::string_view viewExtra = {})
    {
        while (bin.size() % 4 != 0)
        {
            bin.push_back(std::byte{ 0 });
        }
        views += std::format("{}{{\"buffer\":0,\"byteOffset\":{},\"byteLength\":{}{}}}", views.empty() ? "" : ",", bin.size(), size, viewExtra);
        const auto* bytes = static_cast<const std::byte*>(data);
        bin.insert(bin.end(), bytes, bytes + size);
        accessors += std::format("{}{{\"bufferView\":{},\"componentType\":{},\"count\":{},\"type\":\"{}\"{}}}", accessors.empty() ? "" : ",", viewCount++, component, count, type, limits);
        return accessorCount++;
    }

    int Floats(std::span<const float> values, std::size_t count, std::string_view type, std::string_view limits = {}, std::string_view viewExtra = {})
    {
        return AddView(values.data(), values.size_bytes(), 5126, count, type, limits, viewExtra);
    }

    // An accessor written as given, with no data behind it.
    int AddRaw(std::string_view accessor)
    {
        accessors += std::format("{}{}", accessors.empty() ? "" : ",", accessor);
        return accessorCount++;
    }

    int Indices(std::span<const std::uint16_t> values)
    {
        return AddView(values.data(), values.size_bytes(), 5123, values.size(), "SCALAR");
    }

    int Joints(std::span<const std::uint8_t> values, std::size_t count)
    {
        return AddView(values.data(), values.size_bytes(), 5121, count, "VEC4");
    }

    std::vector<std::byte> Finish(const std::string& nodes, const std::string& skin, const std::string& meshes, const std::string& materials, const std::string& animations = {})
    {
        const std::string      json = std::format("{{\"asset\":{{\"version\":\"2.0\"}},\"scene\":0,\"scenes\":[{{\"nodes\":[0,4]}}],\"nodes\":[{}],\"skins\":[{}],\"meshes\":[{}],\"materials\":[{}],"
                                                  "\"buffers\":[{{\"byteLength\":{}}}],\"bufferViews\":[{}],\"accessors\":[{}]{}}}",
                                                  nodes,
                                                  skin,
                                                  meshes,
                                                  materials,
                                                  (bin.size() + 3) / 4 * 4,
                                                  views,
                                                  accessors,
                                                  animations);
        std::vector<std::byte> jsonBytes(json.size());
        std::memcpy(jsonBytes.data(), json.data(), json.size());
        while (jsonBytes.size() % 4 != 0)
        {
            jsonBytes.push_back(static_cast<std::byte>(' '));
        }
        while (bin.size() % 4 != 0)
        {
            bin.push_back(std::byte{ 0 });
        }
        std::vector<std::byte> glb;
        const auto             put = [&glb](std::uint32_t value)
        {
            for (int shift = 0; shift < 32; shift += 8)
            {
                glb.push_back(static_cast<std::byte>((value >> shift) & 0xFFU));
            }
        };
        put(0x46546C67);
        put(2);
        put(static_cast<std::uint32_t>(12 + 8 + jsonBytes.size() + 8 + bin.size()));
        put(static_cast<std::uint32_t>(jsonBytes.size()));
        put(0x4E4F534A);
        glb.insert(glb.end(), jsonBytes.begin(), jsonBytes.end());
        put(static_cast<std::uint32_t>(bin.size()));
        put(0x004E4942);
        glb.insert(glb.end(), bin.begin(), bin.end());
        return glb;
    }

private:
    std::vector<std::byte> bin;
    std::string            views;
    std::string            accessors;
    int                    viewCount     = 0;
    int                    accessorCount = 0;
};

struct GlbOptions
{
    // The eye primitive reads the skin primitive's vertex accessors.
    bool shared = false;
    // The body node has no skin.
    bool skinless = false;
    // The head's inverse bind matrix is the identity.
    bool badInverse = false;
    // The head is mirrored along X.
    bool mirrored = false;
    // JOINTS_0 holds floats.
    bool floatJoints = false;
    // The skin primitive has a nonzero WEIGHTS_2 set.
    bool extraWeights = false;
    // The skin primitive has a WEIGHTS_1 accessor with no data behind it and a huge count.
    bool emptyAccessor = false;
    // The normals are a sparse accessor.
    bool sparse = false;
    // The eye positions sit in a buffer view whose stride makes the range arithmetic wrap.
    bool hugeStride = false;
    // The head's inverse bind matrix is not a number.
    bool nanInverse = false;
    // The head's inverse bind matrix holds an infinity.
    bool infInverse = false;
    // One animation, "Wave", moves the head: five translation keys and three rotation keys from 0.5 seconds.
    bool animated = false;
    // The rotation channel of the animation uses STEP interpolation.
    bool stepRotation = false;
    // Both channels of the animation use CUBICSPLINE.
    bool cubic = false;
};

// The head, node 3, turns about Z by 12 degrees per rotation key and moves along (0.05, 0, 0.01 * key squared) per
// translation key, both at the same pace.
std::string makeAnimation(GlbBuilder& glb, const GlbOptions& options)
{
    const std::array<float, 5> translationTimes{ 0.5F, 0.6F, 0.7F, 0.8F, 0.9F };
    const std::array<float, 3> rotationTimes{ 0.5F, 0.7F, 0.9F };
    std::vector<float>         translations;
    std::vector<float>         rotations;
    // A CUBICSPLINE key is an in tangent, a value and an out tangent.
    const auto repeat = [&](std::vector<float>& values, std::initializer_list<float> key)
    {
        for (int copy = 0; copy < (options.cubic ? 3 : 1); ++copy)
        {
            values.insert(values.end(), key);
        }
    };
    for (int key = 0; key < 5; ++key)
    {
        repeat(translations, { 0.05F * static_cast<float>(key), 1.0F, 0.01F * static_cast<float>(key * key) });
    }
    for (int key = 0; key < 3; ++key)
    {
        const float half = static_cast<float>(key) * 12.0F * 3.14159265F / 180.0F / 2.0F;
        repeat(rotations, { 0.0F, 0.0F, std::sin(half), std::cos(half) });
    }
    const auto  translationInput  = glb.Floats(translationTimes, 5, "SCALAR", ",\"min\":[0.5],\"max\":[0.9]");
    const auto  translationOutput = glb.Floats(translations, options.cubic ? 15 : 5, "VEC3");
    const auto  rotationInput     = glb.Floats(rotationTimes, 3, "SCALAR", ",\"min\":[0.5],\"max\":[0.9]");
    const auto  rotationOutput    = glb.Floats(rotations, options.cubic ? 9 : 3, "VEC4");
    const char* rotationMode      = options.cubic ? "CUBICSPLINE" : options.stepRotation ? "STEP"
                                                                                         : "LINEAR";
    return std::format(",\"animations\":[{{\"name\":\"Wave\",\"samplers\":[{{\"input\":{},\"output\":{},\"interpolation\":\"{}\"}},{{\"input\":{},\"output\":{},\"interpolation\":\"{}\"}}],"
                       "\"channels\":[{{\"sampler\":0,\"target\":{{\"node\":3,\"path\":\"translation\"}}}},{{\"sampler\":1,\"target\":{{\"node\":3,\"path\":\"rotation\"}}}}]}}]",
                       translationInput,
                       translationOutput,
                       options.cubic ? "CUBICSPLINE" : "LINEAR",
                       rotationInput,
                       rotationOutput,
                       rotationMode);
}

std::vector<std::byte> makeGlb(const GlbOptions& options = {})
{
    GlbBuilder                         glb;
    const std::array<float, 12>        positions{ -1, 0, 0, 1, 0, 0, 1, 2, 0, -1, 2, 0 };
    const std::array<float, 12>        normals{ 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1 };
    const std::array<float, 8>         uvs{ 0, 1, 1, 1, 1, 0, 0, 0 };
    const std::array<std::uint8_t, 16> joints{ 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0 };
    const std::array<float, 16>        weights{ 1, 0, 0, 0, 1, 0, 0, 0, 0.25F, 0.75F, 0, 0, 1, 0, 0, 0 };
    const std::array<std::uint16_t, 6> skinIndices{ 0, 1, 2, 0, 2, 3 };
    const auto                         positionsA = glb.Floats(positions, 4, "VEC3", ",\"min\":[-1,0,0],\"max\":[1,2,0]");
    const auto                         normalsA   = glb.Floats(normals, 4, "VEC3", options.sparse ? ",\"sparse\":{\"count\":1,\"indices\":{\"bufferView\":0,\"componentType\":5123},\"values\":{\"bufferView\":0}}" : "");
    const auto                         uvsA       = glb.Floats(uvs, 4, "VEC2");
    const std::array<float, 16>        floatJoints{ 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0 };
    const auto                         jointsA    = options.floatJoints ? glb.Floats(floatJoints, 4, "VEC4") : glb.Joints(joints, 4);
    const auto                         weightsA   = glb.Floats(weights, 4, "VEC4");
    const auto                         indicesA   = glb.Indices(skinIndices);
    int                                positionsB = positionsA;
    int                                normalsB   = normalsA;
    int                                uvsB       = uvsA;
    int                                jointsB    = jointsA;
    int                                weightsB   = weightsA;
    int                                indicesB   = 0;
    if (options.shared)
    {
        const std::array<std::uint16_t, 3> eyeIndices{ 1, 2, 3 };
        indicesB = glb.Indices(eyeIndices);
    }
    else
    {
        const std::array<float, 9>         eyePositions{ 0, 0.5F, 0.1F, 0.5F, 0.5F, 0.1F, 0, 1, 0.1F };
        const std::array<float, 9>         eyeNormals{ 0, 0, 1, 0, 0, 1, 0, 0, 1 };
        const std::array<float, 6>         eyeUvs{ 0, 1, 1, 1, 0, 0 };
        const std::array<std::uint8_t, 12> eyeJoints{ 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 };
        const std::array<float, 12>        eyeWeights{ 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 };
        const std::array<std::uint16_t, 3> eyeIndices{ 0, 1, 2 };
        positionsB = glb.Floats(eyePositions, 3, "VEC3", ",\"min\":[0,0.5,0.1],\"max\":[0.5,1,0.1]", options.hugeStride ? ",\"byteStride\":9223372036854775808" : "");
        normalsB   = glb.Floats(eyeNormals, 3, "VEC3");
        uvsB       = glb.Floats(eyeUvs, 3, "VEC2");
        jointsB    = glb.Joints(eyeJoints, 3);
        weightsB   = glb.Floats(eyeWeights, 3, "VEC4");
        indicesB   = glb.Indices(eyeIndices);
    }
    // Column major, so the translation sits in the last column.
    std::array<float, 32> inverse{ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -1, 0, 1, options.mirrored ? -1.0F : 1.0F, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, options.infInverse ? std::numeric_limits<float>::infinity() : options.nanInverse ? std::numeric_limits<float>::quiet_NaN()
                                                                                                                                                                                                                   : options.badInverse   ? 0.0F
                                                                                                                                                                                                                                          : -2.0F,
                                   0,
                                   1 };
    const auto            inverseAccessor = glb.Floats(inverse, 2, "MAT4");
    std::string           extraAttributes;
    if (options.extraWeights)
    {
        const std::array<float, 16> more{ 0, 0, 0, 0, 0, 0, 0, 0, 0.5F, 0, 0, 0, 0, 0, 0, 0 };
        extraAttributes = std::format(",\"WEIGHTS_2\":{}", glb.Floats(more, 4, "VEC4"));
    }
    if (options.emptyAccessor)
    {
        extraAttributes += std::format(",\"WEIGHTS_1\":{}", glb.AddRaw("{\"componentType\":5126,\"count\":4000000000,\"type\":\"VEC4\"}"));
    }

    const std::string nodes = std::format("{{\"name\":\"GrannyRootBone\",\"children\":[1,2]}},{{\"name\":\"Spine\",\"translation\":[0,1,0],\"children\":[3]}},"
                                          "{{\"name\":\"Bone_Camera01\",\"translation\":[2,1,0]}},{{\"name\":\"Head\",\"translation\":[0,1,0]{}}},{{\"name\":\"Body\",\"mesh\":0{}}}",
                                          options.mirrored ? ",\"scale\":[-1,1,1]" : "",
                                          options.skinless ? "" : ",\"skin\":0");
    const std::string skin  = std::format("{{\"joints\":[1,3],\"skeleton\":0,\"inverseBindMatrices\":{}}}", inverseAccessor);
    const std::string mesh  = std::format("{{\"name\":\"Body\",\"primitives\":["
                                          "{{\"attributes\":{{\"POSITION\":{},\"NORMAL\":{},\"TEXCOORD_0\":{},\"JOINTS_0\":{},\"WEIGHTS_0\":{}{}}},\"indices\":{},\"material\":0}},"
                                          "{{\"attributes\":{{\"POSITION\":{},\"NORMAL\":{},\"TEXCOORD_0\":{},\"JOINTS_0\":{},\"WEIGHTS_0\":{}}},\"indices\":{},\"material\":1}}]}}",
                                          positionsA,
                                          normalsA,
                                          uvsA,
                                          jointsA,
                                          weightsA,
                                          extraAttributes,
                                          indicesA,
                                          positionsB,
                                          normalsB,
                                          uvsB,
                                          jointsB,
                                          weightsB,
                                          indicesB);
    return glb.Finish(nodes, skin, mesh, "{\"name\":\"Skin\"},{\"name\":\"Eye\"}", options.animated ? makeAnimation(glb, options) : std::string());
}

FigureGr2Request makeRequest(double scale = 1.0)
{
    FigureGr2Request request;
    request.sourceName = "figure.glb";
    request.scale      = scale;
    request.materials.push_back({ "Skin", FigureTechnique::Skin, { "skin_diff.dds", "skin_norm.dds", "sss.dds", "sref.dds", "rim.dds", "" } });
    request.materials.push_back({ "Eye", FigureTechnique::EyeOverlay, { "", "eye_norm.dds", "", "", "", "eye_env.dds" } });
    return request;
}

bool contains(std::span<const std::byte> bytes, std::string_view text)
{
    return std::search(bytes.begin(), bytes.end(), reinterpret_cast<const std::byte*>(text.data()), reinterpret_cast<const std::byte*>(text.data()) + text.size()) != bytes.end();
}

// ---- Reading ----

void testReader()
{
    const auto figure = ReadGltfFigure(makeGlb());
    expect(figure.has_value(), "the synthetic glTF binary reads");
    if (!figure)
    {
        std::cerr << figure.error() << '\n';
        return;
    }
    expect(figure->meshName == "Body", "the mesh name is read");
    expect(figure->bones.size() == 4 && figure->bones[0].name == "GrannyRootBone" && figure->bones[1].name == "Spine" && figure->bones[2].name == "Head" && figure->bones[3].name == "Bone_Camera01",
           "armature nodes become bones, parents first");
    expect(figure->bones[0].parent == -1 && figure->bones[1].parent == 0 && figure->bones[2].parent == 1 && figure->bones[3].parent == 0, "bone parents follow the scene");
    expect(!figure->bones[0].inverseBind && figure->bones[1].inverseBind && figure->bones[2].inverseBind && !figure->bones[3].inverseBind, "only skin joints carry an inverse bind matrix");
    expect(near(figure->bones[2].world[13], 2.0), "a bone's world matrix includes its ancestors");
    expect(figure->vertices.size() == 7 && figure->groups.size() == 2, "separate accessors are concatenated into one vertex array");
    expect(figure->groups[0].material == "Skin" && figure->groups[1].material == "Eye" && figure->groups[1].indices == std::vector<std::uint32_t>({ 4, 5, 6 }), "the second primitive indexes after the first");
    expect(figure->vertices[2].joints[0] == 1 && figure->vertices[2].joints[1] == 2, "joint indices become bone indices");

    const auto shared = ReadGltfFigure(makeGlb({ .shared = true }));
    expect(shared && shared->vertices.size() == 4 && shared->groups[1].indices == std::vector<std::uint32_t>({ 1, 2, 3 }), "primitives that share vertex accessors share one vertex array");

    const auto skinless = ReadGltfFigure(makeGlb({ .skinless = true }));
    expect(!skinless && skinless.error().find("without a skin") != std::string::npos, "a mesh without a skin is refused");
    const auto posed = ReadGltfFigure(makeGlb({ .badInverse = true }));
    expect(!posed && posed.error().find("rest pose") != std::string::npos && posed.error().find("'Head'") != std::string::npos, "an inverse bind matrix that disagrees with the armature is refused by name");
    const std::vector<std::byte> junk(64, std::byte{ 7 });
    const auto                   notGlb = ReadGltfFigure(junk);
    expect(!notGlb && notGlb.error().find("not a glTF binary") != std::string::npos, "a file that is not a glTF binary is refused");
    const auto glb       = makeGlb();
    const auto truncated = ReadGltfFigure(std::span(glb).first(glb.size() / 2));
    expect(!truncated, "a truncated glTF binary is refused");
    const auto refused = [](const GlbOptions& options, std::string_view text, std::string_view message)
    {
        const auto result = ReadGltfFigure(makeGlb(options));
        expect(!result && result.error().find(text) != std::string::npos, message);
        if (result)
        {
            std::cerr << "the model read\n";
        }
        else if (result.error().find(text) == std::string::npos)
        {
            std::cerr << "got: " << result.error() << '\n';
        }
    };

    refused({ .floatJoints = true }, "unsupported component type", "float JOINTS_0 is refused");
    refused({ .extraWeights = true }, "more than 4 influences", "a nonzero WEIGHTS_2 set is refused");
    refused({ .emptyAccessor = true }, "no buffer view", "an accessor with no data behind it is refused before anything iterates its count");
    refused({ .sparse = true }, "sparse", "a sparse accessor is refused");
    refused({ .hugeStride = true }, "outside", "a stride that wraps the range arithmetic is refused");
    refused({ .nanInverse = true }, "does not match its transform", "an inverse bind matrix that is not a number is refused");
    refused({ .infInverse = true }, "does not match its transform", "an inverse bind matrix with an infinity is refused");
}

// ---- Writing ----

void testWriter()
{
    const auto figure = ReadGltfFigure(makeGlb());
    if (!figure)
    {
        expect(false, "the writer test model reads");
        return;
    }
    const auto built = BuildFigureGr2(*figure, makeRequest(2.0));
    expect(built.has_value(), "the model builds");
    if (!built)
    {
        std::cerr << built.error() << '\n';
        return;
    }
    expect(built->addedBones == std::vector<std::string>({ "LeaderHead_POINT", "Target_PushByLeader", "_EYE_TARGET" }), "the missing convention bones are added and reported");
    expect(built->boneCount == 7 && built->bindingCount == 2, "bone and binding counts");

    const auto document = ParseGr2Document(built->bytes);
    expect(document.has_value(), "Tools' own reader parses the written model");
    if (!document)
    {
        std::cerr << Gr2ErrorMessage(document.error()) << '\n';
        return;
    }
    expect(document->fromFileName == "figure.glb", "the source name is stored");
    expect(document->skeletons.size() == 1 && document->skeletons[0].name == "GrannyRootBone" && document->skeletons[0].lodType == 1, "one skeleton named for the root bone");
    const auto&                           skeleton = document->skeletons[0];
    const std::array<std::string_view, 7> order{ "GrannyRootBone", "Bone_Camera01", "LeaderHead_POINT", "Target_PushByLeader", "_EYE_TARGET", "Spine", "Head" };
    bool                                  ordered = skeleton.bones.size() == order.size();
    for (std::size_t index = 0; ordered && index < order.size(); ++index)
    {
        ordered = skeleton.bones[index].name == order[index];
    }
    expect(ordered, "the root comes first, then the convention bones, then the artist's bones");
    const std::array<std::int32_t, 7> parents{ -1, 0, 0, 0, 0, 0, 5 };
    for (std::size_t index = 0; index < parents.size() && index < skeleton.bones.size(); ++index)
    {
        expect(skeleton.bones[index].parentIndex == parents[index], std::format("parent of bone {}", index));
    }
    const auto& root = skeleton.bones[0].transform;
    expect(root.flags == 2 && nearAll(root.orientation, { 0, 0, 0.70710678, 0.70710678 }), "the root bone carries the skeleton-to-mesh turn");
    const auto& spine = skeleton.bones[5];
    expect(nearAll(spine.transform.position, { 0, 0, 2 }) && spine.transform.flags == 1, "the artist's up axis becomes Z, times the scale, in the bone's local position");
    expect(nearAll(skeleton.bones[6].transform.position, { 0, 0, 2 }), "a child's local position is relative to its parent");
    expect(nearAll(skeleton.bones[1].transform.position, { 4, 0, 2 }), "a convention bone present in the model keeps its place");
    expect(skeleton.bones[2].transform.flags == 3 && nearAll(skeleton.bones[2].transform.position, { 3.5884857, -36.88689, 31.019962 }), "an added convention bone has the typed values");
    expect(skeleton.bones[4].transform.flags == 7 && near(skeleton.bones[4].transform.scaleShear[0], 2.2384), "the eye target carries its scale");
    // The inverse world is the inverse of the mesh space bind world, in row vector layout.
    const std::array<float, 3> spineTranslation{ spine.inverseWorld[12], spine.inverseWorld[13], spine.inverseWorld[14] };
    expect(nearAll(spineTranslation, { 0, 0, -2 }) && near(spine.inverseWorld[0], 1.0) && near(spine.inverseWorld[15], 1.0), "the spine's inverse world");
    expect(near(skeleton.bones[6].inverseWorld[14], -4.0), "the head's inverse world");

    expect(document->meshes.size() == 1, "one mesh");
    const auto& mesh = document->meshes[0];
    expect(mesh.name == "Body" && mesh.positions.size() == 7 && mesh.indices == std::vector<std::uint32_t>({ 0, 1, 2, 0, 2, 3, 4, 5, 6 }), "the mesh keeps its name, vertex count and indices");
    expect(nearAll(mesh.positions[2], { 2, -0, 4 }) && nearAll(mesh.positions[5], { 1, -0.2, 1 }), "positions are (x, -z, y) times the scale");
    expect(nearAll(mesh.normals[0], { 0, -1, 0 }), "normals follow the same axes");
    expect(nearAll(mesh.textureCoordinates[2], { 1, 0 }), "texture coordinates are unchanged");
    expect(mesh.boneBindings == std::vector<std::string>({ "Spine", "Head" }), "the bindings are the bones that deform, in skeleton order");
    expect(mesh.boneIndices.size() == 7 && mesh.boneWeights[0][0] == 255 && mesh.boneIndices[0][0] == 0, "a single influence takes the whole weight");
    expect(mesh.boneIndices[2][0] == 1 && mesh.boneIndices[2][1] == 0 && mesh.boneWeights[2][0] == 191 && mesh.boneWeights[2][1] == 64, "two influences are sorted and sum to 255");
    for (const auto& lanes : mesh.boneWeights)
    {
        expect(static_cast<int>(lanes[0]) + lanes[1] + lanes[2] + lanes[3] == 255, "every vertex's weights sum to 255");
    }
    expect(mesh.groups.size() == 2 && mesh.groups[0].firstTriangle == 0 && mesh.groups[0].triangleCount == 2 && mesh.groups[1].firstTriangle == 2 && mesh.groups[1].triangleCount == 1, "triangle groups");
    expect(mesh.materials.size() == 2 && mesh.materials[0].name == "Skin" && mesh.materials[1].name == "Eye", "materials in group order");

    // Names the reader does not expose are checked in the raw string zone.
    for (const std::string_view text : { "GrannyTrackMasks", "TrackMaskcamera", "SimpleCamera", "CivCon_LeaderHead_Skin", "CivCon_Leaderhead_Eye_Overlay_Skin", "skin_diff.dds", "eye_env.dds", "ShaderFilename3", "TextureCoordinates0" })
    {
        expect(contains(built->bytes, text), std::format("the file holds the string '{}'", text));
    }

    const auto image = gr2::ParseImage(built->bytes);
    expect(image.rootType.section == 6, "the root type is in the type section");
    const auto rootMembers = gr2::ParseType(image, image.rootType);
    expect(rootMembers.size() == 13, "the root type declares the 13 FileInfo members");
}

figure::Matrix localMatrixOf(const Gr2Transform& transform)
{
    const double x = transform.orientation[0], y = transform.orientation[1], z = transform.orientation[2], w = transform.orientation[3];
    const double rotation[3][3] = { { 1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w) },
                                    { 2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w) },
                                    { 2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y) } };
    auto         matrix         = figure::Identity();
    for (int row = 0; row < 3; ++row)
    {
        for (int column = 0; column < 3; ++column)
        {
            double sum = 0.0;
            for (int inner = 0; inner < 3; ++inner)
            {
                sum += rotation[row][inner] * transform.scaleShear[static_cast<std::size_t>(inner * 3 + column)];
            }
            figure::Cell(matrix, row, column) = sum;
        }
        figure::Cell(matrix, row, 3) = transform.position[static_cast<std::size_t>(row)];
    }
    return matrix;
}

void testMirroredBone()
{
    const auto figure = ReadGltfFigure(makeGlb({ .mirrored = true }));
    expect(figure.has_value(), "a glTF binary with a mirrored bone reads");
    if (!figure)
    {
        std::cerr << figure.error() << '\n';
        return;
    }
    const auto built = BuildFigureGr2(*figure, makeRequest(2.0));
    expect(built.has_value(), "a mirrored bone is accepted");
    if (!built)
    {
        std::cerr << built.error() << '\n';
        return;
    }
    const auto document = ParseGr2Document(built->bytes);
    expect(document && document->skeletons.size() == 1 && document->skeletons[0].bones.size() == 7, "the model with a mirrored bone parses");
    if (!document || document->skeletons[0].bones.size() != 7)
    {
        return;
    }
    const auto& bones = document->skeletons[0].bones;
    const auto& head  = bones[6];
    expect(head.transform.flags == 5 && nearAll(head.transform.position, { 0, 0, 2 }), "the mirrored bone keeps its position and sets the scale bit");
    expect(nearAll(head.transform.orientation, { 0, 0, 0, 1 }), "the mirror is not turned into a rotation");
    expect(nearAll(head.transform.scaleShear, { -1, 0, 0, 0, 1, 0, 0, 0, 1 }), "the mirrored bone's scale and shear is written as stored");
    // The inverse world inverts the mesh space bind world: the placement times the chain of local transforms.
    figure::Matrix placement      = figure::Identity();
    figure::Cell(placement, 0, 0) = 0.0;
    figure::Cell(placement, 1, 1) = 0.0;
    figure::Cell(placement, 0, 1) = 1.0;
    figure::Cell(placement, 1, 0) = -1.0;
    figure::Matrix world          = placement;
    for (const auto index : { 0, 5, 6 })
    {
        world = figure::Multiply(world, localMatrixOf(bones[static_cast<std::size_t>(index)].transform));
    }
    const auto product  = figure::Multiply(figure::Widen(head.inverseWorld), world);
    bool       identity = true;
    for (int row = 0; row < 4; ++row)
    {
        for (int column = 0; column < 4; ++column)
        {
            identity = identity && near(figure::Cell(product, row, column), row == column ? 1.0 : 0.0, 1e-4);
        }
    }
    expect(identity, "the mirrored bone's inverse world inverts its bind world");
    expect(near(head.inverseWorld[0], -1.0) && near(head.inverseWorld[14], -4.0), "the inverse world carries the mirror");
}

// ---- File structure, checked with the type walker below and not with the writer's own tables ----

// The reflected CRC-32 of polynomial 0xEDB88320, as zlib computes it, written again here.
std::uint32_t referenceCrc(std::span<const std::byte> bytes)
{
    std::uint32_t crc = 0xFFFFFFFFU;
    for (const auto byte : bytes)
    {
        crc ^= std::to_integer<std::uint32_t>(byte);
        for (int bit = 0; bit < 8; ++bit)
        {
            crc = (crc >> 1U) ^ ((crc & 1U) != 0 ? 0xEDB88320U : 0U);
        }
    }
    return ~crc;
}

std::uint32_t be32(std::span<const std::byte> bytes, std::size_t offset)
{
    std::uint32_t value = 0;
    for (std::size_t index = 0; index < 4; ++index)
    {
        value = (value << 8U) | std::to_integer<std::uint32_t>(bytes[offset + index]);
    }
    return value;
}

std::uint32_t typeBytes(const gr2::Image& image, gr2::Reference type);

std::uint32_t memberBytes(const gr2::Image& image, const gr2::Member& member)
{
    if (member.type == gr2::kMemberInline)
    {
        return typeBytes(image, *member.referenceType) * member.arrayWidth;
    }
    return *gr2::MemberUnitBytes(member.type) * member.arrayWidth;
}

std::uint32_t typeBytes(const gr2::Image& image, gr2::Reference type)
{
    std::uint32_t total = 0;
    for (const auto& member : gr2::ParseType(image, type))
    {
        total += memberBytes(image, member);
    }
    return total;
}

std::string textAt(const gr2::Image& image, gr2::Reference slot)
{
    const auto target = image.Pointer(slot);
    if (!target)
    {
        return "<null>";
    }
    std::string text;
    for (auto at = *target; image.U8(at) != 0; ++at.offset)
    {
        text.push_back(static_cast<char>(image.U8(at)));
    }
    return text;
}

struct Slot
{
    gr2::Reference at;
    gr2::Member    member;
};

// The slot of a named member of the object at the given place, which has the given type.
Slot slotOf(const gr2::Image& image, gr2::Reference type, gr2::Reference object, std::string_view name)
{
    std::uint32_t offset = 0;
    for (const auto& member : gr2::ParseType(image, type))
    {
        if (textAt(image, member.nameSlot) == name)
        {
            return { { object.section, object.offset + offset }, member };
        }
        offset += memberBytes(image, member);
    }
    throw std::runtime_error(std::format("no member '{}'", name));
}

gr2::Reference targetOf(const gr2::Image& image, gr2::Reference slot)
{
    const auto target = image.Pointer(slot);
    if (!target)
    {
        throw std::runtime_error("a pointer slot has no fixup");
    }
    return *target;
}

// Visits every object under the root. A string slot without a pointer, a counted array without a pointer, or half of
// a variant is a fault. Returns the number of string slots seen.
struct Walk
{
    const gr2::Image& image;
    std::size_t       strings = 0;
    std::size_t       objects = 0;

    void Object(gr2::Reference type, gr2::Reference object, int depth)
    {
        if (depth > 12)
        {
            throw std::runtime_error("the objects nest too deeply");
        }
        ++objects;
        std::uint32_t offset = 0;
        for (const auto& member : gr2::ParseType(image, type))
        {
            const gr2::Reference slot{ object.section, object.offset + offset };
            const auto           name = textAt(image, member.nameSlot);
            switch (member.type)
            {
                case gr2::kMemberInline:
                    for (std::uint32_t item = 0; item < member.arrayWidth; ++item)
                    {
                        Object(*member.referenceType, { slot.section, slot.offset + item * typeBytes(image, *member.referenceType) }, depth + 1);
                    }
                    break;
                case gr2::kMemberString:
                    for (std::uint32_t item = 0; item < member.arrayWidth; ++item)
                    {
                        ++strings;
                        if (!image.Pointer({ slot.section, slot.offset + item * 4 }))
                        {
                            throw std::runtime_error(std::format("the string '{}' has no fixup", name));
                        }
                    }
                    break;
                case gr2::kMemberReference:
                    if (const auto target = image.Pointer(slot))
                    {
                        Object(*member.referenceType, *target, depth + 1);
                    }
                    else if (name == "NiShaderCustAttribs")
                    {
                        throw std::runtime_error("a shader extension has no NiShaderCustAttribs reference");
                    }
                    break;
                case gr2::kMemberReferenceToArray:
                    if (image.U32(slot) != 0)
                    {
                        const auto first = targetOf(image, { slot.section, slot.offset + 4 });
                        for (std::uint32_t item = 0; item < image.U32(slot); ++item)
                        {
                            Object(*member.referenceType, { first.section, first.offset + item * typeBytes(image, *member.referenceType) }, depth + 1);
                        }
                    }
                    break;
                case gr2::kMemberArrayOfReferences:
                    if (image.U32(slot) != 0)
                    {
                        const auto first = targetOf(image, { slot.section, slot.offset + 4 });
                        for (std::uint32_t item = 0; item < image.U32(slot); ++item)
                        {
                            Object(*member.referenceType, targetOf(image, { first.section, first.offset + item * 4 }), depth + 1);
                        }
                    }
                    break;
                case gr2::kMemberVariantReference:
                {
                    const auto variantType   = image.Pointer(slot);
                    const auto variantObject = image.Pointer({ slot.section, slot.offset + 4 });
                    if (variantType.has_value() != variantObject.has_value())
                    {
                        throw std::runtime_error(std::format("the variant '{}' has half its pointers", name));
                    }
                    if (variantType)
                    {
                        Object(*variantType, *variantObject, depth + 1);
                    }
                    break;
                }
                default:
                    break;
            }
            offset += memberBytes(image, member);
        }
    }
};

void testFileStructure()
{
    const auto figure = ReadGltfFigure(makeGlb());
    const auto built  = figure ? BuildFigureGr2(*figure, makeRequest()) : std::unexpected(std::string("the model did not read"));
    expect(built.has_value(), "the structure test model builds");
    if (!built)
    {
        return;
    }
    const std::span<const std::byte> bytes(built->bytes);
    expect(be32(bytes, 40) == referenceCrc(bytes.subspan(104)), "the header CRC covers every byte after the section table start");
    expect(be32(bytes, 36) == bytes.size(), "the header holds the file size");

    // Every fixup table entry stays inside its section, and no slot is fixed up twice.
    for (std::size_t section = 0; section < 8; ++section)
    {
        const auto                 record  = 104 + section * 44;
        const auto                 size    = be32(bytes, record + 8);
        const auto                 pointer = be32(bytes, record + 28);
        const auto                 count   = be32(bytes, record + 32);
        std::vector<std::uint32_t> sources;
        for (std::uint32_t entry = 0; entry < count; ++entry)
        {
            const auto at     = pointer + entry * 12;
            const auto source = be32(bytes, at);
            const auto target = be32(bytes, at + 4);
            expect(source + 4 <= size, std::format("fixup {} of section {} starts inside the section", entry, section));
            expect(target < 8 && be32(bytes, at + 8) <= be32(bytes, 104 + target * 44 + 8), std::format("fixup {} of section {} ends inside its target", entry, section));
            sources.push_back(source);
        }
        std::ranges::sort(sources);
        expect(std::ranges::adjacent_find(sources) == sources.end(), std::format("no slot of section {} is fixed up twice", section));
    }

    try
    {
        const auto image = gr2::ParseImage(bytes);
        Walk       walk{ image };
        walk.Object(image.rootType, image.rootObject, 0);
        expect(walk.objects > 40 && walk.strings > 80, "the walk reaches the objects and string slots of the whole file");

        // The camera bone alone carries ExtendedData, with the track masks nested as in the stored models.
        const auto  skeletons      = slotOf(image, image.rootType, image.rootObject, "Skeletons");
        const auto  skeleton       = targetOf(image, { skeletons.at.section, skeletons.at.offset + 4 });
        const auto  skeletonObject = targetOf(image, skeleton);
        const auto  skeletonType   = *skeletons.member.referenceType;
        const auto  bonesSlot      = slotOf(image, skeletonType, skeletonObject, "Bones");
        const auto  boneType       = *bonesSlot.member.referenceType;
        const auto  boneFirst      = targetOf(image, { bonesSlot.at.section, bonesSlot.at.offset + 4 });
        const auto  boneSize       = typeBytes(image, boneType);
        std::size_t withExtension  = 0;
        for (std::uint32_t index = 0; index < image.U32(bonesSlot.at); ++index)
        {
            const gr2::Reference bone{ boneFirst.section, boneFirst.offset + index * boneSize };
            const auto           name      = textAt(image, slotOf(image, boneType, bone, "Name").at);
            const auto           extension = slotOf(image, boneType, bone, "ExtendedData").at;
            if (!image.Pointer(extension))
            {
                continue;
            }
            ++withExtension;
            expect(name == "Bone_Camera01", "only the camera bone has ExtendedData");
            const auto extensionType   = *image.Pointer(extension);
            const auto extensionObject = targetOf(image, { extension.section, extension.offset + 4 });
            const auto masks           = slotOf(image, extensionType, extensionObject, "GrannyTrackMasks");
            const auto maskObject      = targetOf(image, masks.at);
            expect(near(image.F32(slotOf(image, *masks.member.referenceType, maskObject, "TrackMaskcamera").at), 1.0) && near(image.F32(slotOf(image, *masks.member.referenceType, maskObject, "TrackMaskGlobalLayer").at), 0.0),
                   "the track masks are nested under GrannyTrackMasks");
            const auto camera       = slotOf(image, extensionType, extensionObject, "CameraInfo");
            const auto cameraObject = targetOf(image, camera.at);
            expect(textAt(image, slotOf(image, *camera.member.referenceType, cameraObject, "typeName").at) == "SimpleCamera", "the camera info names a simple camera");
            expect(near(image.F32(slotOf(image, *camera.member.referenceType, cameraObject, "Far Clip Distance").at), 1000.0), "the camera info holds its clip distance");
        }
        expect(withExtension == 1, "exactly one bone has ExtendedData");

        // The base texture's layout is written, not left at zero.
        const auto materials     = slotOf(image, image.rootType, image.rootObject, "Materials");
        const auto materialFirst = targetOf(image, { materials.at.section, materials.at.offset + 4 });
        const auto skinMaterial  = targetOf(image, materialFirst);
        const auto mapsSlot      = slotOf(image, *materials.member.referenceType, skinMaterial, "Maps");
        const auto mapFirst      = targetOf(image, { mapsSlot.at.section, mapsSlot.at.offset + 4 });
        const auto mapSlot       = slotOf(image, *mapsSlot.member.referenceType, mapFirst, "Map");
        const auto inner         = targetOf(image, mapSlot.at);
        const auto textureSlot   = slotOf(image, *mapSlot.member.referenceType, inner, "Texture");
        const auto texture       = targetOf(image, textureSlot.at);
        const auto textureType   = *textureSlot.member.referenceType;
        const auto layout        = slotOf(image, textureType, texture, "Layout");
        const auto layoutType    = *layout.member.referenceType;
        expect(image.U32(slotOf(image, layoutType, layout.at, "BytesPerPixel").at) == 4, "the texture layout has four bytes per pixel");
        const auto shift = slotOf(image, layoutType, layout.at, "ShiftForComponent").at;
        const auto bits  = slotOf(image, layoutType, layout.at, "BitsForComponent").at;
        for (std::uint32_t component = 0; component < 4; ++component)
        {
            expect(image.U32({ shift.section, shift.offset + component * 4 }) == component * 8 && image.U32({ bits.section, bits.offset + component * 4 }) == 8, "the texture layout is 8 bits per component at shifts 0, 8, 16 and 24");
        }
        expect(image.U32(slotOf(image, textureType, texture, "Encoding").at) == 1, "the base texture has the encoding the stored models have");
        expect(textAt(image, slotOf(image, textureType, texture, "FromFileName").at) == "skin_diff.dds", "the base texture names its file");

        // Each material's shader extension holds its attributes, and the attributes name their textures.
        const auto materialType    = *materials.member.referenceType;
        const auto checkAttributes = [&](gr2::Reference material, std::initializer_list<std::pair<const char*, const char*>> names)
        {
            const auto extensionSlot = slotOf(image, materialType, material, "ExtendedData").at;
            const auto extensionType = image.Pointer(extensionSlot);
            expect(extensionType.has_value(), "a material has its shader ExtendedData");
            if (!extensionType)
            {
                return;
            }
            const auto extensionObject = targetOf(image, { extensionSlot.section, extensionSlot.offset + 4 });
            const auto attributesSlot  = slotOf(image, *extensionType, extensionObject, "NiShaderCustAttribs");
            expect(image.Pointer(attributesSlot.at).has_value(), "a shader extension references its NiShaderCustAttribs");
            if (!image.Pointer(attributesSlot.at))
            {
                return;
            }
            const auto attributes = targetOf(image, attributesSlot.at);
            for (const auto& [member, text] : names)
            {
                const auto slot = slotOf(image, *attributesSlot.member.referenceType, attributes, member).at;
                expect(image.Pointer(slot).has_value() && textAt(image, slot) == text, std::format("the shader attribute {} names {}", member, text));
            }
        };
        checkAttributes(skinMaterial, { { "ShaderFilename1", "skin_norm.dds" }, { "ShaderFilename2", "sss.dds" }, { "ShaderFilename3", "sref.dds" }, { "ShaderFilename5", "rim.dds" } });
        checkAttributes(targetOf(image, { materialFirst.section, materialFirst.offset + 4 }), { { "ShaderFilename1", "eye_norm.dds" }, { "ShaderFilename2", "eye_env.dds" } });
    }
    catch (const std::exception& problem)
    {
        expect(false, std::format("the file structure walk failed: {}", problem.what()));
    }
    catch (const gr2::Failure&)
    {
        expect(false, "the file structure walk failed in the GR2 image reader");
    }
}

void testGroupsAndLimits()
{
    FigureInput input;
    input.meshName = "groups";
    FigureBone bone;
    bone.name  = "GrannyRootBone";
    bone.world = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    input.bones.push_back(bone);
    FigureVertex vertex;
    vertex.normal  = { 0, 0, 1 };
    vertex.weights = { 1, 0, 0, 0 };
    for (int index = 0; index < 3; ++index)
    {
        vertex.position          = { static_cast<float>(index), static_cast<float>(index * index), 0 };
        vertex.textureCoordinate = { static_cast<float>(index), 0 };
        input.vertices.push_back(vertex);
    }
    for (int group = 0; group < 257; ++group)
    {
        input.groups.push_back({ "Skin", { 0, 1, 2 } });
    }
    const auto built = BuildFigureGr2(input, makeRequest());
    expect(built.has_value(), "257 groups that share one material build");
    if (built)
    {
        const auto document = ParseGr2Document(built->bytes);
        expect(document && document->meshes[0].materials.size() == 1 && document->meshes[0].groups.size() == 257 && document->meshes[0].groups[256].material == 0, "groups that share a material share one binding");
    }

    // 1,024 bones and the convention bones the writer adds are more than the reader takes.
    FigureInput many = input;
    many.groups.resize(1);
    many.bones.clear();
    many.bones.push_back(bone);
    for (int index = 1; index < 1024; ++index)
    {
        FigureBone child = bone;
        child.name       = std::format("bone_{}", index);
        child.parent     = 0;
        many.bones.push_back(child);
    }
    const auto tooMany = BuildFigureGr2(many, makeRequest());
    expect(!tooMany && tooMany.error().find("convention bones added") != std::string::npos, "a figure whose bones with the convention bones pass the limit is refused");

    // Texture coordinates that give no direction still give a tangent and binormal that differ.
    auto flat = input;
    flat.groups.resize(1);
    for (auto& item : flat.vertices)
    {
        item.textureCoordinate = { 0.5F, 0.5F };
    }
    const auto flatBuilt = BuildFigureGr2(flat, makeRequest());
    expect(flatBuilt.has_value(), "a model with degenerate texture coordinates builds");
    if (flatBuilt)
    {
        try
        {
            const auto image = gr2::ParseImage(flatBuilt->bytes);
            const auto at    = [&](std::uint32_t offset)
            {
                return image.F32({ 3, offset });
            };
            const auto dotOf         = at(32) * at(44) + at(36) * at(48) + at(40) * at(52);
            const auto tangentLength = std::sqrt(at(32) * at(32) + at(36) * at(36) + at(40) * at(40));
            expect(near(tangentLength, 1.0) && std::abs(dotOf) < 1e-4, "a degenerate tangent frame falls back to perpendicular unit directions");
        }
        catch (const gr2::Failure&)
        {
            expect(false, "the degenerate frame model reads");
        }
    }

    // Texture coordinates whose U and V directions are skewed still give a binormal square to the normal and tangent.
    auto skewed = input;
    for (auto& item : skewed.vertices)
    {
        item.textureCoordinate = { item.position[0] + 0.3F * item.position[2], 0.8F * item.position[0] + item.position[1] };
    }
    const auto skewedBuilt = BuildFigureGr2(skewed, makeRequest());
    expect(skewedBuilt.has_value(), "a model with skewed texture coordinates builds");
    if (skewedBuilt)
    {
        try
        {
            const auto image = gr2::ParseImage(skewedBuilt->bytes);
            double     worst = 0.0;
            for (std::uint32_t vertex = 0; vertex < skewed.vertices.size(); ++vertex)
            {
                const auto at = [&](std::uint32_t offset)
                {
                    return static_cast<double>(image.F32({ 3, vertex * 64 + offset }));
                };
                const auto nt = at(20) * at(32) + at(24) * at(36) + at(28) * at(40);
                const auto nb = at(20) * at(44) + at(24) * at(48) + at(28) * at(52);
                const auto tb = at(32) * at(44) + at(36) * at(48) + at(40) * at(52);
                worst         = std::max({ worst, std::abs(nt), std::abs(nb), std::abs(tb) });
            }
            expect(worst < 1e-4, "skewed texture coordinates leave the normal, tangent and binormal square");
        }
        catch (const gr2::Failure&)
        {
            expect(false, "the skewed frame model reads");
        }
    }
}

void testMarshalling()
{
    FigureInput input;
    input.meshName = "big";
    FigureBone bone;
    bone.name  = "GrannyRootBone";
    bone.world = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    input.bones.push_back(bone);
    FigureVertex vertex;
    vertex.normal  = { 0, 1, 0 };
    vertex.weights = { 1, 0, 0, 0 };
    input.vertices.assign(20001, vertex);
    for (std::size_t index = 0; index < input.vertices.size(); ++index)
    {
        input.vertices[index].position = { static_cast<float>(index % 100), static_cast<float>(index / 100), 0 };
    }
    input.groups.push_back({ "Skin", { 0, 1, 2, 20000, 19999, 19998 } });
    const auto built = BuildFigureGr2(input, makeRequest());
    expect(built.has_value(), "a model of 20,001 vertices builds");
    if (!built)
    {
        std::cerr << built.error() << '\n';
        return;
    }
    const auto document = ParseGr2Document(built->bytes);
    expect(document && document->meshes[0].positions.size() == 20001 && near(document->meshes[0].positions[20000][2], 200.0), "a second marshalling fixup carries vertices past 20,000");

    input.vertices.resize(kFigureMaximumVertices + 1, vertex);
    const auto tooMany = BuildFigureGr2(input, makeRequest());
    expect(!tooMany && tooMany.error().find("65535") != std::string::npos, "more than 65,535 vertices are refused");
}

void testWriterRefusals()
{
    const auto figure = ReadGltfFigure(makeGlb());
    if (!figure)
    {
        expect(false, "the refusal test model reads");
        return;
    }
    auto request = makeRequest();
    request.materials.pop_back();
    const auto missing = BuildFigureGr2(*figure, request);
    expect(!missing && missing.error().find("'Eye' has no description") != std::string::npos, "a material without a description is refused by name");
    request                           = makeRequest();
    request.materials[1].textures.sss = "sss.dds";
    const auto wrongRole              = BuildFigureGr2(*figure, request);
    expect(!wrongRole && wrongRole.error().find("no sss, sref or rim") != std::string::npos, "an eye overlay with a skin texture is refused");
    request                           = makeRequest();
    request.materials[0].textures.env = "env.dds";
    expect(!BuildFigureGr2(*figure, request), "a skin material with an env texture is refused");
    expect(!BuildFigureGr2(*figure, makeRequest(0.0)), "a zero scale is refused");
    expect(!BuildFigureGr2(*figure, makeRequest(-1.0)), "a negative scale is refused");
    auto broken                 = *figure;
    broken.groups[0].indices[0] = 99;
    expect(!BuildFigureGr2(broken, makeRequest()), "an index past the vertices is refused");
    broken = *figure;
    broken.groups[0].indices.pop_back();
    expect(!BuildFigureGr2(broken, makeRequest()), "a partial triangle is refused");
    broken                     = *figure;
    broken.vertices[0].weights = { 0, 0, 0, 0 };
    const auto unweighted      = BuildFigureGr2(broken, makeRequest());
    expect(!unweighted && unweighted.error().find("no weight") != std::string::npos, "a vertex with no weight is refused");
    broken                    = *figure;
    broken.vertices[0].normal = { 0, 0, 0 };
    expect(!BuildFigureGr2(broken, makeRequest()), "a normal of no length is refused");
    broken                     = *figure;
    broken.vertices[0].weights = { std::numeric_limits<float>::quiet_NaN(), 0, 0, 0 };
    const auto notANumber      = BuildFigureGr2(broken, makeRequest());
    expect(!notANumber && notANumber.error().find("not a finite number") != std::string::npos, "a weight that is not a number is refused at the writer");
    broken                     = *figure;
    broken.vertices[0].weights = { -1, 0, 0, 0 };
    expect(!BuildFigureGr2(broken, makeRequest()), "a negative weight is refused at the writer");
    broken                   = *figure;
    broken.bones[2].world[0] = 0.0F;
    broken.bones[2].inverseBind.reset();
    const auto singular = BuildFigureGr2(broken, makeRequest());
    expect(!singular && singular.error().find("zero or non-finite scale") != std::string::npos, "a bone with a zero scale is refused");
    broken                   = *figure;
    broken.bones[2].world[0] = std::numeric_limits<float>::quiet_NaN();
    broken.bones[2].inverseBind.reset();
    const auto notNumber = BuildFigureGr2(broken, makeRequest());
    expect(!notNumber && notNumber.error().find("not a finite number") != std::string::npos, "a bone matrix that is not a number is refused at the writer");

    // Every stored float is checked at the writer, whoever built the input.
    broken                               = *figure;
    broken.vertices[0].textureCoordinate = { std::numeric_limits<float>::quiet_NaN(), 0 };
    const auto badUv                     = BuildFigureGr2(broken, makeRequest());
    expect(!badUv && badUv.error().find("not a finite number") != std::string::npos, "a texture coordinate that is not a number is refused at the writer");
    broken                    = *figure;
    broken.vertices[0].normal = { 0, std::numeric_limits<float>::infinity(), 0 };
    expect(!BuildFigureGr2(broken, makeRequest()), "an infinite normal is refused at the writer");

    // Finite input whose results do not fit a float is refused, not written as an infinity.
    broken                    = *figure;
    broken.bones[2].world[12] = 1e35F;
    broken.bones[2].inverseBind.reset();
    const auto overflow = BuildFigureGr2(broken, makeRequest(1e6));
    expect(!overflow && overflow.error().find("does not fit a float") != std::string::npos, "a transform that overflows a float after scaling is refused");
}

// ---- The command ----

struct Result
{
    int         exitCode = 0;
    std::string out;
    std::string err;
};

Result run(std::initializer_list<std::string> arguments)
{
    const std::vector<std::string_view> views(arguments.begin(), arguments.end());
    std::ostringstream                  out;
    std::ostringstream                  err;
    const int                           exitCode = RunContentCommand(views, out, err);
    return { exitCode, out.str(), err.str() };
}

void appendPng(void* context, void* data, int size)
{
    const auto* bytes = static_cast<const std::byte*>(data);
    static_cast<std::vector<std::byte>*>(context)->insert(static_cast<std::vector<std::byte>*>(context)->end(), bytes, bytes + size);
}

std::vector<std::byte> makePng(int side, int channels)
{
    std::vector<unsigned char> pixels(static_cast<std::size_t>(side) * side * channels);
    for (std::size_t index = 0; index < pixels.size(); ++index)
    {
        pixels[index] = static_cast<unsigned char>((index * 7) % 251);
    }
    std::vector<std::byte> png;
    stbi_write_png_to_func(appendPng, &png, side, side, channels, pixels.data(), side * channels);
    return png;
}

void writeFile(const std::filesystem::path& path, std::span<const std::byte> bytes)
{
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void writeText(const std::filesystem::path& path, std::string_view text)
{
    writeFile(path, std::as_bytes(std::span(text)));
}

std::vector<std::byte> readFile(const std::filesystem::path& path)
{
    std::ifstream          input(path, std::ios::binary);
    std::vector<std::byte> bytes;
    for (char ch; input.get(ch);)
    {
        bytes.push_back(static_cast<std::byte>(ch));
    }
    return bytes;
}

std::uint32_t le32(std::span<const std::byte> bytes, std::size_t offset)
{
    std::uint32_t value = 0;
    for (std::size_t index = 0; index < 4; ++index)
    {
        value |= std::to_integer<std::uint32_t>(bytes[offset + index]) << (index * 8);
    }
    return value;
}

constexpr std::string_view kDescription = "name = \"test_figure\"\n"
                                          "glb = \"model.glb\"\n"
                                          "scale = 2\n"
                                          "[[material]]\n"
                                          "name = \"Skin\"\n"
                                          "technique = \"skin\"\n"
                                          "base = \"skin_diff.png\"\n"
                                          "normal = \"skin_norm.png\"\n"
                                          "sss = \"Black_2x2.dds\"\n"
                                          "sref = \"Black_2x2.dds\"\n"
                                          "rim = \"Rim_Soft.dds\"\n"
                                          "[[material]]\n"
                                          "name = \"Eye\"\n"
                                          "technique = \"eye_overlay\"\n"
                                          "env = \"gen_Eye_ENVI.dds\"\n"
                                          "[[material]]\n"
                                          "name = \"Unused Lash\"\n"
                                          "technique = \"lash\"\n"
                                          "base = \"Lashes.dds\"\n"
                                          "[[animation]]\n"
                                          "file = \"test_Idle.gr2\"\n"
                                          "name = \"Idle\"\n"
                                          "ec = 30\n"
                                          "[[animation]]\n"
                                          "file = \"test_CameraIn.gr2\"\n"
                                          "name = \"CameraIn\"\n"
                                          "ec = 2000\n"
                                          "layer = \"camera\"\n";

void testCommand(const std::filesystem::path& scratch)
{
    const auto      token = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto      root  = scratch / ("rerevved-figure-test-" + std::to_string(token));
    std::error_code error;
    if (!std::filesystem::create_directory(root, error) || error)
    {
        expect(false, "create the owned figure test directory");
        return;
    }
    const auto glb = makeGlb();
    writeFile(root / "model.glb", glb);
    writeFile(root / "skin_diff.png", makePng(8, 3));
    writeFile(root / "skin_norm.png", makePng(16, 4));
    writeText(root / "figure.toml", kDescription);
    const auto out = root / "out";

    const auto made = run({ "figure", (root / "figure.toml").string(), out.string() });
    expect(made.exitCode == kContentExitSuccess && made.err.empty(), "figure builds a folder");
    if (made.exitCode != kContentExitSuccess)
    {
        std::cerr << made.err << '\n';
    }
    for (const auto* text : { "\"folder\":\"out\"", "\"test_figure_model.gr2\"", "\"dlc.fpk\"", "\"bones\":7", "\"addedBones\":[\"LeaderHead_POINT\",\"Target_PushByLeader\",\"_EYE_TARGET\"]", "\"bindings\":2", "\"animations\":2", "\"unusedMaterials\":[\"Unused Lash\"]", "\"suppliedTextures\":[\"Black_2x2.dds\",\"Rim_Soft.dds\",\"gen_Eye_ENVI.dds\"]" })
    {
        expect(made.out.find(text) != std::string::npos, std::format("the summary holds {}", text));
    }

    // The model the command wrote parses and matches a direct build.
    const auto modelBytes = readFile(out / "test_figure_model.gr2");
    const auto document   = ParseGr2Document(modelBytes);
    expect(document && document->meshes.size() == 1 && document->meshes[0].materials.size() == 2, "the written model parses");
    expect(contains(modelBytes, "skin_diff.dds") && contains(modelBytes, "skin_norm.dds") && contains(modelBytes, "Black_2x2.dds") && !contains(modelBytes, "Lashes.dds"), "the model names converted and supplied textures, and not unused ones");

    // Textures: DXT1 for the opaque PNG, DXT5 with a full chain for the normal map.
    const auto diffuse = readFile(out / "skin_diff.dds");
    expect(diffuse.size() == 128 + 32 && le32(diffuse, 84) == 0x31545844 && le32(diffuse, 28) == 0, "an RGB PNG becomes a single level DXT1 file");
    const auto normal = readFile(out / "skin_norm.dds");
    expect(normal.size() == 128 + 256 + 64 + 16 + 16 + 16 && le32(normal, 84) == 0x35545844 && le32(normal, 28) == 5, "an RGBA normal map becomes a DXT5 file with five levels");
    expect(!std::filesystem::exists(out / "Black_2x2.dds"), "a supplied texture is not written");

    // The manifest.
    const auto             manifestBytes = readFile(out / "test_figure.xml");
    const std::string_view manifestText(reinterpret_cast<const char*>(manifestBytes.data()), manifestBytes.size());
    expect(manifestText.starts_with("<Asset>\r\n<Model file=\"test_figure_model.gr2\"/>\r\n<Animation file=\"test_Idle.gr2\" name=\"Idle\" ec=\"30\"/>\r\n") && manifestText.ends_with("</Asset>\r\n"), "the manifest is CRLF with the retail attribute order");
    expect(manifestText.find("<Animation file=\"test_CameraIn.gr2\" name=\"CameraIn\" ec=\"2000\" layer=\"camera\"/>\r\n") != std::string_view::npos, "a layer follows the event code");
    const auto manifest = ParseAssetManifest(manifestBytes);
    expect(manifest && manifest->root == "Asset", "the manifest parses with the manifest reader");
    std::size_t textures = 0;
    for (const auto& element : manifest ? manifest->elements : std::vector<AssetManifestElement>{})
    {
        textures += element.name == "Texture" ? 1 : 0;
    }
    expect(textures == 5, "one Texture row per distinct texture name, once each");

    // The archive.
    const auto library = ReadLeaderLibrary(out / "dlc.fpk");
    expect(library && library->entryCount == 4 && library->leaders.size() == 1, "dlc.fpk holds four entries and one manifest");
    if (library && library->leaders.size() == 1)
    {
        const auto& leader = library->leaders[0];
        expect(leader.manifest == "test_figure.xml" && leader.error.empty(), "the archive's manifest entry has a lower case name");
        expect(leader.models.size() == 1 && leader.models[0].file == "test_figure_model.gr2" && leader.models[0].inArchive, "the model is in the archive");
        expect(leader.clips.size() == 2 && !leader.clips[0].source.inArchive && leader.clips[1].layer == "camera", "clips are named but not shipped");
        std::size_t shipped = 0;
        for (const auto& texture : leader.textures)
        {
            shipped += texture.inArchive ? 1 : 0;
        }
        expect(leader.textures.size() == 5 && shipped == 2, "only converted textures are in the archive");
    }

    // Nothing is replaced.
    const auto again = run({ "figure", (root / "figure.toml").string(), out.string() });
    expect(again.exitCode == kContentExitFailure && again.out.empty() && again.err.find("must be a new folder") != std::string::npos, "an existing destination is refused");

    // Refusals leave no folder behind.
    const auto refuse = [&](std::string_view text, std::string_view expected, std::string_view message)
    {
        writeText(root / "bad.toml", text);
        const auto bad    = root / "bad-out";
        const auto result = run({ "figure", (root / "bad.toml").string(), bad.string() });
        expect(result.exitCode == kContentExitFailure && result.out.empty() && result.err.find(expected) != std::string::npos && !std::filesystem::exists(bad), message);
        if (result.err.find(expected) == std::string::npos)
        {
            std::cerr << "got: " << result.err << '\n';
        }
    };
    std::string text(kDescription);
    refuse(text + "extra = 1\n", "unknown key 'extra'", "an unknown top level key is refused");
    refuse("name = \"x\"\nglb = \"model.glb\"\n", "does not describe", "a used material the description does not name is refused");
    auto replaced = text;
    replaced.replace(replaced.find("skin_diff.png"), 13, "skin_diff.tga");
    refuse(replaced, "must be a .png file to convert", "a texture that is neither PNG nor DDS is refused");
    replaced = text;
    replaced.replace(replaced.find("skin_diff.png"), 13, "missing_1.png");
    refuse(replaced, "missing_1.png", "a missing PNG is named");
    replaced = text;
    replaced.replace(replaced.find("\"skin\""), 6, "\"glossy\"");
    refuse(replaced, "technique must be", "an unknown technique is refused");
    replaced = text;
    replaced.replace(replaced.find("scale = 2"), 9, "scale = 0");
    refuse(replaced, "scale must be", "a zero scale is refused");
    replaced = text;
    replaced.replace(replaced.find("test_figure"), 11, "bad name");
    refuse(replaced, "needs a name", "a name with a space is refused");
    replaced = text;
    replaced.replace(replaced.find("ec = 30"), 7, "ec = -1");
    refuse(replaced, "needs an integer ec", "a negative event code is refused");
    replaced = text;
    replaced.replace(replaced.find("env = \"gen_Eye_ENVI.dds\""), 24, "sss = \"x.dds\"");
    refuse(replaced, "no sss, sref or rim", "a role the technique has no slot for is refused");
    refuse("name = \"x\"\nglb = \"missing.glb\"\n", "missing.glb", "a missing model is named");
    refuse("this is not toml", "not valid TOML", "a malformed description is refused");

    // Refusals leave no staging folder behind: the owned directory holds only what the test made.
    std::vector<std::string> remaining;
    for (const auto& entry : std::filesystem::directory_iterator(root))
    {
        remaining.push_back(entry.path().filename().string());
    }
    std::ranges::sort(remaining);
    expect(remaining == std::vector<std::string>({ "bad.toml", "figure.toml", "model.glb", "out", "skin_diff.png", "skin_norm.png" }), "no staging folder or partial destination is left beside the output");

    // Cleanup removes only the files the test made.
    for (const auto* name : { "test_figure_model.gr2", "test_figure.xml", "skin_diff.dds", "skin_norm.dds", "dlc.fpk" })
    {
        std::filesystem::remove(out / name, error);
    }
    for (const auto* name : { "model.glb", "skin_diff.png", "skin_norm.png", "figure.toml", "bad.toml" })
    {
        std::filesystem::remove(root / name, error);
    }
    expect(std::filesystem::remove(out, error) && std::filesystem::remove(root, error) && !error, "remove only the named figure test outputs and the empty owned directories");
}

// ---- Clips ----

// A glTF world matrix as the skeleton space matrix of the bone, which the model's conventions give: the glTF to mesh turn
// and scale, then the placement taken back out.
figure::Matrix skeletonSpace(const std::array<float, 16>& world, double scale)
{
    figure::Matrix toMesh{};
    figure::Cell(toMesh, 0, 0) = scale;
    figure::Cell(toMesh, 1, 2) = -scale;
    figure::Cell(toMesh, 2, 1) = scale;
    figure::Cell(toMesh, 3, 3) = 1.0;
    figure::Matrix fromMesh{};
    figure::Cell(fromMesh, 0, 0) = 1.0 / scale;
    figure::Cell(fromMesh, 1, 2) = 1.0 / scale;
    figure::Cell(fromMesh, 2, 1) = -1.0 / scale;
    figure::Cell(fromMesh, 3, 3) = 1.0;
    figure::Matrix back{};
    figure::Cell(back, 0, 1) = -1.0;
    figure::Cell(back, 1, 0) = 1.0;
    figure::Cell(back, 2, 2) = 1.0;
    figure::Cell(back, 3, 3) = 1.0;
    return figure::Multiply(back, figure::Multiply(figure::Multiply(toMesh, figure::Widen(world)), fromMesh));
}

void testClipReading()
{
    const auto figure = ReadGltfFigure(makeGlb({ .animated = true }));
    expect(figure.has_value(), "a glTF binary with an animation reads");
    if (!figure)
    {
        std::cerr << figure.error() << '\n';
        return;
    }
    expect(figure->animations.size() == 1 && figure->animations[0].name == "Wave", "the animation keeps its name");
    const auto& wave = figure->animations[0];
    expect(wave.times.size() == 5 && wave.worlds.size() == 5 && wave.worlds[0].size() == 4, "the samples are the union of the channels' times, one matrix per bone");
    expect(wave.times[0] == 0.0F && near(wave.times[1], 0.1, 1e-5) && near(wave.times[4], 0.4, 1e-5), "the times start at 0");
    // Bone 2 is the head: its world holds the spine's offset of 1 and its own animated translation.
    expect(near(wave.worlds[0][2][13], 2.0) && near(wave.worlds[4][2][12], 0.2) && near(wave.worlds[4][2][14], 0.16), "the head's world follows the translation keys");
    const double turn = 6.0 * 3.14159265358979 / 180.0;
    expect(near(wave.worlds[1][2][0], std::cos(turn), 1e-4) && near(wave.worlds[1][2][1], std::sin(turn), 1e-4), "a time between two rotation keys is interpolated");
    expect(near(wave.worlds[4][1][13], 1.0) && near(wave.worlds[4][1][12], 0.0), "a bone without a channel keeps its rest pose");

    const auto held = ReadGltfFigure(makeGlb({ .animated = true, .stepRotation = true }));
    expect(!held && held.error().find("STEP") != std::string::npos && held.error().find("'Wave'") != std::string::npos, "a STEP animation is refused by name");

    const auto cubic = ReadGltfFigure(makeGlb({ .animated = true, .cubic = true }));
    expect(!cubic && cubic.error().find("CUBICSPLINE") != std::string::npos && cubic.error().find("'Wave'") != std::string::npos, "a CUBICSPLINE animation is refused by name");
    const auto plain = ReadGltfFigure(makeGlb());
    expect(plain && plain->animations.empty(), "a model without animations has none");
}

void testClipWriter()
{
    const auto figure = ReadGltfFigure(makeGlb({ .animated = true }));
    if (!figure)
    {
        expect(false, "the clip test model reads");
        return;
    }
    const auto request = makeRequest(2.0);
    const auto model   = BuildFigureGr2(*figure, request);
    const auto clip    = BuildFigureClipGr2(*figure, figure->animations[0], request);
    expect(model.has_value() && clip.has_value(), "the model and its clip build");
    if (!model || !clip)
    {
        std::cerr << (model ? clip.error() : model.error()) << '\n';
        return;
    }
    expect(clip->trackCount == 7 && clip->sampleCount == 5 && near(clip->duration, 0.4, 1e-5), "the clip's counts");

    const auto document = ParseGr2Document(clip->bytes);
    expect(document.has_value(), "Tools' own reader parses the written clip");
    if (!document)
    {
        std::cerr << Gr2ErrorMessage(document.error()) << '\n';
        return;
    }
    expect(document->fromFileName == "Wave" && document->skeletons.empty() && document->meshes.empty(), "the clip holds only its animation");
    expect(document->animations.size() == 1 && document->animations[0].name == "Wave" && near(document->animations[0].duration, 0.4, 1e-5) && near(document->animations[0].timeStep, 0.1, 1e-5) && document->animations[0].oversampling == 1.0F && document->animations[0].trackGroups == std::vector<std::string>({ "GrannyRootBone" }),
           "the animation's name, duration, time step and track group");
    expect(document->trackGroups.size() == 1 && document->trackGroups[0].name == "GrannyRootBone" && document->trackGroups[0].vectorTrackCount == 0 && document->trackGroups[0].textTrackCount == 0, "one track group named for the root bone");
    // Like a retail clip, the file holds only sections 0 and 6. Every curve object is in section 0 with a marshalling
    // fixup of its own, and nothing is in the vertex section.
    for (std::size_t section = 0; section < 8; ++section)
    {
        const auto record  = 104 + section * 44;
        const bool used    = section == 0 || section == 6;
        const auto size    = be32(clip->bytes, record + 8);
        const auto pointer = be32(clip->bytes, record + 32);
        const auto marshal = be32(clip->bytes, record + 40);
        expect((size != 0) == used && (pointer != 0) == used && marshal == (section == 0 ? 21U : 0U), std::format("section {} of the clip holds what a retail clip's does (size {}, pointers {}, marshalling {})", section, size, pointer, marshal));
    }
    const auto& tracks = document->trackGroups[0].transformTracks;
    expect(tracks.size() == 7, "a track for every bone, convention bones and the root included");
    const std::array<std::string_view, 7> names{ "Bone_Camera01", "GrannyRootBone", "Head", "LeaderHead_POINT", "Spine", "Target_PushByLeader", "_EYE_TARGET" };
    for (std::size_t index = 0; index < tracks.size() && index < names.size(); ++index)
    {
        expect(tracks[index].name == names[index] && tracks[index].flags == 0, std::format("track {} is {} in byte order", index, names[index]));
    }
    if (tracks.size() != 7)
    {
        return;
    }
    const auto& head = tracks[2];
    expect(head.orientation.codec == "DaK32fC32f" && head.orientation.format == 1 && head.orientation.degree == 2 && head.orientation.knots.size() == 5 && head.orientation.controls.size() == 20, "the animated orientation is a knotted quaternion curve");
    expect(head.position.codec == "DaK32fC32f" && head.position.degree == 2 && head.position.knots.size() == 5 && head.position.controls.size() == 15, "the animated position is a knotted curve");
    expect(nearAll(head.position.knots, { 0, 0.05, 0.15, 0.25, 0.4 }, 1e-5), "the knots sit half a step before each sample, with the first at 0 and the last at the duration");
    expect(head.scaleShear.codec == "DaIdentity" && head.scaleShear.format == 2 && head.scaleShear.degree == 0 && head.scaleShear.controls.empty(), "an unscaled bone has an identity scale and shear");
    for (const auto index : { std::size_t{ 0 }, std::size_t{ 1 }, std::size_t{ 3 }, std::size_t{ 4 }, std::size_t{ 5 }, std::size_t{ 6 } })
    {
        const auto& still = tracks[index];
        expect(still.orientation.codec == "D4Constant32f" && still.orientation.format == 5 && still.orientation.degree == 0 && still.orientation.controls.size() == 4 && still.position.codec == "D3Constant32f" && still.position.format == 4 && still.position.controls.size() == 3 && still.position.knots.empty(),
               std::format("the bone {} without motion has constant curves", names[index]));
    }
    expect(tracks[6].scaleShear.codec == "DaConstant32f" && tracks[6].scaleShear.format == 3 && tracks[6].scaleShear.controls.size() == 9 && near(tracks[6].scaleShear.controls[0], 2.2384), "a constant scale that is not the identity is a constant curve");
    expect(contains(clip->bytes, "CurveDataHeader_DaK32fC32f") && contains(clip->bytes, "TransformLODErrors") && !contains(clip->bytes, "figure.glb"), "the clip names its curve types and holds no model source name");

    // Posed with the written model, each bone's world follows the glTF samples converted with the model's conventions.
    // The curves are fitted to pass through every sample, so the tolerance is 1e-4 at all of them.
    const auto modelDocument = ParseGr2Document(model->bytes);
    if (!modelDocument || modelDocument->skeletons.size() != 1)
    {
        expect(false, "the model of the clip test parses");
        return;
    }
    const auto& skeleton = modelDocument->skeletons[0];
    const auto& wave     = figure->animations[0];
    for (std::size_t sample = 0; sample < wave.times.size(); ++sample)
    {
        const auto pose = PoseGr2Skeleton(skeleton, &document->trackGroups[0], wave.times[sample], document->animations[0].timeStep);
        expect(pose.has_value(), "the model poses with its clip");
        if (!pose)
        {
            return;
        }
        const double tolerance = 1e-4;
        double       worst     = 0.0;
        for (std::size_t bone = 0; bone < figure->bones.size(); ++bone)
        {
            const auto at       = std::ranges::find(skeleton.bones, figure->bones[bone].name, &Gr2Bone::name) - skeleton.bones.begin();
            const auto expected = skeletonSpace(wave.worlds[sample][bone], 2.0);
            for (std::size_t cell = 0; cell < 16; ++cell)
            {
                worst = std::max(worst, std::abs(expected[cell] - pose->world[static_cast<std::size_t>(at)][cell]));
            }
        }
        expect(worst <= tolerance, std::format("posed bone worlds at sample {} are within {} of the glTF samples (worst {})", sample, tolerance, worst));
    }

    // Three samples of a head moving out and back, 0, 1, 0, pass through 1 at the middle, which controls equal to the
    // samples would not.
    auto bounce   = wave;
    bounce.times  = { 0.0F, 1.0F, 2.0F };
    bounce.worlds = { wave.worlds[0], wave.worlds[0], wave.worlds[0] };
    bounce.worlds[1][2][12] += 1.0F;
    const auto bounced         = BuildFigureClipGr2(*figure, bounce, request);
    const auto bouncedDocument = bounced ? ParseGr2Document(bounced->bytes) : std::unexpected(Gr2Error::NotGr2);
    expect(bouncedDocument.has_value(), "a three sample clip parses");
    if (bouncedDocument)
    {
        for (std::size_t sample = 0; sample < 3; ++sample)
        {
            const auto pose  = PoseGr2Skeleton(skeleton, &bouncedDocument->trackGroups[0], bounce.times[sample], bouncedDocument->animations[0].timeStep);
            const auto head  = std::ranges::find(skeleton.bones, "Head", &Gr2Bone::name) - skeleton.bones.begin();
            const auto want  = skeletonSpace(bounce.worlds[sample][2], 2.0);
            double     worst = 0.0;
            for (std::size_t cell = 0; cell < 16; ++cell)
            {
                worst = std::max(worst, pose ? std::abs(want[cell] - pose->world[static_cast<std::size_t>(head)][cell]) : 1.0);
            }
            expect(worst <= 1e-4, std::format("the 0, 1, 0 clip passes through sample {} (off by {})", sample, worst));
        }
    }

    // A single sample is all constants, and a scale that does not change is not written as knots.
    auto single = wave;
    single.times.resize(1);
    single.worlds.resize(1);
    const auto still         = BuildFigureClipGr2(*figure, single, request);
    const auto stillDocument = still ? ParseGr2Document(still->bytes) : std::unexpected(Gr2Error::NotGr2);
    expect(still && stillDocument && still->duration == 0.0F && stillDocument->trackGroups[0].transformTracks[2].orientation.codec == "D4Constant32f" && stillDocument->animations[0].duration == 0.0F, "a clip of one sample is all constants");

    const auto mirrored        = ReadGltfFigure(makeGlb({ .mirrored = true, .animated = true }));
    const auto flipped         = mirrored ? BuildFigureClipGr2(*mirrored, mirrored->animations[0], request) : std::unexpected(std::string("unread"));
    const auto flippedDocument = flipped ? ParseGr2Document(flipped->bytes) : std::unexpected(Gr2Error::NotGr2);
    expect(flippedDocument && flippedDocument->trackGroups[0].transformTracks[2].scaleShear.codec == "DaConstant32f" && nearAll(flippedDocument->trackGroups[0].transformTracks[2].scaleShear.controls, { -1, 0, 0, 0, 1, 0, 0, 0, 1 }), "a constant mirror is a constant scale and shear curve");

    auto broken     = wave;
    broken.times[2] = broken.times[1];
    expect(!BuildFigureClipGr2(*figure, broken, request), "sample times that do not increase are refused");
    broken = wave;
    broken.worlds[3].pop_back();
    expect(!BuildFigureClipGr2(*figure, broken, request), "a sample with too few matrices is refused");
    broken = wave;
    broken.name.clear();
    expect(!BuildFigureClipGr2(*figure, broken, request), "an animation without a name is refused");
    broken                 = wave;
    broken.worlds[2][2][0] = std::numeric_limits<float>::quiet_NaN();
    expect(!BuildFigureClipGr2(*figure, broken, request), "a matrix that is not a number is refused");
    expect(!BuildFigureClipGr2(*figure, wave, makeRequest(0.0)), "a clip with a zero scale is refused");
}

constexpr std::string_view kClipDescription = "name = \"clip_figure\"\n"
                                              "glb = \"model.glb\"\n"
                                              "scale = 2\n"
                                              "[[material]]\n"
                                              "name = \"Skin\"\n"
                                              "technique = \"skin\"\n"
                                              "base = \"Skin_diff.dds\"\n"
                                              "[[material]]\n"
                                              "name = \"Eye\"\n"
                                              "technique = \"eye_overlay\"\n"
                                              "env = \"gen_Eye_ENVI.dds\"\n"
                                              "[[animation]]\n"
                                              "file = \"clip_Wave.gr2\"\n"
                                              "name = \"Wave\"\n"
                                              "ec = 7\n"
                                              "clip = \"Wave\"\n"
                                              "[[animation]]\n"
                                              "file = \"clip_CameraIn.gr2\"\n"
                                              "name = \"CameraIn\"\n"
                                              "ec = 2000\n"
                                              "layer = \"camera\"\n";

void testClipCommand(const std::filesystem::path& scratch)
{
    const auto      token = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto      root  = scratch / ("rerevved-clip-test-" + std::to_string(token));
    std::error_code error;
    if (!std::filesystem::create_directory(root, error) || error)
    {
        expect(false, "create the owned clip test directory");
        return;
    }
    writeFile(root / "model.glb", makeGlb({ .animated = true }));
    writeText(root / "figure.toml", kClipDescription);
    const auto out = root / "out";

    const auto made = run({ "figure", (root / "figure.toml").string(), out.string() });
    expect(made.exitCode == kContentExitSuccess && made.err.empty(), "figure builds a folder with a clip");
    if (made.exitCode != kContentExitSuccess)
    {
        std::cerr << made.err << '\n';
    }
    for (const auto* text : { "\"clip_Wave.gr2\"", "\"animations\":2", "\"clips\":[{\"file\":\"clip_Wave.gr2\",\"animation\":\"Wave\",\"samples\":5,\"duration\":0.39", "\"tracks\":7}]", "\"archive\":[\"clip_figure_model.gr2\",\"clip_figure.xml\",\"clip_wave.gr2\"]" })
    {
        expect(made.out.find(text) != std::string::npos, std::format("the summary holds {}", text));
        if (made.out.find(text) == std::string::npos)
        {
            std::cerr << "got: " << made.out;
        }
    }
    expect(!std::filesystem::exists(out / "clip_CameraIn.gr2"), "a row without a clip makes no file");

    const auto clipBytes = readFile(out / "clip_Wave.gr2");
    const auto document  = ParseGr2Document(clipBytes);
    expect(document && document->animations.size() == 1 && document->trackGroups.size() == 1 && document->trackGroups[0].transformTracks.size() == 7, "the written clip parses");

    const auto             manifestBytes = readFile(out / "clip_figure.xml");
    const std::string_view manifestText(reinterpret_cast<const char*>(manifestBytes.data()), manifestBytes.size());
    expect(manifestText.find("<Animation file=\"clip_Wave.gr2\" name=\"Wave\" ec=\"7\"/>\r\n") != std::string_view::npos, "the clip has its row in the manifest like any other");

    const auto library = ReadLeaderLibrary(out / "dlc.fpk");
    expect(library && library->entryCount == 3 && library->leaders.size() == 1, "dlc.fpk holds the model, the manifest and the clip");
    if (library && library->leaders.size() == 1)
    {
        const auto& leader = library->leaders[0];
        expect(leader.clips.size() == 2 && leader.clips[0].source.inArchive && !leader.clips[1].source.inArchive, "the written clip is in the archive and the name only row is not");
    }

    const auto refuse = [&](std::string_view text, std::string_view expected, std::string_view message)
    {
        writeText(root / "bad.toml", text);
        const auto bad    = root / "bad-out";
        const auto result = run({ "figure", (root / "bad.toml").string(), bad.string() });
        expect(result.exitCode == kContentExitFailure && result.out.empty() && result.err.find(expected) != std::string::npos && !std::filesystem::exists(bad), message);
        if (result.err.find(expected) == std::string::npos)
        {
            std::cerr << "got: " << result.err << '\n';
        }
    };
    const std::string text(kClipDescription);
    auto              replaced = text;
    replaced.replace(replaced.find("clip = \"Wave\""), 13, "clip = \"Nope\"");
    refuse(replaced, "'Nope'", "a clip that names no glTF animation is refused by name");
    refuse(text + "[[animation]]\nfile = \"CLIP_wave.gr2\"\nname = \"Again\"\nec = 8\n", "[[animation]] 1: the clip file 'clip_Wave.gr2' is also the file of [[animation]] 3", "a file shared with another row is refused");
    replaced = text;
    replaced.replace(replaced.find("clip_Wave.gr2"), 13, "clip_Wave.dat");
    refuse(replaced, "<stem>.gr2", "a clip file that is not a .gr2 name is refused");
    replaced = text;
    replaced.replace(replaced.find("clip_Wave.gr2"), 13, "clip_figure_model.gr2");
    refuse(replaced, "is the model's file", "a clip file that is the model's file is refused");

    writeFile(root / "model.glb", makeGlb({ .animated = true, .cubic = true }));
    refuse(text, "CUBICSPLINE", "a model whose animation is CUBICSPLINE is refused");

    std::vector<std::string> remaining;
    for (const auto& entry : std::filesystem::directory_iterator(root))
    {
        remaining.push_back(entry.path().filename().string());
    }
    std::ranges::sort(remaining);
    expect(remaining == std::vector<std::string>({ "bad.toml", "figure.toml", "model.glb", "out" }), "a refusal leaves no folder or staging folder behind");

    for (const auto* name : { "clip_figure_model.gr2", "clip_figure.xml", "clip_Wave.gr2", "dlc.fpk" })
    {
        std::filesystem::remove(out / name, error);
    }
    for (const auto* name : { "model.glb", "figure.toml", "bad.toml" })
    {
        std::filesystem::remove(root / name, error);
    }
    expect(std::filesystem::remove(out, error) && std::filesystem::remove(root, error) && !error, "remove only the named clip test outputs and the empty owned directories");
}

} // namespace

int main(int argc, char** argv)
{
    const auto scratch = argc == 3 && std::string_view(argv[1]) == "--scratch-root" ? std::filesystem::path(argv[2]) : std::filesystem::temp_directory_path();
    testReader();
    testWriter();
    testMirroredBone();
    testFileStructure();
    testGroupsAndLimits();
    testMarshalling();
    testWriterRefusals();
    testCommand(scratch);
    testClipReading();
    testClipWriter();
    testClipCommand(scratch);
    return failures == 0 ? 0 : 1;
}
