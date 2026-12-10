/**
 * @file ascii-reader.cc
 * @brief Parses newline- and brace-delimited ASCII FBX records.
 */

#include "element.h"

#include <charconv>
#include <stdexcept>

#if defined(__APPLE__)
#include <Availability.h>
#endif

#if defined(__ANDROID__) || (                                   \
    defined(__ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__) &&  \
    __ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__ < 260000) || \
    (defined(__ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__) &&  \
     __ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__ < 260000) || \
    (defined(__ENVIRONMENT_TV_OS_VERSION_MIN_REQUIRED__) &&     \
     __ENVIRONMENT_TV_OS_VERSION_MIN_REQUIRED__ < 260000) ||    \
    (defined(__VISION_OS_VERSION_MIN_REQUIRED) &&               \
     __VISION_OS_VERSION_MIN_REQUIRED < 260000)
#define NXR_FBX_USE_C_REAL_FALLBACK
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <string>
#if !defined(__ANDROID__)
#include <locale.h>
#include <memory>
#include <type_traits>
#endif
#endif

namespace XOS::Nerion::Detail::fbx {
namespace {

/**
 * @brief Interpret the entire token in the ASCII format, independent of the host locale.
 * @param token Token read from the asset representation.
 * @param value Output receiving the parsed real number.
 * @return True when the reader consumed a valid real number.
 */
[[nodiscard]] bool ReadReal(std::string_view token, double& value) {
#if defined(NXR_FBX_USE_C_REAL_FALLBACK)
    // Some mobile libc++ versions lack floating-point from_chars. Preserve its token grammar.
    auto magnitude = token;
    if (magnitude.starts_with('-')) {
        magnitude.remove_prefix(1);
    }
    if (magnitude.empty() || magnitude.starts_with('+') || magnitude.starts_with('-') ||
        magnitude.starts_with("0x") || magnitude.starts_with("0X") || magnitude.front() == '\f' ||
        magnitude.front() == '\v') {
        return false;
    }
    const std::string terminated{token};
    char*             end = nullptr;
    #if defined(__ANDROID__)
    // Bionic uses a period as the decimal separator at every locale.
    errno = 0;
    value = std::strtod(terminated.c_str(), &end);
    #else
    static const std::unique_ptr<std::remove_pointer_t<locale_t>, decltype(&freelocale)> locale{
        newlocale(LC_NUMERIC_MASK, "C", nullptr), freelocale};
    if (!locale) {
        throw std::runtime_error("Unable to create the FBX numeric locale");
    }
    errno = 0;
    value = strtod_l(terminated.c_str(), &end, locale.get());
    #endif
    const bool outOfRange = errno == ERANGE && (value == 0 || !std::isfinite(value));
    return !outOfRange && end == terminated.c_str() + terminated.size();
#else
    const auto end    = token.data() + token.size();
    const auto result = std::from_chars(token.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end;
#endif
}

/**
 * @brief Read source slices without making copies of names or embedded text.
 */
class AsciiReader final {
public:

    /**
     * @brief Accept an optional UTF-8 byte-order mark.
     * @param text Text to parse, convert, or pass to the native provider.
     */
    explicit AsciiReader(std::string_view text) : input_(text) {
        if (input_.starts_with("\xef\xbb\xbf")) {
            input_.remove_prefix(3);
        }
    }

    /**
     * @brief Read the record tree and require a supported FBX header and version.
     */
    [[nodiscard]] Element Read() {
        Element root;
        Children(root, 0);
        const auto* header  = root.Find("FBXHeaderExtension");
        const auto* version = header ? header->Find("FBXVersion") : nullptr;
        if (!version || version->Integer() < 7000 || version->Integer() >= 8000) {
            throw std::invalid_argument("Only FBX 7.x ASCII files are supported");
        }
        return root;
    }

private:

    /**
     * @brief View the next character, or a sentinel at the end of the stream.
     * @return Next character without advancing the input cursor.
     */
    [[nodiscard]] char Peek() const noexcept {
        return input_.empty() ? '\0' : input_.front();
    }

    /**
     * @brief Skip horizontal whitespace and comments, preserving a record-ending newline.
     */
    void SkipHorizontal() {
        // Leave the newline visible to the record parser because
        // it terminates a property list.
        while (Peek() == ' ' || Peek() == '\t' || Peek() == '\r') {
            input_.remove_prefix(1);
        }
        if (Peek() == ';') {
            const auto end = input_.find('\n');
            input_.remove_prefix(end == std::string_view::npos ? input_.size() : end);
        }
    }

    /**
     * @brief Skip empty lines between children or between comma-separated values.
     */
    void SkipLines() {
        SkipHorizontal();
        // Only callers at a record boundary or after a comma consume newlines. Inside a property
        // list they end the record.
        while (Peek() == '\n') {
            input_.remove_prefix(1);
            SkipHorizontal();
        }
    }

    /**
     * @brief Take an identifier or number up to the first ASCII syntax delimiter.
     * @return View of the next unquoted field in the source text.
     */
    [[nodiscard]] std::string_view Bare() {
        const auto end   = input_.find_first_of(" \t\r\n,{}:;");
        const auto token = input_.substr(0, end);
        input_.remove_prefix(token.size());
        if (token.empty()) {
            throw std::invalid_argument("Expected an FBX ASCII token");
        }
        return token;
    }

    /**
     * @brief Borrow the contents of an FBX string without treating Windows path separators as
     * escapes.
     * @return View of the quoted field content after decoding its boundary.
     */
    [[nodiscard]] std::string_view Quoted() {
        input_.remove_prefix(1);
        const auto end = input_.find('"');
        if (end == std::string_view::npos) {
            throw std::invalid_argument("Unterminated FBX ASCII string");
        }
        const auto result = input_.substr(0, end);
        input_.remove_prefix(end + 1);
        return result;
    }

    /**
     * @brief Prefer exact integer conversion before interpreting a token as a real or flag.
     * @return The typed value parsed from the current field.
     */
    [[nodiscard]] Value Field() {
        if (Peek() == '"') {
            return Quoted();
        }
        const auto token   = Bare();
        auto       numeric = token;
        if (numeric.starts_with('+')) {
            numeric.remove_prefix(1);
        }
        std::int64_t integer{};
        double       real{};
        const auto   end       = numeric.data() + numeric.size();
        const auto   intResult = std::from_chars(numeric.data(), end, integer);
        if (intResult.ec == std::errc{} && intResult.ptr == end) {
            return integer;
        }
        if (ReadReal(numeric, real)) {
            return real;
        }
        return token;
    }

    /**
     * @brief Read one key and value list, followed by an optional nested record list.
     * @param depth Depth attachment or depth data consumed by the operation.
     * @return Parsed element containing the current record and its children.
     */
    [[nodiscard]] Element Record(unsigned depth) {
        Element node;
        node.name_ = Bare();
        SkipHorizontal();
        if (Peek() != ':') {
            throw std::invalid_argument("Expected ':' after an FBX ASCII record name");
        }
        input_.remove_prefix(1);
        SkipHorizontal();
        // A delimiter chooses a child block, record boundary, or continuation without copying the
        // remaining source.
        while (!input_.empty()) {
            switch (Peek()) {
            case '{':
                input_.remove_prefix(1);
                Children(node, depth + 1);
                return node;
            case '}':
            case '\n': return node;
            case ',':
                input_.remove_prefix(1);
                SkipLines();
                break;
            default:
                node.values_.push_back(Field());
                SkipHorizontal();
                break;
            }
        }
        return node;
    }

    /**
     * @brief Continue to the matching brace or the end of the top-level file.
     * @param parent Parent node or asset element containing this object.
     * @param depth Depth attachment or depth data consumed by the operation.
     */
    void Children(Element& parent, unsigned depth) {
        if (depth >= 128) {
            throw std::invalid_argument("FBX record hierarchy is too deep");
        }
        SkipLines();
        // Stop at the closing brace so the caller can validate and consume the terminator at its
        // own depth.
        while (!input_.empty() && Peek() != '}') {
            parent.children_.push_back(Record(depth));
            SkipLines();
        }
        if (depth == 0) {
            if (!input_.empty()) {
                throw std::invalid_argument("Unexpected top-level FBX closing brace");
            }
        } else {
            if (input_.empty()) {
                throw std::invalid_argument("Unclosed FBX ASCII record");
            }
            input_.remove_prefix(1);
        }
    }

    /**
     * @brief Unconsumed input, with source lifetime owned by the caller.
     */
    std::string_view input_;
};

}  // namespace

/**
 * @brief Parse ASCII FBX 7.x while borrowing strings from text.
 * @param text FBX document text borrowed for parsing and for the lifetime of its returned views.
 * @return Parsed element tree whose string views refer to the supplied FBX document.
 */
Element ReadAscii(std::string_view text) {
    return AsciiReader{text}.Read();
}

}  // namespace XOS::Nerion::Detail::fbx
