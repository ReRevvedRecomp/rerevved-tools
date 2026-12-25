#include "figure_gr2.h"

#include "figure_math.h"
#include "gr2_document.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <format>
#include <map>
#include <numeric>
#include <set>
#include <span>
#include <string_view>
#include <unordered_map>

namespace rerevved::tools
{
namespace
{

using figure::Cell;
using figure::Matrix;

struct Refusal
{
    std::string message;
};

[[noreturn]] void refuse(std::string message)
{
    throw Refusal{ std::move(message) };
}

// ---- Container constants, from the GR2 header and section table layout the retail files use. ----

constexpr std::size_t   kSectionCount          = 8;
constexpr std::size_t   kSectionTableOffset    = 104;
constexpr std::size_t   kSectionRecordBytes    = 44;
constexpr std::size_t   kHeaderBytes           = kSectionTableOffset + kSectionCount * kSectionRecordBytes;
constexpr std::size_t   kPointerFixupBytes     = 12;
constexpr std::size_t   kMarshallingFixupBytes = 16;
constexpr std::uint32_t kMaximumMarshalled     = 20000;
constexpr std::uint32_t kObjectSection         = 0;
constexpr std::uint32_t kVertexSection         = 3;
constexpr std::uint32_t kTypeSection           = 6;
constexpr std::uint32_t kTypeTag               = 0x80000026;
constexpr std::size_t   kTypeMemberBytes       = 32;
constexpr std::size_t   kVertexBytes           = 64;

// ---- Type definitions ----

enum class Kind : std::uint32_t
{
    Inline            = 1,
    Reference         = 2,
    ReferenceToArray  = 3,
    ArrayOfReferences = 4,
    Variant           = 5,
    VariantArray      = 7,
    String            = 8,
    Transform         = 9,
    Real32            = 10,
    UInt8             = 12,
    NormalUInt8       = 14,
    Int16             = 15,
    Int32             = 19,
    UInt32            = 20,
};

enum class T : std::uint32_t
{
    FileInfo,
    ArtToolInfo,
    ExporterInfo,
    Texture,
    TextureLayout,
    TextureImage,
    TextureMip,
    UInt8Item,
    Material,
    MaterialMap,
    Skeleton,
    Bone,
    VertexData,
    StringItem,
    VertexAnnotationSet,
    Int32Item,
    TriTopology,
    TriGroup,
    Int16Item,
    TriAnnotationSet,
    Mesh,
    MorphTarget,
    MaterialBinding,
    BoneBinding,
    Model,
    MeshBinding,
    TrackGroup,
    VectorTrack,
    CurveHolder,
    TransformTrack,
    Real32Item,
    TextTrack,
    TextEntry,
    PeriodicLoop,
    Animation,
    BitmapExt,
    SkinMaterialExt,
    EyeMaterialExt,
    SkinAttributes,
    EyeAttributes,
    BoneExt,
    TrackMasks,
    CameraInfo,
    VertexSkinned,
    // The types below belong to clips only. A model's type section stops before them.
    CurveHeader,
    CurveDaIdentity,
    CurveD3Constant32f,
    CurveD4Constant32f,
    CurveDaConstant32f,
    CurveDaK32fC32f,
    Count,
    None,
};

constexpr T kFirstClipType = T::CurveHeader;

struct Member
{
    Kind             kind;
    std::string_view name;
    T                type  = T::None;
    std::uint32_t    width = 1;
};

Member i32(std::string_view name, std::uint32_t width = 1)
{
    return { Kind::Int32, name, T::None, width };
}

Member f32(std::string_view name, std::uint32_t width = 1)
{
    return { Kind::Real32, name, T::None, width };
}

Member str(std::string_view name)
{
    return { Kind::String, name };
}

Member ref(std::string_view name, T type)
{
    return { Kind::Reference, name, type };
}

Member toArray(std::string_view name, T type)
{
    return { Kind::ReferenceToArray, name, type };
}

Member refs(std::string_view name, T type)
{
    return { Kind::ArrayOfReferences, name, type };
}

Member variant(std::string_view name)
{
    return { Kind::Variant, name };
}

Member transform(std::string_view name)
{
    return { Kind::Transform, name };
}

Member inlineOf(std::string_view name, T type)
{
    return { Kind::Inline, name, type };
}

using Members = std::vector<Member>;

// Member names and order follow the type definitions the stored retail leader models declare. The members the title's
// tools did not need, which the 3ds Max exporter added to materials, bitmaps and the camera bone, are not declared.
const std::vector<Members>& schema()
{
    static const std::vector<Members> types = []
    {
        std::vector<Members> t(static_cast<std::size_t>(T::Count));
        const auto           set = [&](T type, Members members)
        {
            t[static_cast<std::size_t>(type)] = std::move(members);
        };
        set(T::FileInfo, { ref("ArtToolInfo", T::ArtToolInfo), ref("ExporterInfo", T::ExporterInfo), str("FromFileName"), refs("Textures", T::Texture), refs("Materials", T::Material), refs("Skeletons", T::Skeleton), refs("VertexDatas", T::VertexData), refs("TriTopologies", T::TriTopology), refs("Meshes", T::Mesh), refs("Models", T::Model), refs("TrackGroups", T::TrackGroup), refs("Animations", T::Animation), variant("ExtendedData") });
        set(T::ArtToolInfo, { str("FromArtToolName"), i32("ArtToolMajorRevision"), i32("ArtToolMinorRevision"), f32("UnitsPerMeter"), f32("Origin", 3), f32("RightVector", 3), f32("UpVector", 3), f32("BackVector", 3), variant("ExtendedData") });
        set(T::ExporterInfo, { str("ExporterName"), i32("ExporterMajorRevision"), i32("ExporterMinorRevision"), i32("ExporterCustomization"), i32("ExporterBuildNumber"), variant("ExtendedData") });
        set(T::Texture, { str("FromFileName"), i32("TextureType"), i32("Width"), i32("Height"), i32("Encoding"), i32("SubFormat"), inlineOf("Layout", T::TextureLayout), toArray("Images", T::TextureImage), variant("ExtendedData") });
        set(T::TextureLayout, { i32("BytesPerPixel"), i32("ShiftForComponent", 4), i32("BitsForComponent", 4) });
        set(T::TextureImage, { toArray("MIPLevels", T::TextureMip) });
        set(T::TextureMip, { i32("Stride"), toArray("PixelBytes", T::UInt8Item) });
        set(T::UInt8Item, { { Kind::UInt8, "UInt8" } });
        set(T::Material, { str("Name"), toArray("Maps", T::MaterialMap), ref("Texture", T::Texture), variant("ExtendedData") });
        set(T::MaterialMap, { str("Usage"), ref("Map", T::Material) });
        set(T::Skeleton, { str("Name"), toArray("Bones", T::Bone), i32("LODType") });
        set(T::Bone, { str("Name"), i32("ParentIndex"), transform("Transform"), f32("InverseWorldTransform", 16), f32("LODError"), variant("ExtendedData") });
        set(T::VertexData, { { Kind::VariantArray, "Vertices" }, toArray("VertexComponentNames", T::StringItem), toArray("VertexAnnotationSets", T::VertexAnnotationSet) });
        set(T::StringItem, { str("String") });
        set(T::VertexAnnotationSet, { str("Name"), { Kind::VariantArray, "VertexAnnotations" }, i32("IndicesMapFromVertexToAnnotation"), toArray("VertexAnnotationIndices", T::Int32Item) });
        set(T::Int32Item, { i32("Int32") });
        set(T::TriTopology, { toArray("Groups", T::TriGroup), toArray("Indices", T::Int32Item), toArray("Indices16", T::Int16Item), toArray("VertexToVertexMap", T::Int32Item), toArray("VertexToTriangleMap", T::Int32Item), toArray("SideToNeighborMap", T::Int32Item), toArray("BonesForTriangle", T::Int32Item), toArray("TriangleToBoneIndices", T::Int32Item), toArray("TriAnnotationSets", T::TriAnnotationSet) });
        set(T::TriGroup, { i32("MaterialIndex"), i32("TriFirst"), i32("TriCount") });
        set(T::Int16Item, { { Kind::Int16, "Int16" } });
        set(T::TriAnnotationSet, { str("Name"), { Kind::VariantArray, "TriAnnotations" }, i32("IndicesMapFromTriToAnnotation"), toArray("TriAnnotationIndices", T::Int32Item) });
        set(T::Mesh, { str("Name"), ref("PrimaryVertexData", T::VertexData), toArray("MorphTargets", T::MorphTarget), ref("PrimaryTopology", T::TriTopology), toArray("MaterialBindings", T::MaterialBinding), toArray("BoneBindings", T::BoneBinding), variant("ExtendedData") });
        set(T::MorphTarget, { str("ScalarName"), ref("VertexData", T::VertexData), i32("DataIsDeltas") });
        set(T::MaterialBinding, { ref("Material", T::Material) });
        set(T::BoneBinding, { str("BoneName"), f32("OBBMin", 3), f32("OBBMax", 3), toArray("TriangleIndices", T::Int32Item) });
        set(T::Model, { str("Name"), ref("Skeleton", T::Skeleton), transform("InitialPlacement"), toArray("MeshBindings", T::MeshBinding) });
        set(T::MeshBinding, { ref("Mesh", T::Mesh) });
        set(T::TrackGroup, { str("Name"), toArray("VectorTracks", T::VectorTrack), toArray("TransformTracks", T::TransformTrack), toArray("TransformLODErrors", T::Real32Item), toArray("TextTracks", T::TextTrack), transform("InitialPlacement"), i32("AccumulationFlags"), f32("LoopTranslation", 3), ref("PeriodicLoop", T::PeriodicLoop), ref("RootMotion", T::TransformTrack), variant("ExtendedData") });
        set(T::VectorTrack, { str("Name"), { Kind::UInt32, "TrackKey" }, i32("Dimension"), inlineOf("ValueCurve", T::CurveHolder) });
        set(T::CurveHolder, { variant("CurveData") });
        set(T::TransformTrack, { str("Name"), i32("Flags"), inlineOf("OrientationCurve", T::CurveHolder), inlineOf("PositionCurve", T::CurveHolder), inlineOf("ScaleShearCurve", T::CurveHolder) });
        set(T::Real32Item, { f32("Real32") });
        set(T::TextTrack, { str("Name"), toArray("Entries", T::TextEntry) });
        set(T::TextEntry, { f32("TimeStamp"), str("Text") });
        set(T::PeriodicLoop, { f32("Radius"), f32("dAngle"), f32("dZ"), f32("BasisX", 3), f32("BasisY", 3), f32("Axis", 3) });
        set(T::Animation, { str("Name"), f32("Duration"), f32("TimeStep"), f32("Oversampling"), refs("TrackGroups", T::TrackGroup) });
        set(T::BitmapExt, { str("bitmap"), str("File Name"), str("typeName"), f32("UVWTransform", 9), f32("UVWOffset", 3), i32("UVWTiling"), i32("UVWChannel") });
        const auto material = [&](T type, T attributes)
        {
            set(type, { str("Shader Name"), ref("NiShaderCustAttribs", attributes), str("typeName"), i32("TestRef"), i32("Source Blend"), i32("Dest Blend"), i32("TestMode"), i32("AlphaTestEnable"), i32("No Sorter"), str("CustomShader") });
        };
        material(T::SkinMaterialExt, T::SkinAttributes);
        material(T::EyeMaterialExt, T::EyeAttributes);
        set(T::SkinAttributes, { toArray("f4WShaderAlphas", T::Real32Item), toArray("f4WShaderOffsets", T::Real32Item), f32("f3RimHappyColor", 3), f32("f3RimHappyColorAlpha"), f32("fRimHappyFalloff"), f32("fRimHappyBlend"), f32("f3RimNeutralColor", 3), f32("f3RimNeutralColorAlpha"), f32("fRimNeutralFalloff"), f32("fRimNeutralBlend"), f32("f3RimAngryColor", 3), f32("f3RimAngryColorAlpha"), f32("fRimAngryFalloff"), f32("fRimAngryBlend"), i32("T_EnvCUBE_AIndex"), str("ShaderFilename0"), i32("T_NormalMapIndex"), str("ShaderFilename1"), i32("T_SSSMaskIndex"), str("ShaderFilename2"), i32("T_SREFIndex"), str("ShaderFilename3"), i32("T_DiffuseCUBEIndex"), str("ShaderFilename4"), i32("T_EnvCUBE_BIndex"), str("ShaderFilename8"), i32("T_EnvCUBE_CIndex"), str("ShaderFilename9"), i32("T_EnvCUBE_DIndex"), str("ShaderFilename10"), i32("T_RimModIndex"), str("ShaderFilename5"), str("TechniqueName") });
        set(T::EyeAttributes, { toArray("f4WShaderAlphas", T::Real32Item), toArray("f4WShaderOffsets", T::Real32Item), i32("T_NormalMapIndex"), str("ShaderFilename1"), i32("T_EnvIndex"), str("ShaderFilename2"), str("TechniqueName") });
        set(T::BoneExt, { ref("GrannyTrackMasks", T::TrackMasks), ref("CameraInfo", T::CameraInfo) });
        set(T::TrackMasks, { f32("TrackMaskGlobalLayer"), f32("TrackMaskcamera") });
        set(T::CameraInfo, { str("typeName"), i32("Orthographic"), f32("FOV"), f32("Target Distance"), f32("Near Clip Distance"), f32("Far Clip Distance"), f32("Near Environment Range"), f32("Far Environment Range") });
        const auto header = [&](T type, std::string_view codec, Members rest)
        {
            Members members{ inlineOf(codec, T::CurveHeader), { Kind::Int16, "Padding" } };
            members.insert(members.end(), rest.begin(), rest.end());
            set(type, std::move(members));
        };
        set(T::CurveHeader, { { Kind::UInt8, "Format" }, { Kind::UInt8, "Degree" } });
        set(T::CurveDaIdentity, { inlineOf("CurveDataHeader_DaIdentity", T::CurveHeader), { Kind::Int16, "Dimension" } });
        header(T::CurveD3Constant32f, "CurveDataHeader_D3Constant32f", { f32("Controls", 3) });
        header(T::CurveD4Constant32f, "CurveDataHeader_D4Constant32f", { f32("Controls", 4) });
        header(T::CurveDaConstant32f, "CurveDataHeader_DaConstant32f", { toArray("Controls", T::Real32Item) });
        header(T::CurveDaK32fC32f, "CurveDataHeader_DaK32fC32f", { toArray("Knots", T::Real32Item), toArray("Controls", T::Real32Item) });
        set(T::VertexSkinned, { f32("Position", 3), { Kind::NormalUInt8, "BoneWeights", T::None, 4 }, { Kind::UInt8, "BoneIndices", T::None, 4 }, f32("Normal", 3), f32("Tangent", 3), f32("Binormal", 3), f32("TextureCoordinates0", 2) });
        return t;
    }();
    return types;
}

const Members& membersOf(T type)
{
    return schema()[static_cast<std::size_t>(type)];
}

struct Layout
{
    std::vector<std::uint32_t> offsets;
    std::uint32_t              size = 0;
    // Offsets of every string slot of one object, nested objects included.
    std::vector<std::uint32_t> strings;
};

const Layout& layoutOf(T type);

std::uint32_t unitBytes(const Member& member)
{
    switch (member.kind)
    {
        case Kind::Inline:
            return layoutOf(member.type).size;
        case Kind::UInt8:
        case Kind::NormalUInt8:
            return 1;
        case Kind::Int16:
            return 2;
        case Kind::Real32:
        case Kind::Int32:
        case Kind::UInt32:
        case Kind::Reference:
        case Kind::String:
            return 4;
        case Kind::ReferenceToArray:
        case Kind::ArrayOfReferences:
        case Kind::Variant:
            return 8;
        case Kind::VariantArray:
            return 12;
        case Kind::Transform:
            return 68;
    }
    return 0;
}

const Layout& layoutOf(T type)
{
    static std::vector<std::optional<Layout>> cache(static_cast<std::size_t>(T::Count));
    auto&                                     slot = cache[static_cast<std::size_t>(type)];
    if (!slot)
    {
        Layout layout;
        for (const auto& member : membersOf(type))
        {
            const auto unit = unitBytes(member);
            layout.offsets.push_back(layout.size);
            for (std::uint32_t index = 0; index < member.width; ++index)
            {
                const auto at = layout.size + index * unit;
                if (member.kind == Kind::String)
                {
                    layout.strings.push_back(at);
                }
                else if (member.kind == Kind::Inline)
                {
                    for (const auto inner : layoutOf(member.type).strings)
                    {
                        layout.strings.push_back(at + inner);
                    }
                }
            }
            layout.size += unit * member.width;
        }
        slot = std::move(layout);
    }
    return *slot;
}

// Offsets of the type definitions in section 6: each type is its member records and one record of zeros.
const std::array<std::uint32_t, static_cast<std::size_t>(T::Count) + 1>& typeOffsets()
{
    static const auto offsets = []
    {
        std::array<std::uint32_t, static_cast<std::size_t>(T::Count) + 1> result{};
        for (std::size_t type = 0; type < static_cast<std::size_t>(T::Count); ++type)
        {
            result[type + 1] = result[type] + static_cast<std::uint32_t>((schema()[type].size() + 1) * kTypeMemberBytes);
        }
        return result;
    }();
    return offsets;
}

std::uint32_t typeOffset(T type)
{
    return typeOffsets()[static_cast<std::size_t>(type)];
}

// ---- Serializer ----

// Curve objects hold bytes of mixed widths. They sit at the end of section 0, after its 8 bit zone, where a reader
// reverses each member from a marshalling fixup of its type, as it does the vertices of section 3.
enum class Zone
{
    Objects,
    Indices,
    PointerArrays,
    Strings,
    Vertices,
    Curves,
    Types,
};

struct Object
{
    T             type   = T::None;
    std::uint32_t offset = 0;
    Zone          zone   = Zone::Objects;
};

struct Fixup
{
    Zone          from;
    std::uint32_t fromOffset;
    Zone          to;
    std::uint32_t toOffset;
};

void put32(std::vector<std::byte>& bytes, std::size_t offset, std::uint32_t value)
{
    for (std::size_t byte = 0; byte < 4; ++byte)
    {
        bytes[offset + byte] = static_cast<std::byte>((value >> ((3 - byte) * 8)) & 0xFFU);
    }
}

// The reflected CRC-32 of polynomial 0xEDB88320, as zlib computes it.
std::uint32_t crc32(std::span<const std::byte> bytes)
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

class Serializer
{
public:
    Object Alloc(T type, std::uint32_t count = 1)
    {
        const auto& layout = layoutOf(type);
        const auto  offset = static_cast<std::uint32_t>(objects.size());
        objects.resize(objects.size() + std::size_t{ layout.size } * count);
        for (std::uint32_t index = 0; index < count; ++index)
        {
            for (const auto slot : layout.strings)
            {
                stringSlots.push_back(offset + index * layout.size + slot);
            }
        }
        return { type, offset };
    }

