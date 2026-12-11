/**
 * @file xml-node.cc
 * @brief Bounded XML reading for in-memory SVG elements.
 */

#include "xml-node.h"

#include "number-list.h"

#include <charconv>
#include <cstdint>

namespace XOS::Picasso::Detail {
namespace {

/**
 * @brief Checks the first byte of an ASCII XML qualified name.
 * @param character Input byte.
 * @return Whether the byte starts a supported name.
 */
bool IsNameStart(char character) noexcept {
    return (character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z') ||
           character == '_' || character == ':';
}

/**
 * @brief Checks a byte after the first byte of an XML name.
 * @param character Input byte.
 * @return Whether the byte can follow the name start.
 */
bool IsNameByte(char character) noexcept {
    return IsNameStart(character) || (character >= '0' && character <= '9') || character == '-' ||
           character == '.';
}

/**
 * @brief Appends a validated XML character as UTF-8 bytes.
 * @param output Decoded attribute being built.
 * @param scalar Numeric character reference.
 */
void AppendScalar(std::string& output, std::uint32_t scalar) {
    if (!(scalar == 9 || scalar == 10 || scalar == 13 || (scalar >= 0x20 && scalar <= 0xd7ff) ||
          (scalar >= 0xe000 && scalar <= 0xfffd) || (scalar >= 0x10000 && scalar <= 0x10ffff))) {
        InvalidSvg("SVG XML contains an invalid character reference");
    }
    if (scalar < 0x80) {
        output.push_back(static_cast<char>(scalar));
        return;
    }
    if (scalar >= 0x10000) {
        output.push_back(static_cast<char>(0xf0 | (scalar >> 18)));
        output.push_back(static_cast<char>(0x80 | ((scalar >> 12) & 0x3f)));
    } else if (scalar >= 0x800) {
        output.push_back(static_cast<char>(0xe0 | (scalar >> 12)));
    } else {
        output.push_back(static_cast<char>(0xc0 | (scalar >> 6)));
    }
    if (scalar >= 0x800) {
        output.push_back(static_cast<char>(0x80 | ((scalar >> 6) & 0x3f)));
    }
    output.push_back(static_cast<char>(0x80 | (scalar & 0x3f)));
}

/**
 * @brief Decodes the five predefined XML entities and numeric character references.
 * @param value Borrowed raw XML attribute or character data.
 * @param attribute Whether literal XML whitespace must be normalized in the decoded value.
 * @return Decoded text.
 */
std::string Decode(std::string_view value, bool attribute) {
    std::string result;
    result.reserve(value.size());
    while (!value.empty()) {
        const char character = value.front();
        value.remove_prefix(1);
        if (character != '&') {
            if (static_cast<unsigned char>(character) < 0x20 && !IsSvgSpace(character)) {
                InvalidSvg("SVG XML contains a prohibited control character");
            }
            if (attribute && character == '\r' && value.starts_with('\n')) {
                value.remove_prefix(1);
            }
            result.push_back(attribute && IsSvgSpace(character) ? ' ' : character);
            continue;
        }
        const auto end = value.find(';');
        if (end == std::string_view::npos) {
            InvalidSvg("SVG XML contains an unterminated entity");
        }
        auto entity = value.substr(0, end);
        value.remove_prefix(end + 1);
        if (entity == "amp") {
            result.push_back('&');
        } else if (entity == "lt") {
            result.push_back('<');
        } else if (entity == "gt") {
            result.push_back('>');
        } else if (entity == "quot") {
            result.push_back('"');
        } else if (entity == "apos") {
            result.push_back('\'');
        } else if (entity.starts_with('#')) {
            entity.remove_prefix(1);
            const bool hex = entity.starts_with('x');
            if (hex) {
                entity.remove_prefix(1);
            }
            std::uint32_t scalar = 0;
            const char*   last   = entity.data() + entity.size();
            const auto    parsed = std::from_chars(entity.data(), last, scalar, hex ? 16 : 10);
            if (parsed.ec != std::errc{} || parsed.ptr != last) {
                InvalidSvg("SVG XML contains an invalid numeric entity");
            }
            AppendScalar(result, scalar);
        } else {
            InvalidSvg("SVG XML contains an unsupported named entity");
        }
    }
    return result;
}

/**
 * @brief Reads ordered elements without resolving document types or external entities.
 */
class XmlReader {
public:

    /**
     * @brief Initializes a reader over unowned input.
     * @param text Document bytes that remain valid during parsing.
     */
    explicit XmlReader(std::string_view text) noexcept : text_(text) {
    }

    /**
     * @brief Reads the single document element and verifies its surroundings.
     * @return Root XML element.
     */
    [[nodiscard]] XmlNode Read() {
        static_cast<void>(Take("\xef\xbb\xbf"));
        SkipMisc();
        if (Take("<!DOCTYPE")) {
            SkipDocumentType();
            SkipMisc();
        }
        XmlNode root = ReadElement(0);
        SkipMisc();
        if (!text_.empty()) {
            InvalidSvg("SVG XML contains unexpected trailing content");
        }
        return root;
    }

private:

    /**
     * @brief Removes a token when it is next in the input.
     * @param token Required byte sequence for a successful match.
     * @return Whether the token was present and consumed.
     */
    bool Take(std::string_view token) noexcept {
        if (!text_.starts_with(token)) {
            return false;
        }
        text_.remove_prefix(token.size());
        return true;
    }

    /**
     * @brief Requires and consumes the given token.
     * @param token Exact text expected next.
     */
    void Expect(std::string_view token) {
        if (!Take(token)) {
            InvalidSvg("SVG XML contains a malformed tag or attribute");
        }
    }

    /**
     * @brief Discards leading XML whitespace.
     * @return Whether at least one whitespace byte was consumed.
     */
    bool SkipSpace() noexcept {
        const std::size_t before = text_.size();
        while (!text_.empty() && IsSvgSpace(text_.front())) {
            text_.remove_prefix(1);
        }
        return before != text_.size();
    }

    /**
     * @brief Consumes up to and including a required closing token.
     * @param terminator Closing byte sequence.
     * @return Borrowed bytes before the terminator.
     */
    std::string_view ReadUntil(std::string_view terminator) {
        const auto end = text_.find(terminator);
        if (end == std::string_view::npos) {
            InvalidSvg("SVG XML contains an unterminated construct");
        }
        const auto value = text_.substr(0, end);
        text_.remove_prefix(end + terminator.size());
        return value;
    }

    /**
     * @brief Skips whitespace, comments, and processing instructions.
     */
    void SkipMisc() {
        while (true) {
            SkipSpace();
            if (Take("<!--")) {
                ReadUntil("-->");
            } else if (Take("<?")) {
                ReadUntil("?>");
            } else {
                return;
            }
        }
    }

    /**
     * @brief Skips a document-type declaration without loading external resources.
     */
    void SkipDocumentType() {
        while (!text_.empty()) {
            const char character = text_.front();
            text_.remove_prefix(1);
            if (character == '\'' || character == '"') {
                ReadUntil(std::string_view(&character, 1));
            } else if (character == '>') {
                return;
            } else if (character == '[') {
                InvalidSvg("SVG XML internal DTD subsets are unsupported");
            }
        }
        InvalidSvg("SVG XML contains an unterminated DOCTYPE");
    }

    /**
     * @brief Consumes a supported ASCII qualified name.
     * @return Name borrowed from document bytes.
     */
    std::string_view ReadName() {
        if (text_.empty() || !IsNameStart(text_.front())) {
            InvalidSvg("SVG XML expected a name");
        }
        std::size_t count = 1;
        while (count < text_.size() && IsNameByte(text_[count])) {
            ++count;
        }
        const auto name = text_.substr(0, count);
        text_.remove_prefix(count);
        return name;
    }

    /**
     * @brief Consumes and decodes a quoted attribute value.
     * @return Owned attribute text.
     */
    std::string ReadValue() {
        if (text_.empty() || (text_.front() != '\'' && text_.front() != '"')) {
            InvalidSvg("SVG XML expected a quoted attribute");
        }
        const char quote = text_.front();
        text_.remove_prefix(1);
        const auto value = ReadUntil(std::string_view(&quote, 1));
        if (value.find('<') != std::string_view::npos) {
            InvalidSvg("SVG XML attribute contains a literal less-than sign");
        }
        return Decode(value, true);
    }

    /**
     * @brief Reads one element and its descendants.
     * @param depth Number of ancestor elements.
     * @return Owned subtree.
     */
    XmlNode ReadElement(std::size_t depth) {
        constexpr std::size_t kMaxDepth      = 128;
        constexpr std::size_t kMaxElements   = 100000;
        constexpr std::size_t kMaxAttributes = 256;
        if (depth >= kMaxDepth || ++elements_ > kMaxElements) {
            InvalidSvg("SVG XML exceeds the element or nesting limit");
        }
        Expect("<");
        XmlNode node;
        node.name_ = ReadName();
        while (true) {
            const bool separated = SkipSpace();
            if (Take("/>")) {
                return node;
            }
            if (Take(">")) {
                break;
            }
            if (!separated || node.attributes_.size() >= kMaxAttributes) {
                InvalidSvg("SVG XML contains malformed or excessive attributes");
            }
            const auto name = ReadName();
            if (node.Attribute(name)) {
                InvalidSvg("SVG XML contains a duplicate attribute");
            }
            SkipSpace();
            Expect("=");
            SkipSpace();
            node.attributes_.emplace_back(name, ReadValue());
        }

        /*
         * Read character data for validation and preserve only its presence.
         * Vector nodes do not need text buffers, even when metadata contains them.
         */
        while (!text_.empty()) {
            if (Take("</")) {
                if (ReadName() != node.name_) {
                    InvalidSvg("SVG XML end tag does not match its start tag");
                }
                SkipSpace();
                Expect(">");
                return node;
            }
            if (Take("<!--")) {
                ReadUntil("-->");
            } else if (Take("<?")) {
                ReadUntil("?>");
            } else if (Take("<![CDATA[")) {
                const auto content = ReadUntil("]]>");
                node.has_text_ |= !TrimSvg(content).empty();
            } else if (text_.starts_with('<')) {
                node.children_.push_back(ReadElement(depth + 1));
            } else {
                const auto end     = text_.find('<');
                const auto content = text_.substr(0, end);
                text_.remove_prefix(content.size());
                if (content.find('&') == std::string_view::npos) {
                    node.has_text_ |= !TrimSvg(content).empty();
                } else {
                    node.has_text_ |= !TrimSvg(Decode(content, false)).empty();
                }
            }
        }
        InvalidSvg("SVG XML element is missing its end tag");
    }

    /**
     * @brief Unconsumed XML bytes.
     */
    std::string_view text_;

    /**
     * @brief Number of elements constructed across the entire document.
     */
    std::size_t elements_ = 0;
};

}

/**
 * @brief Finds a decoded XML attribute by its qualified name.
 * @param name Exact attribute name.
 * @return Borrowed value when the attribute exists.
 */
std::optional<std::string_view> XmlNode::Attribute(std::string_view name) const noexcept {
    for (const auto& [key, value] : attributes_) {
        if (name == key) {
            return value;
        }
    }
    return std::nullopt;
}

/**
 * @brief Parses and validates document structure without platform services.
 * @param text Borrowed UTF-8 markup.
 * @return Root XML node and all its descendants.
 */
XmlNode ParseSvgXml(std::string_view text) {
    constexpr std::size_t kMaxSourceSize = 16 * 1024 * 1024;
    if (text.size() > kMaxSourceSize) {
        InvalidSvg("SVG XML exceeds the source size limit");
    }
    return XmlReader(text).Read();
}

}
