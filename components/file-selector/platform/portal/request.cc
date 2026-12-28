/**
 * @file request.cc
 * @brief Encodes little-endian method calls for the desktop portal without a D-Bus library.
 */

#include "request.h"

namespace XOS::FileSelector::Detail::Portal {
namespace {

/**
 * @brief The bus daemon, its object path and the portal object and chooser interface.
 */
constexpr auto kBus     = "org.freedesktop.DBus";
constexpr auto kBusPath = "/org/freedesktop/DBus";
constexpr auto kPath    = "/org/freedesktop/portal/desktop";
constexpr auto kChooser = "org.freedesktop.portal.FileChooser";

/**
 * @brief Pad to a D-Bus type boundary relative to the message start.
 * @param bytes Mutable message or eight-byte-aligned body.
 * @param alignment Required power-of-two boundary in bytes.
 * @throws std::bad_alloc If padding cannot be allocated.
 */
void Align(std::string& bytes, std::size_t alignment) {
    bytes.append((-bytes.size()) & (alignment - 1), '\0');
}

/**
 * @brief Store a 32-bit word at a previously reserved position.
 * @param bytes Mutable wire message.
 * @param offset Start of four allocated bytes.
 * @param value Unsigned integer or byte count.
 */
void Store(std::string& bytes, std::size_t offset, unsigned value) noexcept {
    for (unsigned i = 0; i < 4; ++i) {
        bytes[offset + i] = static_cast<char>(value >> (8 * i));
    }
}

/**
 * @brief Append a naturally aligned unsigned integer.
 * @param bytes Mutable message.
 * @param value Unsigned integer or byte count.
 * @throws std::bad_alloc If the message cannot grow.
 */
void Word(std::string& bytes, unsigned value) {
    Align(bytes, 4);
    bytes.append(4, '\0');
    Store(bytes, bytes.size() - 4, value);
}

/**
 * @brief Encode a string or object path, excluding its terminator from the length.
 * @param bytes Mutable message.
 * @param value Borrowed NUL-free bytes.
 * @throws std::bad_alloc If the message cannot grow.
 */
void Text(std::string& bytes, std::string_view value) {
    Word(bytes, static_cast<unsigned>(value.size()));
    bytes.append(value).push_back('\0');
}

/**
 * @brief Encode a fixed, short variant signature.
 * @param bytes Mutable message.
 * @param type D-Bus signature shorter than 256 bytes.
 * @throws std::bad_alloc If the message cannot grow.
 */
void Signature(std::string& bytes, std::string_view type) {
    bytes.push_back(static_cast<char>(type.size()));
    bytes.append(type).push_back('\0');
}

/**
 * @brief Add a string-like header field to the array of aligned records.
 * @param bytes Mutable header.
 * @param code D-Bus header field number.
 * @param type String, object path or signature tag.
 * @param value Borrowed header content.
 * @throws std::bad_alloc If the header cannot grow.
 */
void Field(std::string& bytes, char code, std::string_view type, std::string_view value) {
    Align(bytes, 8);
    bytes.push_back(code);
    Signature(bytes, type);
    if (type == "g") {
        Signature(bytes, value);
    } else {
        Text(bytes, value);
    }
}

/**
 * @brief Prefix a method body with the routing and signature fields.
 * @param serial Request correlation number.
 * @param service Destination bus name.
 * @param path Target object.
 * @param interfaceName Target interface.
 * @param method Member to invoke.
 * @param signature Body type sequence.
 * @param body Borrowed encoded arguments.
 * @return Owned method call.
 * @throws std::bad_alloc If the call cannot be allocated.
 */
std::string Call(
    unsigned         serial,
    std::string_view service,
    std::string_view path,
    std::string_view interfaceName,
    std::string_view method,
    std::string_view signature,
    std::string_view body) {
    /*
     * Byte order, method call, no flags and protocol version precede the three word fields.
     */
    std::string bytes("l\1\0\1", 4);
    Word(bytes, static_cast<unsigned>(body.size()));
    Word(bytes, serial);
    Word(bytes, 0);
    Field(bytes, 1, "o", path);
    Field(bytes, 2, "s", interfaceName);
    Field(bytes, 3, "s", method);
    Field(bytes, 6, "s", service);
    if (!signature.empty()) {
        Field(bytes, 8, "g", signature);
    }

    /*
     * The header array length excludes padding before the body.
     */
    Store(bytes, 12, static_cast<unsigned>(bytes.size() - 16));
    Align(bytes, 8);
    bytes.append(body);
    return bytes;
}

/**
 * @brief Start an array of dictionary entries or structs.
 * @param bytes Mutable message body.
 * @return Offset of the length word to patch after writing all elements.
 * @throws std::bad_alloc If the message cannot grow.
 */
std::size_t BeginArray(std::string& bytes) {
    Word(bytes, 0);

    /*
     * Padding before the first element does not count towards the array length.
     */
    const auto offset = bytes.size() - 4;
    Align(bytes, 8);
    return offset;
}

/**
 * @brief Seal an array whose elements require eight-byte alignment.
 * @param bytes Mutable message body.
 * @param offset Length word returned by BeginArray.
 */
void EndArray(std::string& bytes, std::size_t offset) noexcept {
    /*
     * Round the position after the word up to the first element boundary.
     */
    const auto start = (offset + 11) & ~std::size_t{7};
    Store(bytes, offset, static_cast<unsigned>(bytes.size() - start));
}

/**
 * @brief Introduce a named variant in the chooser options.
 * @param body Mutable message body.
 * @param key Option name.
 * @param type Variant signature.
 * @throws std::bad_alloc If the message cannot grow.
 */
void Option(std::string& body, std::string_view key, std::string_view type) {
    Align(body, 8);
    Text(body, key);
    Signature(body, type);
}

/**
 * @brief Build a single visible filter with case-insensitive portal glob alternatives.
 * @param body Mutable options dictionary.
 * @param extensions Nonempty validated suffixes.
 * @throws std::bad_alloc If labels or globs cannot be allocated.
 */
void Filters(std::string& body, const std::vector<std::string>& extensions) {
    /*
     * Keep the readable label separate from the portal's case-sensitive glob syntax.
     */
    std::string label;
    for (const auto& extension : extensions) {
        label += label.empty() ? "*." : ", *.";
        label += Suffix(extension);
    }
    Option(body, "filters", "a(sa(us))");

    /*
     * The outer array holds one named filter. Each inner record uses type zero for a glob.
     */
    const auto filters = BeginArray(body);
    Text(body, label);
    const auto patterns = BeginArray(body);
    for (const auto& extension : extensions) {
        /*
         * Expand letters independently so mixed-case filenames remain selectable.
         */
        std::string glob = "*.";
        for (char unit : Suffix(extension)) {
            if (unit >= 'A' && unit <= 'Z') {
                unit += 'a' - 'A';
            }
            if (unit >= 'a' && unit <= 'z') {
                glob.append({'[', unit, static_cast<char>(unit - 'a' + 'A'), ']'});
            } else {
                glob.push_back(unit);
            }
        }
        Align(body, 8);
        Word(body, 0);
        Text(body, glob);
    }
    EndArray(body, patterns);
    EndArray(body, filters);
}

}

/**
 * @brief Marshal a session registration or signal subscription.
 * @param serial Nonzero request serial.
 * @param method Bus method name.
 * @param rule Optional signal subscription.
 * @return Complete method call.
 * @throws std::bad_alloc If the message cannot grow.
 */
std::string BusCall(unsigned serial, std::string_view method, std::string_view rule) {
    /*
     * Hello has no arguments. AddMatch takes one match string.
     */
    std::string body;
    if (!rule.empty()) {
        Text(body, rule);
    }
    return Call(serial, kBus, kBusPath, kBus, method, rule.empty() ? "" : "s", body);
}

/**
 * @brief Marshal a FileChooser.version property query.
 * @param serial Nonzero request serial.
 * @return Complete method call.
 * @throws std::bad_alloc If the message cannot grow.
 */
std::string VersionCall(unsigned serial) {
    /*
     * Properties.Get takes the interface first and then the property name.
     */
    std::string body;
    Text(body, kChooser);
    Text(body, "version");
    return Call(serial, kDesktop, kPath, "org.freedesktop.DBus.Properties", "Get", "ss", body);
}

/**
 * @brief Marshal a desktop portal OpenFile call.
 * @param serial Nonzero request serial.
 * @param mode Validated selection mode.
 * @param options Validated settings borrowed through encoding.
 * @return Complete call or an empty message for an oversized options dictionary.
 * @throws std::bad_alloc If dialog settings cannot be encoded.
 */
std::string OpenCall(unsigned serial, Mode mode, const Options& options) {
    /*
     * An empty parent asks the portal to present an unparented dialog.
     */
    std::string body;
    Text(body, "");
    Text(body, options.title_);

    /*
     * A private bus connection has only one outstanding picker.
     */
    const auto dictionary = BeginArray(body);
    Option(body, "handle_token", "s");
    Text(body, "xos");
    if (mode != Mode::FILE) {
        Option(body, mode == Mode::FILES ? "multiple" : "directory", "b");
        Word(body, 1);
    }
    if (!options.initial_directory_.empty()) {
        /*
         * The byte array includes the terminator, unlike a D-Bus string.
         */
        Option(body, "current_folder", "ay");
        Word(body, static_cast<unsigned>(options.initial_directory_.native().size() + 1));
        body.append(options.initial_directory_.native()).push_back('\0');
    }
    if (!options.extensions_.empty()) {
        Filters(body, options.extensions_);
    }
    EndArray(body, dictionary);

    /*
     * The D-Bus array size limit is 64 MiB.
     */
    constexpr std::size_t kLimit = 64u << 20;
    if (body.size() > kLimit) {
        return {};
    }
    return Call(serial, kDesktop, kPath, kChooser, "OpenFile", "ssa{sv}", body);
}

}