    // An object of mixed width members, which takes a marshalling fixup of its type.
    Object AllocCurve(T type)
    {
        const auto offset = static_cast<std::uint32_t>(curves.size());
        curves.resize(curves.size() + layoutOf(type).size);
        curveObjects.emplace_back(offset, type);
        return { type, offset, Zone::Curves };
    }

    static Object Element(Object array, std::uint32_t index)
    {
        return { array.type, array.offset + index * layoutOf(array.type).size, array.zone };
    }

    std::uint32_t AllocWords(std::uint32_t count)
    {
        const auto offset = static_cast<std::uint32_t>(objects.size());
        objects.resize(objects.size() + std::size_t{ count } * 4);
        return offset;
    }

    void SetInt(Object object, std::string_view member, std::uint32_t value, std::uint32_t index = 0)
    {
        put32(bufferOf(object), address(object, member) + index * 4, value);
    }

    void SetFloats(Object object, std::string_view member, std::span<const float> values)
    {
        const auto at = address(object, member);
        for (std::size_t index = 0; index < values.size(); ++index)
        {
            put32(bufferOf(object), at + index * 4, std::bit_cast<std::uint32_t>(values[index]));
        }
    }

    void SetByte(Object object, std::string_view member, std::uint8_t value)
    {
        bufferOf(object)[address(object, member)] = static_cast<std::byte>(value);
    }

    void SetInt16(Object object, std::string_view member, std::uint16_t value)
    {
        const auto at     = address(object, member);
        auto&      buffer = bufferOf(object);
        buffer[at]        = static_cast<std::byte>(value >> 8U);
        buffer[at + 1]    = static_cast<std::byte>(value & 0xFFU);
    }

    void SetFloat(Object object, std::string_view member, float value)
    {
        SetFloats(object, member, std::span(&value, 1));
    }

    void SetString(Object object, std::string_view member, std::string_view text, std::uint32_t index = 0)
    {
        strings[address(object, member) + index * 4] = std::string(text);
    }

    void SetReference(Object object, std::string_view member, Object target)
    {
        fixups.push_back({ object.zone, address(object, member), target.zone, target.offset });
    }

    void SetArray(Object object, std::string_view member, std::uint32_t count, Zone zone, std::uint32_t first)
    {
        const auto at = address(object, member);
        put32(bufferOf(object), at, count);
        if (count != 0)
        {
            fixups.push_back({ object.zone, at + 4, zone, first });
        }
    }

    void SetArray(Object object, std::string_view member, Object first, std::uint32_t count)
    {
        SetArray(object, member, count, first.zone, first.offset);
    }

    void SetPointerArray(Object object, std::string_view member, std::span<const Object> targets)
    {
        const auto at = address(object, member);
        put32(objects, at, static_cast<std::uint32_t>(targets.size()));
        if (targets.empty())
        {
            return;
        }
        const auto first = static_cast<std::uint32_t>(pointerArrays.size());
        pointerArrays.resize(pointerArrays.size() + targets.size() * 4);
        fixups.push_back({ Zone::Objects, at + 4, Zone::PointerArrays, first });
        for (std::size_t index = 0; index < targets.size(); ++index)
        {
            fixups.push_back({ Zone::PointerArrays, first + static_cast<std::uint32_t>(index) * 4, Zone::Objects, targets[index].offset });
        }
    }

    void SetVariant(Object object, std::string_view member, T type, Object target)
    {
        const auto at = address(object, member);
        fixups.push_back({ object.zone, at, Zone::Types, typeOffset(type) });
        fixups.push_back({ object.zone, at + 4, target.zone, target.offset });
    }

    void SetTransform(Object object, std::string_view member, std::uint32_t flags, std::span<const float> position, std::span<const float> orientation, std::span<const float> scaleShear)
    {
        const auto at = address(object, member);
        put32(bufferOf(object), at, flags);
        std::size_t cell = 0;
        for (const auto values : { position, orientation, scaleShear })
        {
            for (const auto value : values)
            {
                put32(bufferOf(object), at + 4 + cell++ * 4, std::bit_cast<std::uint32_t>(value));
            }
        }
    }

    void SetVertices(Object object, std::string_view member, std::uint32_t count)
    {
        const auto at = address(object, member);
        fixups.push_back({ Zone::Objects, at, Zone::Types, typeOffset(T::VertexSkinned) });
        put32(objects, at + 4, count);
        fixups.push_back({ Zone::Objects, at + 8, Zone::Vertices, 0 });
    }

    void SetIndices(std::span<const std::uint32_t> values)
    {
        indices.resize(((values.size() * 2) + 3) & ~std::size_t{ 3 });
        for (std::size_t index = 0; index < values.size(); ++index)
        {
            indices[index * 2]     = static_cast<std::byte>(values[index] >> 8U);
            indices[index * 2 + 1] = static_cast<std::byte>(values[index] & 0xFFU);
        }
    }

    std::vector<std::byte>& Vertices()
    {
        return vertices;
    }

