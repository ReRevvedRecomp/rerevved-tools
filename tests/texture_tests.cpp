#include "texture_import.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <span>
#include <string_view>
#include <vector>

namespace
{

using namespace rerevved::tools;

int failures = 0;

void expect(bool condition, std::string_view message)
{
    if (condition)
    {
        return;
    }
    std::cerr << "FAIL: " << message << '\n';
    ++failures;
}

void appendU32Be(std::vector<std::byte>& bytes, std::uint32_t value)
{
    for (int shift = 24; shift >= 0; shift -= 8)
    {
        bytes.push_back(static_cast<std::byte>((value >> shift) & 0xFFU));
    }
}

std::uint32_t crc32(std::span<const std::byte> bytes)
{
    std::uint32_t crc = 0xFFFFFFFFU;
    for (const auto value : bytes)
    {
        crc ^= std::to_integer<std::uint32_t>(value);
        for (unsigned bit = 0; bit < 8; ++bit)
        {
            crc = (crc >> 1U) ^ ((crc & 1U) != 0 ? 0xEDB88320U : 0U);
        }
    }
    return ~crc;
}

void appendChunk(std::vector<std::byte>& bytes, std::string_view type, std::span<const std::byte> payload)
{
    appendU32Be(bytes, static_cast<std::uint32_t>(payload.size()));
    const auto start = bytes.size();
    for (const auto ch : type)
    {
        bytes.push_back(static_cast<std::byte>(ch));
    }
    bytes.insert(bytes.end(), payload.begin(), payload.end());
    appendU32Be(bytes, crc32(std::span<const std::byte>(bytes).subspan(start)));
}

std::vector<std::byte> storedDeflate(std::span<const std::byte> raw, bool badAdler)
{
    std::vector<std::byte> zlib{ std::byte{ 0x78 }, std::byte{ 0x01 } };
    std::size_t            offset = 0;
    do
    {
        const auto length = std::min<std::size_t>(65535, raw.size() - offset);
        zlib.push_back(static_cast<std::byte>(offset + length == raw.size() ? 1 : 0));
        const auto count   = static_cast<std::uint16_t>(length);
        const auto inverse = static_cast<std::uint16_t>(~count);
        zlib.push_back(static_cast<std::byte>(count & 0xFFU));
        zlib.push_back(static_cast<std::byte>(count >> 8U));
        zlib.push_back(static_cast<std::byte>(inverse & 0xFFU));
        zlib.push_back(static_cast<std::byte>(inverse >> 8U));
        zlib.insert(zlib.end(), raw.begin() + static_cast<std::ptrdiff_t>(offset), raw.begin() + static_cast<std::ptrdiff_t>(offset + length));
        offset += length;
    } while (offset < raw.size());
    std::uint32_t a = 1;
    std::uint32_t b = 0;
    for (const auto value : raw)
    {
        a = (a + std::to_integer<std::uint32_t>(value)) % 65521U;
        b = (b + a) % 65521U;
    }
    appendU32Be(zlib, ((b << 16U) | a) ^ (badAdler ? 1U : 0U));
    return zlib;
}

std::array<std::byte, 4> sample(std::uint32_t x, std::uint32_t y)
{
    return { static_cast<std::byte>(x & 0xFFU), static_cast<std::byte>(y & 0xFFU), static_cast<std::byte>((x + y) & 0xFFU), static_cast<std::byte>((x * 3 + y * 5) & 0xFFU) };
}

std::vector<std::byte> expectedPixels(std::uint32_t width, std::uint32_t height)
{
    std::vector<std::byte> pixels;
    for (std::uint32_t y = 0; y < height; ++y)
    {
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const auto pixel = sample(x, y);
            pixels.insert(pixels.end(), pixel.begin(), pixel.end());
        }
    }
    return pixels;
}

