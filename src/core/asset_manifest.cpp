#include "asset_manifest.h"

#include <algorithm>
#include <array>
#include <format>

namespace rerevved::tools
{
namespace
{

constexpr std::array<std::string_view, 2> kRoots{ "Asset", "Attachments" };

bool isSpace(char ch)
{
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

bool isNameStart(char ch)
{
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
}

bool isNameCharacter(char ch)
{
    return isNameStart(ch) || (ch >= '0' && ch <= '9') || ch == '_';
}

class Reader
{
public:
    explicit Reader(std::string_view text)
    : text(text)
    {
    }

    void skipSpace()
    {
        while (position < text.size() && isSpace(text[position]))
        {
            ++position;
        }
    }

    bool consume(std::string_view token)
    {
        if (text.substr(position, token.size()) != token)
        {
            return false;
        }
        position += token.size();
        return true;
    }

    bool atEnd() const
    {
        return position == text.size();
    }

    char peek() const
    {
        return position < text.size() ? text[position] : '\0';
    }

    void advance()
    {
        ++position;
    }

    std::string_view readName()
    {
        const auto start = position;
        if (isNameStart(peek()))
        {
            while (isNameCharacter(peek()))
            {
                ++position;
            }
        }
        return text.substr(start, position - start);
    }

private:
    std::string_view text;
    std::size_t      position = 0;
};

} // namespace

std::string_view AssetManifestErrorMessage(AssetManifestError error)
{
    switch (error)
    {
        case AssetManifestError::TooLarge:
            return "The asset manifest is larger than 64 KiB.";
        case AssetManifestError::MalformedXml:
            return "The asset manifest is not well formed.";
        case AssetManifestError::UnsupportedXml:
            return "The asset manifest uses XML that this reader does not support.";
        case AssetManifestError::TooManyElements:
            return "The asset manifest has more than 4096 elements.";
        case AssetManifestError::TooManyAttributes:
            return "An asset manifest element has more than 16 attributes.";
        case AssetManifestError::DuplicateAttribute:
            return "An asset manifest element repeats an attribute.";
    }
    return "Unknown asset manifest error.";
}

std::expected<AssetManifest, AssetManifestError> ParseAssetManifest(std::span<const std::byte> bytes)
{
    if (bytes.size() > kAssetManifestMaximumBytes)
    {
        return std::unexpected(AssetManifestError::TooLarge);
    }
    const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    char                   previous = '\0';
    for (const char ch : text)
    {
        if (!isSpace(ch) && (ch < 0x20 || ch > 0x7E))
        {
            return std::unexpected(AssetManifestError::UnsupportedXml);
        }
        if (ch == '&' || (previous == '<' && (ch == '!' || ch == '?')))
        {
            return std::unexpected(AssetManifestError::UnsupportedXml);
        }
        previous = ch;
    }

    Reader reader(text);
    reader.skipSpace();
    AssetManifest manifest;
    for (const auto root : kRoots)
    {
        if (manifest.root.empty() && reader.consume(std::format("<{}>", root)))
        {
            manifest.root = root;
        }
    }
    if (manifest.root.empty())
    {
        return std::unexpected(AssetManifestError::MalformedXml);
    }
    const auto rootClose = std::format("</{}>", manifest.root);

    while (true)
    {
        reader.skipSpace();
        if (reader.consume(rootClose))
        {
            break;
        }
        if (!reader.consume("<"))
        {
            return std::unexpected(AssetManifestError::MalformedXml);
        }
        AssetManifestElement element;
        element.name = reader.readName();
        if (element.name.empty())
        {
            return std::unexpected(AssetManifestError::MalformedXml);
        }
        while (true)
        {
            const bool spaced = isSpace(reader.peek());
            reader.skipSpace();
            if (reader.consume("/>"))
            {
                break;
            }
            if (reader.peek() == '>')
            {
                return std::unexpected(AssetManifestError::UnsupportedXml);
            }
            AssetManifestAttribute attribute;
            attribute.name = reader.readName();
            if (!spaced || attribute.name.empty() || !reader.consume("=\""))
            {
                return std::unexpected(AssetManifestError::MalformedXml);
            }
            while (reader.peek() != '"')
            {
                const char ch = reader.peek();
                if (reader.atEnd() || ch == '<' || ch == '>' || ch == '\r' || ch == '\n' || ch == '\t')
                {
                    return std::unexpected(AssetManifestError::MalformedXml);
                }
                attribute.value.push_back(ch);
                reader.advance();
            }
            reader.advance();
            if (FindAssetManifestAttribute(element, attribute.name) != nullptr)
            {
                return std::unexpected(AssetManifestError::DuplicateAttribute);
            }
            if (element.attributes.size() == kAssetManifestMaximumAttributes)
            {
                return std::unexpected(AssetManifestError::TooManyAttributes);
            }
            element.attributes.push_back(std::move(attribute));
        }
        if (manifest.elements.size() == kAssetManifestMaximumElements)
        {
            return std::unexpected(AssetManifestError::TooManyElements);
        }
        manifest.elements.push_back(std::move(element));
    }

    reader.skipSpace();
    if (!reader.atEnd())
    {
        return std::unexpected(AssetManifestError::MalformedXml);
    }
    return manifest;
}

const std::string* FindAssetManifestAttribute(const AssetManifestElement& element, std::string_view name)
{
    const auto found = std::ranges::find(element.attributes, name, &AssetManifestAttribute::name);
    return found == element.attributes.end() ? nullptr : &found->value;
}

} // namespace rerevved::tools