    // Lays out every section and returns the finished file, with the type definitions before `end`.
    std::vector<std::byte> Finish(Object root, T end = kFirstClipType)
    {
        // Strings: every slot has text, "" where nothing was set, and every text is stored once.
        std::string                          text;
        std::map<std::string, std::uint32_t> placed;
        const auto                           place = [&](const std::string& value)
        {
            const auto found = placed.find(value);
            if (found != placed.end())
            {
                return found->second;
            }
            const auto at = static_cast<std::uint32_t>(text.size());
            text += value;
            text.push_back('\0');
            placed.emplace(value, at);
            return at;
        };
        for (const auto slot : stringSlots)
        {
            const auto found = strings.find(slot);
            fixups.push_back({ Zone::Objects, slot, Zone::Strings, place(found == strings.end() ? std::string() : found->second) });
        }

        std::vector<std::byte> types(typeOffset(end));
        for (std::size_t type = 0; type < static_cast<std::size_t>(end); ++type)
        {
            auto at = typeOffset(static_cast<T>(type));
            for (const auto& member : schema()[type])
            {
                put32(types, at, static_cast<std::uint32_t>(member.kind));
                fixups.push_back({ Zone::Types, at + 4, Zone::Strings, place(std::string(member.name)) });
                if (member.type != T::None)
                {
                    fixups.push_back({ Zone::Types, at + 8, Zone::Types, typeOffset(member.type) });
                }
                put32(types, at + 12, member.width == 1 ? 0 : member.width);
                at += static_cast<std::uint32_t>(kTypeMemberBytes);
            }
        }
        text.resize((text.size() + 3) & ~std::size_t{ 3 });

        const auto             indexBase   = static_cast<std::uint32_t>(objects.size());
        const auto             pointerBase = indexBase + static_cast<std::uint32_t>(indices.size());
        const auto             stringBase  = pointerBase + static_cast<std::uint32_t>(pointerArrays.size());
        const auto             curveBase   = stringBase + static_cast<std::uint32_t>(text.size());
        std::vector<std::byte> section0    = objects;
        section0.insert(section0.end(), indices.begin(), indices.end());
        section0.insert(section0.end(), pointerArrays.begin(), pointerArrays.end());
        std::ranges::transform(text, std::back_inserter(section0), [](char ch)
                               {
                                   return static_cast<std::byte>(ch);
                               });
        section0.insert(section0.end(), curves.begin(), curves.end());

        const auto sectionOf = [](Zone zone)
        {
            return zone == Zone::Vertices ? kVertexSection : zone == Zone::Types ? kTypeSection
                                                                                 : kObjectSection;
        };
        const auto baseOf = [&](Zone zone)
        {
            switch (zone)
            {
                case Zone::Indices:
                    return indexBase;
                case Zone::PointerArrays:
                    return pointerBase;
                case Zone::Strings:
                    return stringBase;
                case Zone::Curves:
                    return curveBase;
                default:
                    return std::uint32_t{ 0 };
            }
        };
        std::array<std::vector<std::byte>, kSectionCount> pointerTables;
        {
            std::array<std::map<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>>, kSectionCount> sorted;
            for (const auto& fixup : fixups)
            {
                const auto source = baseOf(fixup.from) + fixup.fromOffset;
                if (!sorted[sectionOf(fixup.from)].emplace(source, std::pair{ sectionOf(fixup.to), baseOf(fixup.to) + fixup.toOffset }).second)
                {
                    refuse("Internal error: two pointer fixups share one slot.");
                }
            }
            for (std::size_t section = 0; section < kSectionCount; ++section)
            {
                for (const auto& [source, target] : sorted[section])
                {
                    const auto at = pointerTables[section].size();
                    pointerTables[section].resize(at + kPointerFixupBytes);
                    put32(pointerTables[section], at, source);
                    put32(pointerTables[section], at + 4, target.first);
                    put32(pointerTables[section], at + 8, target.second);
                }
            }
        }
        std::array<std::vector<std::byte>, kSectionCount> marshalling;
        const auto                                        vertexCount = static_cast<std::uint32_t>(vertices.size() / kVertexBytes);
        for (std::uint32_t first = 0; first < vertexCount; first += kMaximumMarshalled)
        {
            auto&      table = marshalling[kVertexSection];
            const auto at    = table.size();
            table.resize(at + kMarshallingFixupBytes);
            put32(table, at, std::min(kMaximumMarshalled, vertexCount - first));
            put32(table, at + 4, first * static_cast<std::uint32_t>(kVertexBytes));
            put32(table, at + 8, kTypeSection);
            put32(table, at + 12, typeOffset(T::VertexSkinned));
        }
        for (const auto& [offset, type] : curveObjects)
        {
            auto&      table = marshalling[kObjectSection];
            const auto at    = table.size();
            table.resize(at + kMarshallingFixupBytes);
            put32(table, at, 1);
            put32(table, at + 4, curveBase + offset);
            put32(table, at + 8, kTypeSection);
            put32(table, at + 12, typeOffset(type));
        }

        std::array<const std::vector<std::byte>*, kSectionCount> data{ &section0, &empty, &empty, &vertices, &empty, &empty, &types, &empty };
        std::array<std::uint32_t, kSectionCount>                 first16{};
        std::array<std::uint32_t, kSectionCount>                 first8{};
        first16[0] = indexBase;
        first8[0]  = pointerBase;
        first16[6] = first8[6] = static_cast<std::uint32_t>(types.size());
        section0.resize((section0.size() + 3) & ~std::size_t{ 3 });

        std::vector<std::byte> out(kHeaderBytes);
        const std::uint32_t    magic[] = { 0xB595110E, 0x4BB5A56A, 0x502828EB, 0x04B37825 };
        for (std::size_t word = 0; word < 4; ++word)
        {
            put32(out, word * 4, magic[word]);
        }
        put32(out, 16, static_cast<std::uint32_t>(kHeaderBytes));
        put32(out, 32, 7);
        put32(out, 44, static_cast<std::uint32_t>(kSectionTableOffset - 32));
        put32(out, 48, static_cast<std::uint32_t>(kSectionCount));
        put32(out, 52, kTypeSection);
        put32(out, 56, typeOffset(T::FileInfo));
        put32(out, 60, kObjectSection);
        put32(out, 64, root.offset);
        put32(out, 68, kTypeTag);
        for (std::size_t section = 0; section < kSectionCount; ++section)
        {
            const auto record   = kSectionTableOffset + section * kSectionRecordBytes;
            const auto pointers = static_cast<std::uint32_t>(out.size());
            out.insert(out.end(), pointerTables[section].begin(), pointerTables[section].end());
            const auto marshalAt = static_cast<std::uint32_t>(out.size());
            out.insert(out.end(), marshalling[section].begin(), marshalling[section].end());
            const auto dataAt = static_cast<std::uint32_t>(out.size());
            out.insert(out.end(), data[section]->begin(), data[section]->end());
            out.resize((out.size() + 3) & ~std::size_t{ 3 });
            const auto size = static_cast<std::uint32_t>(data[section]->size());
            put32(out, record + 4, dataAt);
            put32(out, record + 8, size);
            put32(out, record + 12, size);
            put32(out, record + 16, 4);
            put32(out, record + 20, first16[section]);
            put32(out, record + 24, first8[section]);
            put32(out, record + 28, pointers);
            put32(out, record + 32, static_cast<std::uint32_t>(pointerTables[section].size() / kPointerFixupBytes));
            put32(out, record + 36, marshalAt);
            put32(out, record + 40, static_cast<std::uint32_t>(marshalling[section].size() / kMarshallingFixupBytes));
        }
        put32(out, 36, static_cast<std::uint32_t>(out.size()));
        put32(out, 40, crc32(std::span(out).subspan(kSectionTableOffset)));
        return out;
    }

private:
    std::vector<std::byte>& bufferOf(Object object)
    {
        return object.zone == Zone::Curves ? curves : objects;
    }

    // A member of an inline object is named by its path, such as Layout.BytesPerPixel.
    std::uint32_t address(Object object, std::string_view member) const
    {
        const auto  dot     = member.find('.');
        const auto  head    = member.substr(0, dot);
        const auto& members = membersOf(object.type);
        for (std::size_t index = 0; index < members.size(); ++index)
        {
            if (members[index].name != head)
            {
                continue;
            }
            const auto at = object.offset + layoutOf(object.type).offsets[index];
            if (dot == std::string_view::npos)
            {
                return at;
            }
            if (members[index].kind == Kind::Inline)
            {
                return address({ members[index].type, at }, member.substr(dot + 1));
            }
            break;
        }
        refuse(std::format("Internal error: no member '{}'.", member));
    }

    std::vector<std::byte>                         objects;
    std::vector<std::byte>                         indices;
    std::vector<std::byte>                         pointerArrays;
    std::vector<std::byte>                         vertices;
    std::vector<std::byte>                         curves;
    std::vector<std::pair<std::uint32_t, T>>       curveObjects;
    std::vector<std::byte>                         empty;
    std::vector<std::uint32_t>                     stringSlots;
    std::unordered_map<std::uint32_t, std::string> strings;
    std::vector<Fixup>                             fixups;
};

// ---- Geometry ----

struct Local
{
    std::uint32_t        flags = 0;
    std::array<float, 3> position{};
    std::array<float, 4> orientation{ 0, 0, 0, 1 };
    std::array<float, 9> scaleShear{ 1, 0, 0, 0, 1, 0, 0, 0, 1 };
};

constexpr std::uint32_t kHasPosition    = 1;
constexpr std::uint32_t kHasOrientation = 2;
constexpr std::uint32_t kHasScaleShear  = 4;

Matrix rotationMatrix(const std::array<float, 4>& q)
{
    const double x = q[0], y = q[1], z = q[2], w = q[3];
    Matrix       m = figure::Identity();
    Cell(m, 0, 0)  = 1 - 2 * (y * y + z * z);
    Cell(m, 0, 1)  = 2 * (x * y - z * w);
    Cell(m, 0, 2)  = 2 * (x * z + y * w);
    Cell(m, 1, 0)  = 2 * (x * y + z * w);
    Cell(m, 1, 1)  = 1 - 2 * (x * x + z * z);
    Cell(m, 1, 2)  = 2 * (y * z - x * w);
    Cell(m, 2, 0)  = 2 * (x * z - y * w);
    Cell(m, 2, 1)  = 2 * (y * z + x * w);
    Cell(m, 2, 2)  = 1 - 2 * (x * x + y * y);
    return m;
}

// The local matrix T * R * S.
Matrix localMatrix(const Local& local)
{
    const auto rotation = rotationMatrix(local.orientation);
    Matrix     result   = figure::Identity();
    for (int row = 0; row < 3; ++row)
    {
        for (int column = 0; column < 3; ++column)
        {
            double sum = 0.0;
            for (int inner = 0; inner < 3; ++inner)
            {
                sum += Cell(rotation, row, inner) * local.scaleShear[static_cast<std::size_t>(inner * 3 + column)];
            }
            Cell(result, row, column) = sum;
        }
        Cell(result, row, 3) = local.position[static_cast<std::size_t>(row)];
    }
    return result;
}

using Linear = std::array<std::array<double, 3>, 3>;

double determinant(const Linear& a)
{
    return a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) + a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
}

// The inverse transposed, which a rotation shares with itself.
Linear inverseTransposed(const Linear& a)
{
    const auto d = determinant(a);
    Linear     r{};
    r[0][0] = (a[1][1] * a[2][2] - a[1][2] * a[2][1]) / d;
    r[0][1] = (a[1][2] * a[2][0] - a[1][0] * a[2][2]) / d;
    r[0][2] = (a[1][0] * a[2][1] - a[1][1] * a[2][0]) / d;
    r[1][0] = (a[0][2] * a[2][1] - a[0][1] * a[2][2]) / d;
    r[1][1] = (a[0][0] * a[2][2] - a[0][2] * a[2][0]) / d;
    r[1][2] = (a[0][1] * a[2][0] - a[0][0] * a[2][1]) / d;
    r[2][0] = (a[0][1] * a[1][2] - a[0][2] * a[1][1]) / d;
    r[2][1] = (a[0][2] * a[1][0] - a[0][0] * a[1][2]) / d;
    r[2][2] = (a[0][0] * a[1][1] - a[0][1] * a[1][0]) / d;
    return r;
}

constexpr double kSnap = 1e-7;

// The rotation of the polar decomposition A = R * S for a positive determinant, by averaging R with its inverse
// transpose until it is a rotation.
Linear polarRotation(const Linear& a)
{
    Linear rotation = a;
    for (int step = 0; step < 100; ++step)
    {
        const auto other  = inverseTransposed(rotation);
        double     change = 0.0;
        for (std::size_t row = 0; row < 3; ++row)
        {
            for (std::size_t column = 0; column < 3; ++column)
            {
                const auto next       = 0.5 * (rotation[row][column] + other[row][column]);
                change                = std::max(change, std::abs(next - rotation[row][column]));
                rotation[row][column] = next;
            }
        }
        if (change < 1e-14)
        {
            break;
        }
    }
    return rotation;
}

// Splits a local matrix into position, orientation and scale and shear, so that T * R * S gives it back.
Local decompose(const Matrix& matrix, std::string_view bone)
{
    Local  local;
    Linear a{};
    for (int row = 0; row < 3; ++row)
    {
        for (int column = 0; column < 3; ++column)
        {
            a[static_cast<std::size_t>(row)][static_cast<std::size_t>(column)] = Cell(matrix, row, column);
        }
        const auto value                              = Cell(matrix, row, 3);
        local.position[static_cast<std::size_t>(row)] = std::abs(value) < kSnap ? 0.0F : static_cast<float>(value);
    }
    const auto det = determinant(a);
    if (!std::isfinite(det) || !(std::abs(det) > 1e-12))
    {
        refuse(std::format("The bone '{}' has a zero or non-finite scale.", bone));
    }
    // A mirrored bone (negative determinant) keeps its mirror in the scale and shear. The rotation is the one nearest
    // the identity of those that remain when the mirror is taken out along each axis in turn.
    Linear rotation{};
    if (det > 0)
    {
        rotation = polarRotation(a);
    }
    else
    {
        double best = -4.0;
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            Linear flipped = a;
            for (auto& row : flipped)
            {
                row[axis] = -row[axis];
            }
            const auto candidate = polarRotation(flipped);
            const auto trace     = candidate[0][0] + candidate[1][1] + candidate[2][2];
            if (trace > best + 1e-9)
            {
                best     = trace;
                rotation = candidate;
            }
        }
    }
    Linear shear{};
    for (std::size_t row = 0; row < 3; ++row)
    {
        for (std::size_t column = 0; column < 3; ++column)
        {
            for (std::size_t inner = 0; inner < 3; ++inner)
            {
                shear[row][column] += rotation[inner][row] * a[inner][column];
            }
        }
    }
    double fromIdentity = 0.0;
    for (std::size_t row = 0; row < 3; ++row)
    {
        for (std::size_t column = 0; column < 3; ++column)
        {
            fromIdentity = std::max(fromIdentity, std::abs(shear[row][column] - (row == column ? 1.0 : 0.0)));
        }
    }
    const bool plainScale = fromIdentity < kSnap;
    for (std::size_t row = 0; row < 3; ++row)
    {
        for (std::size_t column = 0; column < 3; ++column)
        {
            local.scaleShear[row * 3 + column] = plainScale ? (row == column ? 1.0F : 0.0F) : static_cast<float>(shear[row][column]);
        }
    }