std::vector<std::byte> makePngHeader(std::uint32_t width, std::uint32_t height, std::uint8_t colorType = 6, std::uint8_t bitDepth = 8)
{
    std::vector<std::byte> bytes{
        std::byte{ 137 }, std::byte{ 80 }, std::byte{ 78 }, std::byte{ 71 }, std::byte{ 13 }, std::byte{ 10 }, std::byte{ 26 }, std::byte{ 10 }
    };
    std::vector<std::byte> header;
    appendU32Be(header, width);
    appendU32Be(header, height);
    header.insert(header.end(), { static_cast<std::byte>(bitDepth), static_cast<std::byte>(colorType), std::byte{ 0 }, std::byte{ 0 }, std::byte{ 0 } });
    appendChunk(bytes, "IHDR", header);
    return bytes;
}

std::vector<std::byte> makePng(std::uint32_t width, std::uint32_t height, std::uint8_t colorType = 6, std::uint8_t bitDepth = 8, bool badAdler = false, bool badPaletteIndex = false)
{
    auto bytes = makePngHeader(width, height, colorType, bitDepth);
    if (colorType == 3)
    {
        const std::array palette{ std::byte{ 10 }, std::byte{ 20 }, std::byte{ 30 }, std::byte{ 200 }, std::byte{ 150 }, std::byte{ 100 } };
        const std::array alpha{ std::byte{ 0 }, std::byte{ 255 } };
        appendChunk(bytes, "PLTE", palette);
        appendChunk(bytes, "tRNS", alpha);
    }
    const auto             channels = colorType == 6 ? 4U : colorType == 2 ? 3U
                                                        : colorType == 4   ? 2U
                                                                           : 1U;
    std::vector<std::byte> raw;
    for (std::uint32_t y = 0; y < height; ++y)
    {
        raw.push_back(std::byte{ 0 });
        if (colorType == 3)
        {
            const auto pixelsPerByte = 8U / bitDepth;
            for (std::uint32_t x = 0; x < width; x += pixelsPerByte)
            {
                unsigned packed = 0;
                for (unsigned index = 0; index < pixelsPerByte && x + index < width; ++index)
                {
                    packed |= ((x + index + y) & 1U) << (8U - bitDepth * (index + 1));
                }
                raw.push_back(static_cast<std::byte>(badPaletteIndex ? 0xFFU : packed));
            }
            continue;
        }
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const auto pixel = sample(x, y);
            for (unsigned channel = 0; channel < channels; ++channel)
            {
                const auto value = pixel[channel];
                raw.push_back(value);
                if (bitDepth == 16)
                {
                    raw.push_back(value);
                }
            }
        }
    }
    appendChunk(bytes, "IDAT", storedDeflate(raw, badAdler));
    appendChunk(bytes, "IEND", {});
    return bytes;
}

void testRgbaRoundTrip()
{
    const auto png      = makePng(1024, 256);
    const auto original = png;
    const auto imported = ImportTexture(png, TextureSourceKind::Png);
    expect(imported.has_value(), "1024x256 RGBA PNG imports");
    expect(png == original, "PNG import leaves source bytes unchanged");
    if (!imported)
    {
        return;
    }
    expect(imported->width == 1024 && imported->height == 256 && imported->hasAlphaChannel, "RGBA PNG import reports its dimensions and source alpha");
    expect(imported->rgba8 == expectedPixels(1024, 256), "RGBA PNG decoding preserves every channel byte");
    std::vector<std::byte> ddsBytes{ std::byte{ 'D' }, std::byte{ 'D' }, std::byte{ 'S' }, std::byte{ ' ' } };
    ddsBytes.resize(128);
    const auto otherWrongKind = ImportTexture(ddsBytes, TextureSourceKind::Png);
    expect(!otherWrongKind && otherWrongKind.error() == TextureImportError::InvalidPng,
           "explicit PNG kind does not accept DDS bytes");
}

void testRgbAndDimensions()
{
    const auto rgb = ImportTexture(makePng(1024, 256, 2), TextureSourceKind::Png);
    expect(rgb.has_value(), "RGB PNG imports with opaque expansion");
    if (rgb)
    {
        expect(!rgb->hasAlphaChannel && rgb->rgba8[3] == std::byte{ 255 }, "RGB import retains absence of source alpha");
    }
    const auto wrongSize = ImportTexture(makePng(7, 3, 2), TextureSourceKind::Png);
    expect(wrongSize.has_value(), "wrong-size RGB imports without resampling");
    if (!wrongSize)
    {
        return;
    }
    expect(wrongSize->width == 7 && wrongSize->height == 3, "wrong-size import reports its own dimensions");
    expect(wrongSize->rgba8.size() == 7 * 3 * 4, "wrong-size pixels are not cropped or padded");
}

