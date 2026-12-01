#pragma once

#include "gr2_document.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace rerevved::tools::gr2
{

inline constexpr std::uint32_t kSectionCount       = 8;
inline constexpr std::uint32_t kMaximumTypeMembers = 128;
inline constexpr std::uint32_t kMaximumArrayWidth  = 64;
inline constexpr std::uint32_t kMaximumInlineDepth = 16;

inline constexpr std::uint32_t kMemberInline                  = 1;
inline constexpr std::uint32_t kMemberReference               = 2;
inline constexpr std::uint32_t kMemberReferenceToArray        = 3;
inline constexpr std::uint32_t kMemberArrayOfReferences       = 4;
inline constexpr std::uint32_t kMemberVariantReference        = 5;
inline constexpr std::uint32_t kMemberReferenceToVariantArray = 7;
inline constexpr std::uint32_t kMemberString                  = 8;
inline constexpr std::uint32_t kMemberTransform               = 9;
inline constexpr std::uint32_t kMemberReal32                  = 10;
inline constexpr std::uint32_t kMemberUInt8                   = 12;
inline constexpr std::uint32_t kMemberInt16                   = 15;
inline constexpr std::uint32_t kMemberUInt16                  = 16;
inline constexpr std::uint32_t kMemberInt32                   = 19;
inline constexpr std::uint32_t kMemberUInt32                  = 20;
inline constexpr std::uint32_t kMemberEmptyReference          = 22;

struct Failure
{
    Gr2Error error;
};

struct Reference
{
    std::uint32_t section = 0;
    std::uint32_t offset  = 0;

    friend bool operator==(const Reference&, const Reference&) = default;
};

struct Member
{
    std::uint32_t            type = 0;
    Reference                nameSlot;
    std::optional<Reference> referenceType;
    std::uint32_t            arrayWidth = 1;
};

// A stored pointer is never read from section bytes. It is looked up by the position of its slot.
struct Image
{
    std::array<std::vector<std::byte>, kSectionCount> sections;
    std::unordered_map<std::uint64_t, Reference>      pointers;
    Reference                                         rootType;
    Reference                                         rootObject;
    std::uint32_t                                     stringDatabaseCrc = 0;

    [[nodiscard]] std::span<const std::byte> Bytes(Reference at, std::size_t size) const;
    [[nodiscard]] std::uint8_t               U8(Reference at) const;
    [[nodiscard]] std::uint16_t              U16(Reference at) const;
    [[nodiscard]] std::uint32_t              U32(Reference at) const;
    [[nodiscard]] float                      F32(Reference at) const;
    [[nodiscard]] std::optional<Reference>   Pointer(Reference slot) const;
};

[[nodiscard]] std::optional<std::uint32_t> MemberUnitBytes(std::uint32_t type);

[[nodiscard]] Image               ParseImage(std::span<const std::byte> bytes);
[[nodiscard]] std::vector<Member> ParseType(const Image& image, Reference type);

} // namespace rerevved::tools::gr2