    double      x = 0, y = 0, z = 0, w = 1;
    const auto& r     = rotation;
    const auto  trace = r[0][0] + r[1][1] + r[2][2];
    if (trace > 0)
    {
        const auto s = std::sqrt(trace + 1) * 2;
        w            = 0.25 * s;
        x            = (r[2][1] - r[1][2]) / s;
        y            = (r[0][2] - r[2][0]) / s;
        z            = (r[1][0] - r[0][1]) / s;
    }
    else if (r[0][0] > r[1][1] && r[0][0] > r[2][2])
    {
        const auto s = std::sqrt(1 + r[0][0] - r[1][1] - r[2][2]) * 2;
        w            = (r[2][1] - r[1][2]) / s;
        x            = 0.25 * s;
        y            = (r[0][1] + r[1][0]) / s;
        z            = (r[0][2] + r[2][0]) / s;
    }
    else if (r[1][1] > r[2][2])
    {
        const auto s = std::sqrt(1 + r[1][1] - r[0][0] - r[2][2]) * 2;
        w            = (r[0][2] - r[2][0]) / s;
        x            = (r[0][1] + r[1][0]) / s;
        y            = 0.25 * s;
        z            = (r[1][2] + r[2][1]) / s;
    }
    else
    {
        const auto s = std::sqrt(1 + r[2][2] - r[0][0] - r[1][1]) * 2;
        w            = (r[1][0] - r[0][1]) / s;
        x            = (r[0][2] + r[2][0]) / s;
        y            = (r[1][2] + r[2][1]) / s;
        z            = 0.25 * s;
    }
    const auto length    = std::sqrt(x * x + y * y + z * z + w * w);
    const auto sign      = w < 0 ? -1.0 : 1.0;
    x                    = sign * x / length;
    y                    = sign * y / length;
    z                    = sign * z / length;
    w                    = sign * w / length;
    const bool plainTurn = std::abs(x) < kSnap && std::abs(y) < kSnap && std::abs(z) < kSnap;
    local.orientation    = plainTurn ? std::array<float, 4>{ 0, 0, 0, 1 } : std::array<float, 4>{ static_cast<float>(x), static_cast<float>(y), static_cast<float>(z), static_cast<float>(w) };

    local.flags = (std::ranges::any_of(local.position, [](float value)
                                       {
                                           return value != 0.0F;
                                       })
                       ? kHasPosition
                       : 0) |
                  (plainTurn ? 0 : kHasOrientation) | (plainScale ? 0 : kHasScaleShear);
    return local;
}

// ---- Skeleton ----

// The convention bone values of a skeleton that does not hold the bone, in the units of the title's own figures,
// as the root bone's children. The camera numbers are copied from the retail leader skeletons and are not scaled.
struct Convention
{
    std::string_view name;
    Local            local;
};

Local conventionLocal(std::array<float, 3> position, std::array<float, 4> orientation, float scale = 1.0F)
{
    Local local;
    local.position    = position;
    local.orientation = orientation;
    local.scaleShear  = { scale, 0, 0, 0, scale, 0, 0, 0, scale };
    local.flags       = kHasPosition | kHasOrientation | (scale != 1.0F ? kHasScaleShear : 0);
    return local;
}

const std::array<Convention, 4>& conventions()
{
    static const std::array<Convention, 4> values = { {
        { "Bone_Camera01", conventionLocal({ 201.39772F, 0.89283872F, 23.783508F }, { 0.48495162F, 0.49005651F, 0.51485944F, 0.50949615F }) },
        { "LeaderHead_POINT", conventionLocal({ 3.5884857F, -36.88689F, 31.019962F }, { 0.5F, 0.5F, 0.5F, 0.5F }) },
        { "Target_PushByLeader", conventionLocal({ -105.16719F, -35.028393F, -22.748367F }, { 0.0F, 0.0F, 0.70710689F, 0.70710671F }) },
        { "_EYE_TARGET", conventionLocal({ 75.154099F, -0.16791256F, 24.146853F }, { 0.70710678F, 0.0F, 0.0F, 0.70710678F }, 2.2384F) },
    } };
    return values;
}

struct OutBone
{
    std::string           name;
    std::int32_t          parent = -1;
    Local                 local;
    std::array<float, 16> inverseWorld{};
    float                 lodError = 0.0F;
};

struct Skeleton
{
    std::vector<OutBone>      bones;
    std::vector<std::int32_t> boneOfInput;
    std::vector<std::string>  added;
};

Matrix scaleMatrix(double scale)
{
    // Glossary: glTF space is Y up, the model's mesh space is Z up. A point (x, y, z) becomes (x, -z, y) times the scale.
    Matrix m{};
    Cell(m, 0, 0) = scale;
    Cell(m, 1, 2) = -scale;
    Cell(m, 2, 1) = scale;
    Cell(m, 3, 3) = 1.0;
    return m;
}

Matrix scaleInverse(double scale)
{
    Matrix m{};
    Cell(m, 0, 0) = 1.0 / scale;
    Cell(m, 2, 1) = -1.0 / scale;
    Cell(m, 1, 2) = 1.0 / scale;
    Cell(m, 3, 3) = 1.0;
    return m;
}

// The model's InitialPlacement as a matrix: a turn of -90 degrees about Z, which takes skeleton space to mesh space.
Matrix placement()
{
    Matrix m{};
    Cell(m, 0, 1) = 1.0;
    Cell(m, 1, 0) = -1.0;
    Cell(m, 2, 2) = 1.0;
    Cell(m, 3, 3) = 1.0;
    return m;
}

Matrix placementInverse()
{
    Matrix m{};
    Cell(m, 0, 1) = -1.0;
    Cell(m, 1, 0) = 1.0;
    Cell(m, 2, 2) = 1.0;
    Cell(m, 3, 3) = 1.0;
    return m;
}