void testPalettePng()
{
    const auto                   imported = ImportTexture(makePng(2, 1, 3), TextureSourceKind::Png);
    const std::vector<std::byte> expected{ std::byte{ 10 }, std::byte{ 20 }, std::byte{ 30 }, std::byte{ 0 }, std::byte{ 200 }, std::byte{ 150 }, std::byte{ 100 }, std::byte{ 255 } };
    expect(imported && imported->rgba8 == expected && imported->hasAlphaChannel,
           "palette PNG expands RGB and tRNS alpha exactly");
    for (const auto depth : { std::uint8_t{ 1 }, std::uint8_t{ 2 }, std::uint8_t{ 4 }, std::uint8_t{ 8 } })
    {
        const auto             packed = ImportTexture(makePng(9, 2, 3, depth), TextureSourceKind::Png);
        std::vector<std::byte> packedExpected;
        for (unsigned y = 0; y < 2; ++y)
        {
            for (unsigned x = 0; x < 9; ++x)
            {
                const auto start = ((x + y) & 1U) * 4;
                packedExpected.insert(packedExpected.end(), expected.begin() + start, expected.begin() + start + 4);
            }
        }
        expect(packed && packed->rgba8 == packedExpected, "all legal palette bit depths expand without row-padding pixels");
    }
    const auto badIndex = ImportTexture(makePng(2, 1, 3, 8, false, true), TextureSourceKind::Png);
    expect(!badIndex && badIndex.error() == TextureImportError::InvalidPng,
           "palette index outside PLTE is rejected before decoding");
}

void testUnsupportedPng()
{
    const auto sixteen = ImportTexture(makePng(2, 1, 6, 16), TextureSourceKind::Png);
    expect(!sixteen && sixteen.error() == TextureImportError::Png16BitUnsupported,
           "16-bit PNG has its exact rejection reason");
    expect(TextureImportErrorMessage(TextureImportError::Png16BitUnsupported) ==
               "16 bit PNG input is not supported. Use 8 bit color.",
           "16-bit PNG error message is exact");
    for (const auto colorType : { std::uint8_t{ 0 }, std::uint8_t{ 4 } })
    {
        const auto grayscale = ImportTexture(makePng(2, 1, colorType), TextureSourceKind::Png);
        expect(!grayscale && grayscale.error() == TextureImportError::PngGrayscaleUnsupported,
               "grayscale PNG with or without alpha has its exact rejection reason");
    }
    expect(TextureImportErrorMessage(TextureImportError::PngGrayscaleUnsupported) ==
               "Grayscale PNG input is not supported. Use truecolor or palette color.",
           "grayscale PNG error message is exact");
}

void testMalformedPng()
{
    const auto valid = makePng(2, 1);
    for (const auto length : { std::size_t{ 0 }, std::size_t{ 7 }, std::size_t{ 32 }, valid.size() - 1 })
    {
        const auto result = ImportTexture(std::span<const std::byte>(valid).first(length), TextureSourceKind::Png);
        expect(!result && result.error() == TextureImportError::InvalidPng, "truncated PNG is rejected");
    }
    auto corrupt = valid;
    corrupt[29] ^= std::byte{ 1 };
    const auto crcFailure = ImportTexture(corrupt, TextureSourceKind::Png);
    expect(!crcFailure && crcFailure.error() == TextureImportError::InvalidPng, "corrupt PNG CRC is rejected");
    const auto badAdler = ImportTexture(makePng(2, 1, 6, 8, true), TextureSourceKind::Png);
    expect(!badAdler && badAdler.error() == TextureImportError::InvalidPng,
           "corrupt zlib Adler-32 with valid PNG CRC is rejected");
    auto trailing = valid;
    trailing.push_back(std::byte{ 0 });
    const auto trailingResult = ImportTexture(trailing, TextureSourceKind::Png);
    expect(!trailingResult && trailingResult.error() == TextureImportError::InvalidPng, "PNG trailing bytes are rejected");
    expect(TextureImportErrorMessage(TextureImportError::InvalidPng) == "The PNG data is malformed or truncated.",
           "malformed PNG message is exact");
}

