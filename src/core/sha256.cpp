#include "sha256.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>

namespace rerevved::tools
{

std::string CalculateMapBundleSha256(std::span<const std::byte> bytes)
{
    constexpr std::array<std::uint32_t, 64> constants{
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
    };
    std::array<std::uint32_t, 8> state{ 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    const auto                   compress = [&](std::span<const std::byte, 64> block)
    {
        std::array<std::uint32_t, 64> words{};
        for (std::size_t i = 0; i < 16; ++i)
        {
            for (std::size_t j = 0; j < 4; ++j)
            {
                words[i] = (words[i] << 8) | std::to_integer<std::uint32_t>(block[i * 4 + j]);
            }
        }
        for (std::size_t i = 16; i < words.size(); ++i)
        {
            const auto s0 = std::rotr(words[i - 15], 7) ^ std::rotr(words[i - 15], 18) ^ (words[i - 15] >> 3);
            const auto s1 = std::rotr(words[i - 2], 17) ^ std::rotr(words[i - 2], 19) ^ (words[i - 2] >> 10);
            words[i]      = words[i - 16] + s0 + words[i - 7] + s1;
        }
        auto working = state;
        for (std::size_t i = 0; i < words.size(); ++i)
        {
            const auto sum1     = std::rotr(working[4], 6) ^ std::rotr(working[4], 11) ^ std::rotr(working[4], 25);
            const auto choice   = (working[4] & working[5]) ^ (~working[4] & working[6]);
            const auto t1       = working[7] + sum1 + choice + constants[i] + words[i];
            const auto sum0     = std::rotr(working[0], 2) ^ std::rotr(working[0], 13) ^ std::rotr(working[0], 22);
            const auto majority = (working[0] & working[1]) ^ (working[0] & working[2]) ^ (working[1] & working[2]);
            for (std::size_t j = 7; j > 0; --j)
            {
                working[j] = working[j - 1];
            }
            working[4] += t1;
            working[0] = t1 + sum0 + majority;
        }
        for (std::size_t i = 0; i < state.size(); ++i)
        {
            state[i] += working[i];
        }
    };
    const auto originalSize = bytes.size();
    while (bytes.size() >= 64)
    {
        compress(std::span<const std::byte, 64>(bytes.data(), 64));
        bytes = bytes.subspan(64);
    }
    std::array<std::byte, 64> tail{};
    std::ranges::copy(bytes, tail.begin());
    tail[bytes.size()] = std::byte{ 0x80 };
    if (bytes.size() >= 56)
    {
        compress(tail);
        tail.fill(std::byte{});
    }
    const auto bitCount = static_cast<std::uint64_t>(originalSize) * 8;
    for (unsigned i = 0; i < 8; ++i)
    {
        tail[63 - i] = static_cast<std::byte>((bitCount >> (i * 8)) & 0xFF);
    }
    compress(tail);
    constexpr std::string_view hex = "0123456789abcdef";
    std::string                result;
    result.reserve(64);
    for (const auto word : state)
    {
        for (int shift = 28; shift >= 0; shift -= 4)
        {
            result += hex[(word >> shift) & 15];
        }
    }
    return result;
}

} // namespace rerevved::tools