// The InitialPlacement of a model and of its clips.
void setPlacement(Serializer& out, Object object)
{
    const std::array<float, 3> noPosition{};
    const std::array<float, 4> turn{ 0.0F, 0.0F, -0.70710689F, 0.70710671F };
    const std::array<float, 9> noScale{ 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    out.SetTransform(object, "InitialPlacement", kHasOrientation, noPosition, turn, noScale);
}

std::array<float, 16> storage(const Matrix& matrix)
{
    std::array<float, 16> cells{};
    for (std::size_t index = 0; index < 16; ++index)
    {
        cells[index] = static_cast<float>(matrix[index]);
    }
    return cells;
}

bool conventionName(std::string_view name)
{
    return std::ranges::find(kFigureConventionBones, name) != kFigureConventionBones.end();
}

// Ranks the children of the root so that the convention bones come first, in the order the retail skeletons hold them.
std::size_t conventionRank(std::string_view name)
{
    const auto found = std::ranges::find(kFigureConventionBones, name);
    if (found == kFigureConventionBones.end())
    {
        return kFigureConventionBones.size();
    }
    return std::min<std::size_t>(static_cast<std::size_t>(found - kFigureConventionBones.begin()), 3);
}

Skeleton buildSkeleton(const FigureInput& input, double scale)
{
    struct Node
    {
        std::string                name;
        std::int32_t               parent = -1;
        std::optional<std::size_t> input;
        std::optional<Local>       typed;
    };

    if (input.bones.empty() || input.bones.size() > kGr2MaximumBones)
    {
        refuse(std::format("The model has {} bones. It needs 1 to {}.", input.bones.size(), kGr2MaximumBones));
    }
    std::set<std::string_view> names;
    for (std::size_t index = 0; index < input.bones.size(); ++index)
    {
        const auto& bone = input.bones[index];
        if (bone.name.empty() || !names.insert(bone.name).second || bone.parent >= static_cast<std::int32_t>(index) || bone.parent < -1)
        {
            refuse(std::format("The bone {} has no name, a name of another bone, or a parent that does not come before it.", index));
        }
    }

    std::vector<Node>         nodes(1);
    std::vector<std::int32_t> nodeOfInput(input.bones.size(), 0);
    nodes[0].name = std::string(kFigureRootBone);
    for (std::size_t index = 0; index < input.bones.size(); ++index)
    {
        if (input.bones[index].name == kFigureRootBone)
        {
            nodes[0].input = index;
            continue;
        }
        nodeOfInput[index] = static_cast<std::int32_t>(nodes.size());
        nodes.push_back({ input.bones[index].name, 0, index, std::nullopt });
    }
    for (std::size_t index = 0; index < input.bones.size(); ++index)
    {
        const auto& bone = input.bones[index];
        if (nodeOfInput[index] != 0)
        {
            nodes[static_cast<std::size_t>(nodeOfInput[index])].parent = conventionName(bone.name) || bone.parent < 0 ? 0 : nodeOfInput[static_cast<std::size_t>(bone.parent)];
        }
    }
    Skeleton skeleton;
    for (const auto& convention : conventions())
    {
        const bool eye     = convention.name == "_EYE_TARGET";
        const bool present = names.contains(convention.name) || (eye && names.contains("EYE_TARGET"));
        if (!present)
        {
            nodes.push_back({ std::string(convention.name), 0, std::nullopt, convention.local });
            skeleton.added.emplace_back(convention.name);
        }
    }
    if (nodes.size() > kGr2MaximumBones)
    {
        refuse(std::format("The figure has {} bones with the convention bones added. The most the game's tools read is {}.", nodes.size(), kGr2MaximumBones));
    }

    // Parents first, with the convention bones directly after the root.
    std::vector<std::vector<std::int32_t>> children(nodes.size());
    for (std::size_t index = 1; index < nodes.size(); ++index)
    {
        children[static_cast<std::size_t>(nodes[index].parent)].push_back(static_cast<std::int32_t>(index));
    }
    std::ranges::stable_sort(children[0], [&](std::int32_t a, std::int32_t b)
                             {
                                 return conventionRank(nodes[static_cast<std::size_t>(a)].name) < conventionRank(nodes[static_cast<std::size_t>(b)].name);
                             });
    std::vector<std::int32_t> order;
    std::vector<std::int32_t> pending{ 0 };
    while (!pending.empty())
    {
        const auto node = pending.back();
        pending.pop_back();
        order.push_back(node);
        const auto& below = children[static_cast<std::size_t>(node)];
        pending.insert(pending.end(), below.rbegin(), below.rend());
    }

    const auto                toMesh    = scaleMatrix(scale);
    const auto                fromMesh  = scaleInverse(scale);
    const auto                place     = placement();
    const auto                placeBack = placementInverse();
    std::vector<std::int32_t> outOfNode(nodes.size(), -1);
    std::vector<Matrix>       skeletonWorld;
    skeleton.boneOfInput.assign(input.bones.size(), -1);
    for (const auto node : order)
    {
        const auto& item = nodes[static_cast<std::size_t>(node)];
        OutBone     bone;
        bone.name   = item.name;
        bone.parent = item.parent < 0 ? -1 : outOfNode[static_cast<std::size_t>(item.parent)];
        Matrix world;
        Matrix meshWorld;
        if (item.input)
        {
            // Mesh space and skeleton space differ by the model's placement, which every inverse world matrix includes.
            const auto& source = input.bones[*item.input];
            meshWorld          = figure::Multiply(figure::Multiply(toMesh, figure::Widen(source.world)), fromMesh);
            world              = figure::Multiply(placeBack, meshWorld);
        }
        else if (item.typed)
        {
            world     = figure::Multiply(skeletonWorld[static_cast<std::size_t>(bone.parent)], localMatrix(*item.typed));
            meshWorld = figure::Multiply(place, world);
        }
        else
        {
            world     = figure::Identity();
            meshWorld = place;
        }
        if (item.typed)
        {
            bone.local = *item.typed;
        }
        else if (bone.parent < 0)
        {
            bone.local = item.input ? decompose(world, bone.name) : Local{};
        }
        else
        {
            const auto above = figure::InvertAffine(skeletonWorld[static_cast<std::size_t>(bone.parent)]);
            bone.local       = decompose(figure::Multiply(*above, world), bone.name);
        }
        if (bone.parent < 0)
        {
            bone.local.flags |= kHasOrientation;
        }
        if (item.input && input.bones[*item.input].inverseBind)
        {
            bone.inverseWorld = storage(figure::Multiply(figure::Multiply(toMesh, figure::Widen(*input.bones[*item.input].inverseBind)), fromMesh));
        }
        else
        {
            const auto inverse = figure::InvertAffine(meshWorld);
            if (!inverse)
            {
                refuse(std::format("The bone '{}' has a singular transform.", bone.name));
            }
            bone.inverseWorld = storage(*inverse);
        }
        outOfNode[static_cast<std::size_t>(node)] = static_cast<std::int32_t>(skeleton.bones.size());
        if (item.input)
        {
            skeleton.boneOfInput[*item.input] = static_cast<std::int32_t>(skeleton.bones.size());
        }
        skeletonWorld.push_back(world);
        skeleton.bones.push_back(std::move(bone));
    }

    // A leaf is half its own offset and any other bone the longest offset of its children.
    std::vector<float> longestChild(skeleton.bones.size(), 0.0F);
    const auto         length = [](const std::array<float, 3>& v)
    {
        return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    };
    for (const auto& bone : skeleton.bones)
    {
        if (bone.parent >= 0)
        {
            auto& longest = longestChild[static_cast<std::size_t>(bone.parent)];
            longest       = std::max(longest, length(bone.local.position));
        }
    }
    std::vector<bool> hasChild(skeleton.bones.size(), false);
    for (const auto& bone : skeleton.bones)
    {
        if (bone.parent >= 0)
        {
            hasChild[static_cast<std::size_t>(bone.parent)] = true;
        }
    }
    for (std::size_t index = 0; index < skeleton.bones.size(); ++index)
    {
        auto& bone    = skeleton.bones[index];
        bone.lodError = hasChild[index] ? longestChild[index] : 0.5F * length(bone.local.position);
    }
    return skeleton;
}

// ---- Mesh ----

using Vector = std::array<float, 3>;

Vector minus(const Vector& a, const Vector& b)
{
    return { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
}

float dot(const Vector& a, const Vector& b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

// The direction closest to the given one that is perpendicular to the normal, at unit length.
Vector acrossFrom(const Vector& normal, Vector direction)
{
    const auto along = dot(normal, direction);
    for (std::size_t axis = 0; axis < 3; ++axis)
    {
        direction[axis] -= normal[axis] * along;
    }
    const auto length = std::sqrt(dot(direction, direction));
    if (!(length > 1e-12F))
    {
        const std::size_t least = std::abs(normal[0]) <= std::abs(normal[1]) && std::abs(normal[0]) <= std::abs(normal[2]) ? 0 : std::abs(normal[1]) <= std::abs(normal[2]) ? 1
                                                                                                                                                                            : 2;
        direction               = {};
        direction[least]        = 1.0F;
        return acrossFrom(normal, direction);
    }
    return { direction[0] / length, direction[1] / length, direction[2] / length };
}

struct MeshVertex
{
    Vector                      position{};
    Vector                      normal{};
    std::array<float, 2>        uv{};
    std::array<std::uint8_t, 4> bones{};
    std::array<std::uint8_t, 4> weights{};
};

struct Frame
{
    Vector tangent{};
    Vector binormal{};
};

// Tangent and binormal are the negated directions in which U and V grow across a vertex's triangles, as the other
// writers of this library write them.
std::vector<Frame> surfaceFrames(const std::vector<MeshVertex>& vertices, const std::vector<std::uint32_t>& indices)
{
    std::vector<Frame> frames(vertices.size());
    for (std::size_t at = 0; at < indices.size(); at += 3)
    {
        const auto& a     = vertices[indices[at]];
        const auto& b     = vertices[indices[at + 1]];
        const auto& c     = vertices[indices[at + 2]];
        const auto  edge1 = minus(b.position, a.position);
        const auto  edge2 = minus(c.position, a.position);
        const auto  du1   = b.uv[0] - a.uv[0];
        const auto  dv1   = b.uv[1] - a.uv[1];
        const auto  du2   = c.uv[0] - a.uv[0];
        const auto  dv2   = c.uv[1] - a.uv[1];
        const auto  det   = du1 * dv2 - du2 * dv1;
        if (std::abs(det) < 1e-12F)
        {
            continue;
        }
        for (std::size_t corner = 0; corner < 3; ++corner)
        {
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                frames[indices[at + corner]].tangent[axis] -= (edge1[axis] * dv2 - edge2[axis] * dv1) / det;
                frames[indices[at + corner]].binormal[axis] -= (edge2[axis] * du1 - edge1[axis] * du2) / det;
            }
        }
    }
    for (std::size_t index = 0; index < frames.size(); ++index)
    {
        const auto& normal  = vertices[index].normal;
        const auto  tangent = acrossFrom(normal, frames[index].tangent);
        // The binormal is the third axis of the frame, so it is perpendicular to the normal and the tangent whatever the
        // texture coordinates skew to. The V direction only decides which way it points.
        Vector     third{ normal[1] * tangent[2] - normal[2] * tangent[1], normal[2] * tangent[0] - normal[0] * tangent[2], normal[0] * tangent[1] - normal[1] * tangent[0] };
        const auto length = std::sqrt(dot(third, third));
        const auto facing = dot(third, frames[index].binormal) < 0.0F ? -1.0F : 1.0F;
        for (auto& component : third)
        {
            component = facing * component / length;
        }
        frames[index] = { tangent, third };
    }
    return frames;
}

struct Influence
{
    std::uint32_t bone   = 0;
    std::uint32_t weight = 0;
};

// Up to four influences with weights that add up to 255, largest first.
std::vector<Influence> quantize(const FigureVertex& vertex, const std::vector<std::int32_t>& boneOfInput, std::size_t number)
{
    std::vector<std::pair<std::uint32_t, double>> merged;
    for (std::size_t lane = 0; lane < 4; ++lane)
    {
        if (!std::isfinite(vertex.weights[lane]) || vertex.weights[lane] < 0.0F)
        {
            refuse(std::format("Vertex {} has a weight that is negative or not a finite number.", number));
        }
        if (vertex.weights[lane] == 0.0F)
        {
            continue;
        }
        if (vertex.joints[lane] >= boneOfInput.size())
        {
            refuse(std::format("Vertex {} names a bone the model does not have.", number));
        }
        const auto bone  = static_cast<std::uint32_t>(boneOfInput[vertex.joints[lane]]);
        const auto found = std::ranges::find(merged, bone, &std::pair<std::uint32_t, double>::first);
        if (found == merged.end())
        {
            merged.emplace_back(bone, vertex.weights[lane]);
        }
        else
        {
            found->second += vertex.weights[lane];
        }
    }
    if (merged.empty())
    {
        refuse(std::format("Vertex {} has no weight on any bone.", number));
    }
    std::ranges::stable_sort(merged, std::greater{}, &std::pair<std::uint32_t, double>::second);
    const auto             total = std::accumulate(merged.begin(), merged.end(), 0.0, [](double sum, const auto& item)
                                                   {
                                           return sum + item.second;
                                                   });
    std::vector<Influence> result;
    std::vector<double>    remainder;
    std::uint32_t          sum = 0;
    for (const auto& [bone, weight] : merged)
    {
        const auto exact = weight / total * 255.0;
        result.push_back({ bone, static_cast<std::uint32_t>(std::floor(exact)) });
        remainder.push_back(exact - std::floor(exact));
        sum += result.back().weight;
    }
    while (sum < 255)
    {
        const auto best = static_cast<std::size_t>(std::ranges::max_element(remainder) - remainder.begin());
        ++result[best].weight;
        remainder[best] = -1.0;
        ++sum;
    }
    std::erase_if(result, [](const Influence& item)
                  {
                      return item.weight == 0;
                  });
    std::ranges::stable_sort(result, std::greater{}, &Influence::weight);
    return result;
}

// ---- Materials ----

const char* techniqueName(FigureTechnique technique)
{
    return technique == FigureTechnique::EyeOverlay ? "CivCon_Leaderhead_Eye_Overlay_Skin" : "CivCon_LeaderHead_Skin";
}

// Every texture file name a technique reads, with the role that names it. A role the technique has no slot for is a mistake.
void checkRoles(const FigureMaterial& material)
{
    const auto& textures = material.textures;
    const bool  eye      = material.technique == FigureTechnique::EyeOverlay;
    if (eye && (!textures.sss.empty() || !textures.sref.empty() || !textures.rim.empty()))
    {
        refuse(std::format("The material '{}' is an eye overlay, which has no sss, sref or rim texture.", material.name));
    }
    if (!eye && !textures.env.empty())
    {
        refuse(std::format("The material '{}' is not an eye overlay, so it has no env texture.", material.name));
    }
}

Object buildMaterial(Serializer& out, const FigureMaterial& material, std::size_t& mapNumber)
{
    checkRoles(material);
    const auto  top      = out.Alloc(T::Material);
    const auto& textures = material.textures;
    const bool  eye      = material.technique == FigureTechnique::EyeOverlay;
    out.SetString(top, "Name", material.name);
    if (!textures.base.empty())
    {
        const auto map     = out.Alloc(T::MaterialMap);
        const auto inner   = out.Alloc(T::Material);
        const auto bitmap  = out.Alloc(T::BitmapExt);
        const auto texture = out.Alloc(T::Texture);
        out.SetString(map, "Usage", "Base");
        out.SetReference(map, "Map", inner);
        out.SetString(inner, "Name", std::format("Map #{}", ++mapNumber));
        out.SetReference(inner, "Texture", texture);
        out.SetVariant(inner, "ExtendedData", T::BitmapExt, bitmap);
        out.SetString(texture, "FromFileName", textures.base);
        out.SetInt(texture, "Encoding", 1);
        for (std::uint32_t component = 0; component < 4; ++component)
        {
            out.SetInt(texture, "Layout.ShiftForComponent", component * 8, component);
            out.SetInt(texture, "Layout.BitsForComponent", 8, component);
        }
        out.SetInt(texture, "Layout.BytesPerPixel", 4);
        const std::array<float, 9> identity{ 1, 0, 0, 0, 1, 0, 0, 0, 1 };
        out.SetFloats(bitmap, "UVWTransform", identity);
        out.SetInt(bitmap, "UVWTiling", 3);
        out.SetInt(bitmap, "UVWChannel", 1);
        out.SetString(bitmap, "bitmap", textures.base);
        out.SetString(bitmap, "File Name", textures.base);
        out.SetString(bitmap, "typeName", "Bitmap");
        out.SetArray(top, "Maps", map, 1);
    }

    const auto extension = out.Alloc(eye ? T::EyeMaterialExt : T::SkinMaterialExt);
    out.SetString(extension, "Shader Name", "Gamebryo Shader");
    out.SetString(extension, "typeName", "Standard");
    out.SetInt(extension, "TestRef", 0);
    out.SetInt(extension, "Source Blend", 6);
    out.SetInt(extension, "Dest Blend", 7);
    out.SetInt(extension, "TestMode", 4);
    out.SetInt(extension, "AlphaTestEnable", 1);
    out.SetInt(extension, "No Sorter", 1);
    out.SetString(extension, "CustomShader", techniqueName(material.technique));
    const auto attributes = out.Alloc(eye ? T::EyeAttributes : T::SkinAttributes);
    out.SetArray(attributes, "f4WShaderAlphas", 40, Zone::Objects, out.AllocWords(40));
    out.SetArray(attributes, "f4WShaderOffsets", 40, Zone::Objects, out.AllocWords(40));
    out.SetString(attributes, "TechniqueName", techniqueName(material.technique));
    if (eye)
    {
        out.SetInt(attributes, "T_NormalMapIndex", 1);
        out.SetString(attributes, "ShaderFilename1", textures.normal);
        out.SetInt(attributes, "T_EnvIndex", 2);
        out.SetString(attributes, "ShaderFilename2", textures.env);
    }
    else
    {
        for (const auto* member : { "f3RimHappyColorAlpha", "f3RimNeutralColorAlpha", "f3RimAngryColorAlpha" })
        {
            out.SetFloat(attributes, member, 1.0F);
        }
        out.SetInt(attributes, "T_EnvCUBE_AIndex", 0);
        out.SetInt(attributes, "T_NormalMapIndex", 1);
        out.SetString(attributes, "ShaderFilename1", textures.normal);
        out.SetInt(attributes, "T_SSSMaskIndex", 2);
        out.SetString(attributes, "ShaderFilename2", textures.sss);
        out.SetInt(attributes, "T_SREFIndex", 3);
        out.SetString(attributes, "ShaderFilename3", textures.sref);
        out.SetInt(attributes, "T_DiffuseCUBEIndex", 4);
        out.SetInt(attributes, "T_EnvCUBE_BIndex", 8);
        out.SetInt(attributes, "T_EnvCUBE_CIndex", 9);
        out.SetInt(attributes, "T_EnvCUBE_DIndex", 10);
        out.SetInt(attributes, "T_RimModIndex", 5);
        out.SetString(attributes, "ShaderFilename5", textures.rim);
    }
    out.SetReference(extension, "NiShaderCustAttribs", attributes);
    out.SetVariant(top, "ExtendedData", eye ? T::EyeMaterialExt : T::SkinMaterialExt, extension);
    return top;
}

bool finiteAll(std::span<const float> values)
{
    return std::ranges::all_of(values, [](float value)
                               {
                                   return std::isfinite(value);
                               });
}

// Every float the writer stores comes from the input or from arithmetic on it, so a direct caller is checked here and the
// derived values after they are narrowed to float.
void checkInput(const FigureInput& input)
{
    for (std::size_t index = 0; index < input.bones.size(); ++index)
    {
        const auto& bone = input.bones[index];
        if (!finiteAll(bone.world) || (bone.inverseBind && !finiteAll(*bone.inverseBind)))
        {
            refuse(std::format("Bone {} has a matrix with a value that is not a finite number.", index));
        }
    }
    for (std::size_t index = 0; index < input.vertices.size(); ++index)
    {
        const auto& vertex = input.vertices[index];
        if (!finiteAll(vertex.position) || !finiteAll(vertex.normal) || !finiteAll(vertex.textureCoordinate) || !finiteAll(vertex.weights))
        {
            refuse(std::format("Vertex {} has a value that is not a finite number.", index));
        }
    }
}

void checkSkeleton(const Skeleton& skeleton)
{
    for (const auto& bone : skeleton.bones)
    {
        if (!finiteAll(bone.local.position) || !finiteAll(bone.local.orientation) || !finiteAll(bone.local.scaleShear) || !finiteAll(bone.inverseWorld) || !std::isfinite(bone.lodError))
        {
            refuse(std::format("The bone '{}' has a transform that does not fit a float. Its translation or scale is too large.", bone.name));
        }
    }
}

// ---- Clips ----

constexpr float kCurveTolerance = 1e-6F;

// The median of the gaps between samples, or a thirtieth of a second for a single sample.
float timeStepOf(std::span<const float> times)
{
    if (times.size() < 2)
    {
        return 1.0F / 30.0F;
    }
    std::vector<double> gaps;
    for (std::size_t index = 1; index < times.size(); ++index)
    {
        gaps.push_back(static_cast<double>(times[index]) - times[index - 1]);
    }
    std::ranges::sort(gaps);
    const auto middle = gaps.size() / 2;
    return static_cast<float>(gaps.size() % 2 == 1 ? gaps[middle] : 0.5 * (gaps[middle - 1] + gaps[middle]));
}

// The time grid of a clip: sample times from 0, knots, the step, and the system that makes a curve pass through every sample.
struct Fit
{
    std::vector<float> times;
    std::vector<float> knots;
    float              timeStep = 0.0F;
    // For each sample, the weights of controls j - 1, j and j + 1 in the curve's value at that sample's time.
    std::vector<std::array<double, 3>> rows;
};

double ratio(double numerator, double denominator)
{
    return std::abs(denominator) < 1e-12 ? 0.0 : numerator / denominator;
}

// Knots sit half a step before each sample, with the first at 0 and the last at the last sample. The weights are those
// the pose code's degree 2 evaluation gives the three controls it blends at a time. A control row of the first and last
// sample is the sample itself.
Fit makeFit(const FigureAnimation& animation)
{
    const auto samples = animation.times.size();
    Fit        fit;
    fit.times.resize(samples);
    fit.knots.resize(samples);
    for (std::size_t sample = 0; sample < samples; ++sample)
    {
        const double time     = static_cast<double>(animation.times[sample]) - animation.times[0];
        const double previous = sample > 0 ? static_cast<double>(animation.times[sample - 1]) - animation.times[0] : 0.0;
        fit.times[sample]     = static_cast<float>(time);
        fit.knots[sample]     = sample == 0 ? 0.0F : sample + 1 == samples ? fit.times[sample]
                                                                           : static_cast<float>(time - (time - previous) / 2.0);
        if (!std::isfinite(fit.times[sample]) || !std::isfinite(fit.knots[sample]) || (sample > 0 && !(fit.times[sample] > fit.times[sample - 1] && fit.knots[sample] > fit.knots[sample - 1])))
        {
            refuse(std::format("The sample times of the animation '{}' are too close together or too far apart for a curve.", animation.name));
        }
    }
    fit.timeStep = timeStepOf(fit.times);
    if (!std::isfinite(fit.timeStep) || !(fit.timeStep > 0.0F) || (samples > 1 && !(fit.times.back() > 0.0F)))
    {
        refuse(std::format("The animation '{}' has a duration or time step that is not a positive number.", animation.name));
    }

    fit.rows.assign(samples, { 0.0, 1.0, 0.0 });
    for (std::size_t sample = 1; sample + 1 < samples; ++sample)
    {
        const double time   = fit.times[sample];
        const auto&  knots  = fit.knots;
        const auto   found  = static_cast<std::size_t>(std::ranges::find_if(knots, [&](float knot)
                                                                            {
                                                                             return knot > fit.times[sample];
                                                                            }) -
                                                       knots.begin());
        const auto   center = std::min(found, samples - 1);
        const auto   knot   = [&](std::size_t back)
        {
            return static_cast<double>(knots[center >= back ? center - back : 0]);
        };
        const double                     next    = knots[std::min(center + 1, samples - 1)];
        const double                     l0      = ratio(time - knot(1), knot(0) - knot(1));
        const double                     l1First = ratio(time - knot(2), knot(0) - knot(2));
        const double                     l1Next  = ratio(time - knot(1), next - knot(1));
        const double                     lower   = (l1First + l0) - l0 * l1First;
        const std::array<std::size_t, 3> sources{ center >= 2 ? center - 2 : 0, center >= 1 ? center - 1 : 0, center };
        const std::array<double, 3>      weights{ 1.0 - lower, lower - l0 * l1Next, l0 * l1Next };
        fit.rows[sample] = { 0.0, 0.0, 0.0 };
        for (std::size_t lane = 0; lane < 3; ++lane)
        {
            const auto column = static_cast<std::ptrdiff_t>(sources[lane]) - static_cast<std::ptrdiff_t>(sample) + 1;
            if (column < 0 || column > 2)
            {
                refuse(std::format("The sample times of the animation '{}' are too close together for a curve.", animation.name));
            }
            fit.rows[sample][static_cast<std::size_t>(column)] += weights[lane];
        }
    }
    return fit;
}

// Solves the tridiagonal system of the fit for the controls, a column of the values at a time, by elimination with
// partial pivoting.
std::vector<float> fitControls(const Fit& fit, std::span<const float> values, std::size_t dimension)
{
    const auto          n = fit.rows.size();
    std::vector<double> lowerBand(n - 1);
    std::vector<double> diagonal(n);
    std::vector<double> upperBand(n - 1);
    std::vector<double> b(values.begin(), values.end());
    for (std::size_t row = 0; row < n; ++row)
    {
        diagonal[row] = fit.rows[row][1];
        if (row + 1 < n)
        {
            lowerBand[row] = fit.rows[row + 1][0];
            upperBand[row] = fit.rows[row][2];
        }
    }
    const auto subtract = [&](std::size_t from, std::size_t to, double factor)
    {
        for (std::size_t axis = 0; axis < dimension; ++axis)
        {
            b[to * dimension + axis] -= factor * b[from * dimension + axis];
        }
    };
    for (std::size_t row = 0; row + 1 < n; ++row)
    {
        if (std::abs(diagonal[row]) >= std::abs(lowerBand[row]))
        {
            if (diagonal[row] == 0.0)
            {
                refuse("The curve of the clip cannot be fitted to its samples.");
            }
            const double factor = lowerBand[row] / diagonal[row];
            diagonal[row + 1] -= factor * upperBand[row];
            subtract(row, row + 1, factor);
            if (row + 2 < n)
            {
                lowerBand[row] = 0.0;
            }
        }
        else
        {
            const double factor = diagonal[row] / lowerBand[row];
            diagonal[row]       = lowerBand[row];
            const double moved  = diagonal[row + 1];
            diagonal[row + 1]   = upperBand[row] - factor * moved;
            if (row + 2 < n)
            {
                lowerBand[row]     = upperBand[row + 1];
                upperBand[row + 1] = -factor * lowerBand[row];
            }
            upperBand[row] = moved;
            for (std::size_t axis = 0; axis < dimension; ++axis)
            {
                std::swap(b[row * dimension + axis], b[(row + 1) * dimension + axis]);
            }
            subtract(row, row + 1, factor);
        }
    }
    if (std::ranges::any_of(diagonal, [](double value)
                            {
                                return value == 0.0;
                            }))
    {
        refuse("The curve of the clip cannot be fitted to its samples.");
    }
    for (std::size_t axis = 0; axis < dimension; ++axis)
    {
        for (std::size_t row = n; row > 0; --row)
        {
            const auto at  = row - 1;
            double     sum = b[at * dimension + axis];
            if (at + 1 < n)
            {
                sum -= upperBand[at] * b[(at + 1) * dimension + axis];
            }
            if (at + 2 < n)
            {
                sum -= lowerBand[at] * b[(at + 2) * dimension + axis];
            }
            b[at * dimension + axis] = sum / diagonal[at];
        }
    }
    std::vector<float> controls(b.size());
    for (std::size_t index = 0; index < b.size(); ++index)
    {
        controls[index] = static_cast<float>(b[index]);
        if (!std::isfinite(controls[index]))
        {
            refuse("The curve of the clip has a control that does not fit a float.");
        }
    }
    return controls;
}

// Writes the curve of one dimension count into the track holder. A curve within the tolerance of the identity, when one is
// given, is DaIdentity. One within it of its first sample is a constant. Any other is DaK32fC32f of degree 2, with
// controls that make it pass through every sample.
void writeCurve(Serializer& out, Object track, std::string_view holder, std::size_t dimension, std::span<const float> values, const Fit& fit, std::span<const float> identity)
{
    const auto samples = values.size() / dimension;
    const auto within  = [&](std::span<const float> reference)
    {
        for (std::size_t sample = 0; sample < samples; ++sample)
        {
            for (std::size_t axis = 0; axis < dimension; ++axis)
            {
                if (std::abs(values[sample * dimension + axis] - reference[axis]) > kCurveTolerance)
                {
                    return false;
                }
            }
        }
        return true;
    };
    const auto place = [&](T type, std::string_view codec, std::uint8_t format, std::uint8_t degree)
    {
        const auto curve = out.AllocCurve(type);
        out.SetByte(curve, std::format("CurveDataHeader_{}.Format", codec), format);
        out.SetByte(curve, std::format("CurveDataHeader_{}.Degree", codec), degree);
        out.SetVariant(track, std::format("{}.CurveData", holder), type, curve);
        return curve;
    };
    const auto array = [&](Object curve, std::string_view member, std::span<const float> numbers)
    {
        const auto items = out.Alloc(T::Real32Item, static_cast<std::uint32_t>(numbers.size()));
        out.SetFloats(items, "Real32", numbers);
        out.SetArray(curve, member, items, static_cast<std::uint32_t>(numbers.size()));
    };
    if (!identity.empty() && within(identity))
    {
        const auto curve = place(T::CurveDaIdentity, "DaIdentity", 2, 0);
        out.SetInt16(curve, "Dimension", static_cast<std::uint16_t>(dimension));
    }
    else if (within(values.first(dimension)))
    {
        const auto first = values.first(dimension);
        if (dimension == 3)
        {
            out.SetFloats(place(T::CurveD3Constant32f, "D3Constant32f", 4, 0), "Controls", first);
        }
        else if (dimension == 4)
        {
            out.SetFloats(place(T::CurveD4Constant32f, "D4Constant32f", 5, 0), "Controls", first);
        }
        else
        {
            array(place(T::CurveDaConstant32f, "DaConstant32f", 3, 0), "Controls", first);
        }
    }
    else
    {
        const auto curve = place(T::CurveDaK32fC32f, "DaK32fC32f", 1, 2);
        array(curve, "Knots", fit.knots);
        array(curve, "Controls", fitControls(fit, values, dimension));
    }
}

struct TrackSeries
{
    std::vector<float> orientation;
    std::vector<float> position;
    std::vector<float> scaleShear;
};

void checkAnimation(const FigureInput& input, const FigureAnimation& animation)
{
    const auto samples = animation.times.size();
    if (animation.name.empty())
    {
        refuse("The animation has no name.");
    }
    if (samples == 0 || samples > kFigureMaximumSamples || animation.worlds.size() != samples)
    {
        refuse(std::format("The animation '{}' has {} samples. It needs 1 to {}, each with its bone matrices.", animation.name, animation.worlds.size(), kFigureMaximumSamples));
    }
    for (std::size_t sample = 0; sample < samples; ++sample)
    {
        if (!std::isfinite(animation.times[sample]) || (sample > 0 && !(animation.times[sample] > animation.times[sample - 1])))
        {
            refuse(std::format("The animation '{}' has sample times that are not finite and strictly increasing.", animation.name));
        }
        if (animation.worlds[sample].size() != input.bones.size())
        {
            refuse(std::format("Sample {} of the animation '{}' does not hold one matrix for each of the {} bones.", sample, animation.name, input.bones.size()));
        }
        for (const auto& world : animation.worlds[sample])
        {
            if (!finiteAll(world))
            {
                refuse(std::format("Sample {} of the animation '{}' has a matrix with a value that is not a finite number.", sample, animation.name));
            }
        }
    }
}

} // namespace

std::expected<FigureGr2Result, std::string> BuildFigureGr2(const FigureInput& input, const FigureGr2Request& request)
try
{
    if (!(request.scale > 0.0) || !std::isfinite(request.scale))
    {
        refuse("The scale must be a positive number.");
    }
    if (input.vertices.empty() || input.vertices.size() > kFigureMaximumVertices)
    {
        refuse(std::format("The model has {} vertices. It needs 1 to {}.", input.vertices.size(), kFigureMaximumVertices));
    }
    if (input.groups.empty() || input.groups.size() > kGr2MaximumTriangleGroups)
    {
        refuse("The model needs 1 to 4096 triangle groups.");
    }
    checkInput(input);
    const auto skeleton = buildSkeleton(input, request.scale);
    checkSkeleton(skeleton);

    // Mesh space is the artist's space with Z up: a glTF point (x, y, z) becomes (x, -z, y) times the scale.
    std::vector<MeshVertex>             vertices(input.vertices.size());
    std::vector<std::vector<Influence>> influences(input.vertices.size());
    std::vector<bool>                   used(skeleton.bones.size(), false);
    for (std::size_t index = 0; index < vertices.size(); ++index)
    {
        const auto& source = input.vertices[index];
        auto&       target = vertices[index];
        const auto  scale  = static_cast<float>(request.scale);
        target.position    = { source.position[0] * scale, -source.position[2] * scale, source.position[1] * scale };
        const Vector normal{ source.normal[0], -source.normal[2], source.normal[1] };
        const auto   length = std::sqrt(dot(normal, normal));
        for (const auto value : { target.position[0], target.position[1], target.position[2], length })
        {
            if (!std::isfinite(value))
            {
                refuse(std::format("Vertex {} has a value that is not a finite number.", index));
            }
        }
        if (!(length > 1e-6F))
        {
            refuse(std::format("Vertex {} has a normal of no length.", index));
        }
        target.normal     = { normal[0] / length, normal[1] / length, normal[2] / length };
        target.uv         = source.textureCoordinate;
        influences[index] = quantize(source, skeleton.boneOfInput, index);
        for (const auto& influence : influences[index])
        {
            used[influence.bone] = true;
        }
    }
    std::vector<std::uint32_t> bindingBones;
    std::vector<std::int32_t>  bindingOf(skeleton.bones.size(), -1);
    for (std::size_t bone = 0; bone < used.size(); ++bone)
    {
        if (used[bone])
        {
            bindingOf[bone] = static_cast<std::int32_t>(bindingBones.size());
            bindingBones.push_back(static_cast<std::uint32_t>(bone));
        }
    }
    if (bindingBones.size() > kFigureMaximumBindings)
    {
        refuse(std::format("The model deforms {} bones. A vertex can name at most {}.", bindingBones.size(), kFigureMaximumBindings));
    }
    for (std::size_t index = 0; index < vertices.size(); ++index)
    {
        for (std::size_t lane = 0; lane < influences[index].size(); ++lane)
        {
            vertices[index].bones[lane]   = static_cast<std::uint8_t>(bindingOf[influences[index][lane].bone]);
            vertices[index].weights[lane] = static_cast<std::uint8_t>(influences[index][lane].weight);
        }
    }

    std::vector<std::uint32_t> indices;
    for (const auto& group : input.groups)
    {
        if (group.indices.empty() || group.indices.size() % 3 != 0)
        {
            refuse("A triangle group has no triangles or a partial one.");
        }
        for (const auto index : group.indices)
        {
            if (index >= vertices.size())
            {
                refuse("A triangle group has an index past the vertices.");
            }
        }
        indices.insert(indices.end(), group.indices.begin(), group.indices.end());
    }
    if (indices.size() > kGr2MaximumIndices)
    {
        refuse("The model has too many triangles.");
    }
    const auto frames = surfaceFrames(vertices, indices);

    // The box of a binding holds its vertices in the bone's own space, found by the row vector times the inverse world.
    std::vector<std::optional<std::pair<Vector, Vector>>> boxes(bindingBones.size());
    for (std::size_t index = 0; index < vertices.size(); ++index)
    {
        for (const auto& influence : influences[index])
        {
            const auto& m = skeleton.bones[influence.bone].inverseWorld;
            const auto& p = vertices[index].position;
            Vector      local{};
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                local[axis] = p[0] * m[axis] + p[1] * m[4 + axis] + p[2] * m[8 + axis] + m[12 + axis];
            }
            auto& box = boxes[static_cast<std::size_t>(bindingOf[influence.bone])];
            if (!box)
            {
                box.emplace(local, local);
            }
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                box->first[axis]  = std::min(box->first[axis], local[axis]);
                box->second[axis] = std::max(box->second[axis], local[axis]);
            }
        }
    }

    for (const auto& box : boxes)
    {
        if (box && (!finiteAll(box->first) || !finiteAll(box->second)))
        {
            refuse("A bone's box does not fit a float. The model is too large for its scale.");
        }
    }

    Serializer out;
    const auto root = out.Alloc(T::FileInfo);
    out.SetString(root, "FromFileName", request.sourceName);

    std::vector<Object>        materials;
    std::vector<std::string>   materialNames;
    std::vector<std::uint32_t> groupMaterial;
    std::size_t                mapNumber = 0;
    for (const auto& group : input.groups)
    {
        auto found = std::ranges::find(materialNames, group.material);
        if (found == materialNames.end())
        {
            const auto entry = std::ranges::find(request.materials, group.material, &FigureMaterial::name);
            if (entry == request.materials.end())
            {
                refuse(std::format("The material '{}' has no description.", group.material));
            }
            materials.push_back(buildMaterial(out, *entry, mapNumber));
            materialNames.push_back(group.material);
            found = materialNames.end() - 1;
        }
        groupMaterial.push_back(static_cast<std::uint32_t>(found - materialNames.begin()));
    }
    if (materials.size() > kGr2MaximumMaterials)
    {
        refuse("The model has too many materials.");
    }

    const auto skeletonObject = out.Alloc(T::Skeleton);
    out.SetString(skeletonObject, "Name", kFigureRootBone);
    out.SetInt(skeletonObject, "LODType", 1);
    const auto boneArray = out.Alloc(T::Bone, static_cast<std::uint32_t>(skeleton.bones.size()));
    out.SetArray(skeletonObject, "Bones", boneArray, static_cast<std::uint32_t>(skeleton.bones.size()));
    for (std::size_t index = 0; index < skeleton.bones.size(); ++index)
    {
        const auto& bone   = skeleton.bones[index];
        const auto  object = Serializer::Element(boneArray, static_cast<std::uint32_t>(index));
        out.SetString(object, "Name", bone.name);
        out.SetInt(object, "ParentIndex", static_cast<std::uint32_t>(bone.parent));
        out.SetTransform(object, "Transform", bone.local.flags, bone.local.position, bone.local.orientation, bone.local.scaleShear);
        out.SetFloats(object, "InverseWorldTransform", bone.inverseWorld);
        out.SetFloat(object, "LODError", bone.lodError);
        if (bone.name == kFigureCameraBone)
        {
            const auto extension = out.Alloc(T::BoneExt);
            const auto masks     = out.Alloc(T::TrackMasks);
            const auto camera    = out.Alloc(T::CameraInfo);
            out.SetFloat(masks, "TrackMaskGlobalLayer", 0.0F);
            out.SetFloat(masks, "TrackMaskcamera", 1.0F);
            out.SetString(camera, "typeName", "SimpleCamera");
            out.SetInt(camera, "Orthographic", 0);
            out.SetFloat(camera, "FOV", 0.559767723F);
            out.SetFloat(camera, "Target Distance", 160.0F);
            out.SetFloat(camera, "Near Clip Distance", 1.0F);
            out.SetFloat(camera, "Far Clip Distance", 1000.0F);
            out.SetFloat(camera, "Near Environment Range", 0.0F);
            out.SetFloat(camera, "Far Environment Range", 1000.0F);
            out.SetReference(extension, "GrannyTrackMasks", masks);
            out.SetReference(extension, "CameraInfo", camera);
            out.SetVariant(object, "ExtendedData", T::BoneExt, extension);
        }
    }

    const auto vertexData = out.Alloc(T::VertexData);
    out.SetVertices(vertexData, "Vertices", static_cast<std::uint32_t>(vertices.size()));
    const auto componentNames = out.Alloc(T::StringItem, 6);
    out.SetArray(vertexData, "VertexComponentNames", componentNames, 6);
    auto& vertexBytes = out.Vertices();
    vertexBytes.resize(vertices.size() * kVertexBytes);
    for (std::size_t index = 0; index < vertices.size(); ++index)
    {
        const auto&                 vertex   = vertices[index];
        const auto                  at       = index * kVertexBytes;
        const std::array<float, 3>  position = vertex.position;
        const std::array<float, 11> values{ vertex.normal[0], vertex.normal[1], vertex.normal[2], frames[index].tangent[0], frames[index].tangent[1], frames[index].tangent[2], frames[index].binormal[0], frames[index].binormal[1], frames[index].binormal[2], vertex.uv[0], vertex.uv[1] };
        for (std::size_t axis = 0; axis < 3; ++axis)
        {
            put32(vertexBytes, at + axis * 4, std::bit_cast<std::uint32_t>(position[axis]));
        }
        for (std::size_t lane = 0; lane < 4; ++lane)
        {
            vertexBytes[at + 12 + lane] = static_cast<std::byte>(vertex.weights[lane]);
            vertexBytes[at + 16 + lane] = static_cast<std::byte>(vertex.bones[lane]);
        }
        for (std::size_t value = 0; value < 11; ++value)
        {
            put32(vertexBytes, at + 20 + value * 4, std::bit_cast<std::uint32_t>(values[value]));
        }
    }

    const auto topology = out.Alloc(T::TriTopology);
    const auto groups   = out.Alloc(T::TriGroup, static_cast<std::uint32_t>(input.groups.size()));
    out.SetArray(topology, "Groups", groups, static_cast<std::uint32_t>(input.groups.size()));
    std::uint32_t first = 0;
    for (std::size_t index = 0; index < input.groups.size(); ++index)
    {
        const auto object = Serializer::Element(groups, static_cast<std::uint32_t>(index));
        const auto count  = static_cast<std::uint32_t>(input.groups[index].indices.size() / 3);
        out.SetInt(object, "MaterialIndex", groupMaterial[index]);
        out.SetInt(object, "TriFirst", first);
        out.SetInt(object, "TriCount", count);
        first += count;
    }
    out.SetIndices(indices);
    out.SetArray(topology, "Indices16", static_cast<std::uint32_t>(indices.size()), Zone::Indices, 0);

    const auto mesh = out.Alloc(T::Mesh);
    out.SetString(mesh, "Name", input.meshName.empty() ? "mesh" : input.meshName);
    out.SetReference(mesh, "PrimaryVertexData", vertexData);
    out.SetReference(mesh, "PrimaryTopology", topology);
    const auto materialBindings = out.Alloc(T::MaterialBinding, static_cast<std::uint32_t>(materials.size()));
    out.SetArray(mesh, "MaterialBindings", materialBindings, static_cast<std::uint32_t>(materials.size()));
    for (std::size_t index = 0; index < materials.size(); ++index)
    {
        out.SetReference(Serializer::Element(materialBindings, static_cast<std::uint32_t>(index)), "Material", materials[index]);
    }
    const auto boneBindings = out.Alloc(T::BoneBinding, static_cast<std::uint32_t>(bindingBones.size()));
    out.SetArray(mesh, "BoneBindings", boneBindings, static_cast<std::uint32_t>(bindingBones.size()));
    for (std::size_t index = 0; index < bindingBones.size(); ++index)
    {
        const auto object = Serializer::Element(boneBindings, static_cast<std::uint32_t>(index));
        out.SetString(object, "BoneName", skeleton.bones[bindingBones[index]].name);
        out.SetFloats(object, "OBBMin", boxes[index]->first);
        out.SetFloats(object, "OBBMax", boxes[index]->second);
    }

    const auto model = out.Alloc(T::Model);
    out.SetString(model, "Name", kFigureRootBone);
    out.SetReference(model, "Skeleton", skeletonObject);
    setPlacement(out, model);
    const auto meshBinding = out.Alloc(T::MeshBinding);
    out.SetReference(meshBinding, "Mesh", mesh);
    out.SetArray(model, "MeshBindings", meshBinding, 1);

    out.SetPointerArray(root, "Materials", materials);
    const std::array<Object, 1> skeletons{ skeletonObject };
    const std::array<Object, 1> vertexDatas{ vertexData };
    const std::array<Object, 1> topologies{ topology };
    const std::array<Object, 1> meshes{ mesh };
    const std::array<Object, 1> models{ model };
    out.SetPointerArray(root, "Skeletons", skeletons);
    out.SetPointerArray(root, "VertexDatas", vertexDatas);
    out.SetPointerArray(root, "TriTopologies", topologies);
    out.SetPointerArray(root, "Meshes", meshes);
    out.SetPointerArray(root, "Models", models);

    FigureGr2Result result;
    result.bytes = out.Finish(root, kFirstClipType);
    if (result.bytes.size() > kGr2MaximumFileBytes)
    {
        refuse("The model is larger than 2 MiB, which is the most the game's tools read.");
    }
    result.addedBones   = skeleton.added;
    result.boneCount    = static_cast<std::uint32_t>(skeleton.bones.size());
    result.bindingCount = static_cast<std::uint32_t>(bindingBones.size());
    return result;
}
catch (const Refusal& refusal)
{
    return std::unexpected(refusal.message);
}