void testPngDecodeRejections()
{
    const auto color = ImportTexture(makePngHeader(1, 1, 5), TextureSourceKind::Png);
    expect(!color && color.error() == TextureImportError::PngColorTypeUnsupported,
           "unsupported PNG color layout keeps its distinct rejection");
    const auto depth = ImportTexture(makePngHeader(1, 1, 2, 4), TextureSourceKind::Png);
    expect(!depth && depth.error() == TextureImportError::PngBitDepthUnsupported,
           "unsupported truecolor PNG bit depth keeps its distinct rejection");
    for (const auto& raw : { std::vector<std::byte>(4), std::vector<std::byte>(6), std::vector<std::byte>{ std::byte{ 5 }, std::byte{}, std::byte{}, std::byte{}, std::byte{} } })
    {
        auto png = makePngHeader(1, 1);
        appendChunk(png, "IDAT", storedDeflate(raw, false));
        appendChunk(png, "IEND", {});
        const auto result = ImportTexture(png, TextureSourceKind::Png);
        expect(!result && result.error() == TextureImportError::InvalidPng,
               "CRC-valid PNG with wrong scanline length or invalid filter is rejected");
    }
    auto png = makePngHeader(1, 1);
    appendChunk(png, "ABCD", {});
    const auto critical = ImportTexture(png, TextureSourceKind::Png);
    expect(!critical && critical.error() == TextureImportError::InvalidPng,
           "unknown critical PNG chunk is rejected");
}

void testPngSizeLimits()
{
    // Stay below the pixel cap so an impossible expansion exercises the ratio guard.
    auto                           tiny = makePngHeader(4096, 4096);
    const std::array<std::byte, 5> onePixel{};
    appendChunk(tiny, "IDAT", storedDeflate(onePixel, false));
    appendChunk(tiny, "IEND", {});
    expect(tiny.size() < 100, "oversized scanline fixture has only a tiny CRC-valid PNG stream");
    const auto impossible = ImportTexture(tiny, TextureSourceKind::Png);
    expect(!impossible && impossible.error() == TextureImportError::InvalidPng,
           "impossible deflate expansion is rejected below the PNG pixel cap");

    // No IDAT or IEND: the cap must reject from IHDR before decoding or stream validation.
    const auto overLimit = ImportTexture(makePngHeader(67108865, 1), TextureSourceKind::Png);
    expect(!overLimit && overLimit.error() == TextureImportError::PngPixelLimitExceeded,
           "PNG header one pixel over 64 Mpx has a distinct size rejection");
    const auto atLimit = ImportTexture(makePngHeader(8192, 8192), TextureSourceKind::Png);
    expect(!atLimit && atLimit.error() == TextureImportError::InvalidPng,
           "PNG header at 64 Mpx passes the pixel cap and fails missing stream validation");
    const auto huge = ImportTexture(makePngHeader(40000, 10000), TextureSourceKind::Png);
    expect(!huge && huge.error() == TextureImportError::PngPixelLimitExceeded,
           "40000x10000 PNG dimensions are rejected from IHDR alone");
    expect(TextureImportErrorMessage(TextureImportError::PngPixelLimitExceeded) ==
               "PNG input exceeds the limit of 67,108,864 pixels (64 Mpx).",
           "PNG pixel cap message states the exact limit");
    expect(TextureImportErrorMessage(TextureImportError::AllocationFailed) ==
               "There is not enough memory to import the texture.",
           "import allocation failure message is exact");
}

} // namespace

int main()
{
    testRgbaRoundTrip();
    testRgbAndDimensions();
    testPalettePng();
    testUnsupportedPng();
    testMalformedPng();
    testPngDecodeRejections();
    testPngSizeLimits();
    if (failures != 0)
    {
        std::cerr << failures << " test(s) failed.\n";
    }
    return failures == 0 ? 0 : 1;
}