std::expected<FigureClipResult, std::string> BuildFigureClipGr2(const FigureInput& input, const FigureAnimation& animation, const FigureGr2Request& request)
try
{
    if (!(request.scale > 0.0) || !std::isfinite(request.scale))
    {
        refuse("The scale must be a positive number.");
    }
    checkInput(input);
    checkAnimation(input, animation);
    const auto bind = buildSkeleton(input, request.scale);
    checkSkeleton(bind);

    // Each sample is the figure's own conversion of the bones posed there, so the clip's locals match the model's.
    const auto               samples = animation.times.size();
    std::vector<TrackSeries> series(bind.bones.size());
    FigureInput              posed;
    posed.bones = input.bones;
    for (std::size_t sample = 0; sample < samples; ++sample)
    {
        for (std::size_t bone = 0; bone < posed.bones.size(); ++bone)
        {
            posed.bones[bone].world = animation.worlds[sample][bone];
        }
        const auto skeleton = buildSkeleton(posed, request.scale);
        checkSkeleton(skeleton);
        for (std::size_t bone = 0; bone < skeleton.bones.size(); ++bone)
        {
            const auto& local = skeleton.bones[bone].local;
            auto&       track = series[bone];
            auto        turn  = local.orientation;
            if (sample > 0)
            {
                const auto* previous = &track.orientation[(sample - 1) * 4];
                const auto  along    = previous[0] * turn[0] + previous[1] * turn[1] + previous[2] * turn[2] + previous[3] * turn[3];
                if (along < 0.0F)
                {
                    for (auto& value : turn)
                    {
                        value = -value;
                    }
                }
            }
            track.orientation.insert(track.orientation.end(), turn.begin(), turn.end());
            track.position.insert(track.position.end(), local.position.begin(), local.position.end());
            track.scaleShear.insert(track.scaleShear.end(), local.scaleShear.begin(), local.scaleShear.end());
        }
    }

    const auto  fit   = makeFit(animation);
    const auto& times = fit.times;

    std::vector<std::size_t> order(bind.bones.size());
    std::iota(order.begin(), order.end(), std::size_t{ 0 });
    std::ranges::sort(order, [&](std::size_t a, std::size_t b)
                      {
                          return bind.bones[a].name < bind.bones[b].name;
                      });
    constexpr std::array<float, 9> identity{ 1, 0, 0, 0, 1, 0, 0, 0, 1 };

    Serializer out;
    const auto root = out.Alloc(T::FileInfo);
    out.SetString(root, "FromFileName", animation.name);
    const auto         count     = static_cast<std::uint32_t>(order.size());
    const auto         tracks    = out.Alloc(T::TransformTrack, count);
    const auto         lodErrors = out.Alloc(T::Real32Item, count);
    std::vector<float> lods;
    for (std::uint32_t index = 0; index < count; ++index)
    {
        const auto  bone   = order[index];
        const auto  track  = Serializer::Element(tracks, index);
        const auto& values = series[bone];
        out.SetString(track, "Name", bind.bones[bone].name);
        writeCurve(out, track, "OrientationCurve", 4, values.orientation, fit, {});
        writeCurve(out, track, "PositionCurve", 3, values.position, fit, {});
        writeCurve(out, track, "ScaleShearCurve", 9, values.scaleShear, fit, identity);
        lods.push_back(bind.bones[bone].lodError);
    }
    out.SetFloats(lodErrors, "Real32", lods);

    const auto group = out.Alloc(T::TrackGroup);
    out.SetString(group, "Name", kFigureRootBone);
    out.SetArray(group, "TransformTracks", tracks, count);
    out.SetArray(group, "TransformLODErrors", lodErrors, count);
    setPlacement(out, group);

    const auto clip = out.Alloc(T::Animation);
    out.SetString(clip, "Name", animation.name);
    out.SetFloat(clip, "Duration", times.back());
    out.SetFloat(clip, "TimeStep", fit.timeStep);
    out.SetFloat(clip, "Oversampling", 1.0F);
    const std::array<Object, 1> groups{ group };
    const std::array<Object, 1> clips{ clip };
    out.SetPointerArray(clip, "TrackGroups", groups);
    out.SetPointerArray(root, "TrackGroups", groups);
    out.SetPointerArray(root, "Animations", clips);

    FigureClipResult result;
    result.bytes = out.Finish(root, T::Count);
    if (result.bytes.size() > kGr2MaximumFileBytes)
    {
        refuse("The clip is larger than 2 MiB, which is the most the game's tools read.");
    }
    result.trackCount  = count;
    result.sampleCount = static_cast<std::uint32_t>(samples);
    result.duration    = times.back();
    return result;
}
catch (const Refusal& refusal)
{
    return std::unexpected(refusal.message);
}

} // namespace rerevved::tools
