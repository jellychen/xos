/**
 * @file toml.cc
 * @brief Loads TOML documents and instantiates the bundled parser.
 */

#if defined(__APPLE__)
#include <TargetConditionals.h>
// Older visionOS deployment targets expose declarations for unavailable float charconv.
#if TARGET_OS_VISION && __ENVIRONMENT_OS_VERSION_MIN_REQUIRED__ < 260000
#define TOML_FLOAT_CHARCONV 0
#endif
#endif

#define TOML_IMPLEMENTATION
#include "toml.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <locale>
#include <memory>
#include <sstream>
#include <string>
#include <system_error>

#if defined(_WIN32) && !defined(__CYGWIN__) && !defined(XOS_TOML_NO_FILE_IO)
#include <share.h>
#endif

namespace XOS {

namespace {

/**
 * @brief Tracks the node reached and the type required if traversal stops at a wrong parent.
 */
struct LookupState {
    const toml::node* node_;  // Current node, or null after the first absent key or index.
    toml::node_type   expected_ = toml::node_type::none;  // Container type on a mismatch.
    std::size_t       indices_  = 0;                      // Array indices read from the path.
};

#if TOML_EXCEPTIONS
/**
 * @brief Format the source for a configuration diagnostic.
 * @param source Source region with the optional file path and start position.
 * @param includePosition Whether the diagnostic concerns an existing source position.
 * @return File name or TOML label with a one-based line and column when available.
 */
std::string FormatSource(const toml::source_region& source, bool includePosition = true) {
    std::string location = source.path ? *source.path : "TOML";
    if (includePosition && source.begin.line != 0) {
        location +=
            ":" + std::to_string(source.begin.line) + ":" + std::to_string(source.begin.column);
    }
    return location;
}

#endif

#if !defined(XOS_TOML_NO_FILE_IO)
/**
 * @brief Identify a runtime without the requested file operation.
 * @param error Error captured immediately after opening or reading a file.
 * @return True for unavailable operations, false for ordinary file errors.
 */
bool IsUnsupported(int error) noexcept {
    const std::error_code code(error, std::generic_category());
    return code == std::errc::function_not_supported ||
           code == std::errc::operation_not_supported || code == std::errc::not_supported;
}
#endif

}  // namespace

/**
 * @brief Report the capabilities compiled into the library.
 * @return Full support with a filesystem, partial support with memory loading only.
 */
SystemSupport Toml::IsCurrentSystemSupported() noexcept {
#if defined(XOS_TOML_NO_FILE_IO)
    return SystemSupport::PARTIALLY_SUPPORTED;
#else
    return SystemSupport::SUPPORTED;
#endif
}

/**
 * @brief Construct a configuration by reading a file.
 * @param path Path to the TOML file.
 * @return The configuration with its load status.
 * @throws TomlError If loading fails with exceptions enabled.
 */
Toml Toml::FromFile(const FilePath& path) {
    Toml config;
    config.LoadFile(path);
#if TOML_EXCEPTIONS
    if (config.Status() == LoadStatus::UNSUPPORTED) {
        throw TomlError(TomlError::Kind::UNSUPPORTED, "TOML file loading: unsupported");
    }
#endif
    return config;
}

/**
 * @brief Construct a configuration from a TOML document.
 * @param text UTF-8 TOML text borrowed during parsing.
 * @return The parsed configuration.
 * @throws TomlError If the document is malformed.
 */
Toml Toml::Parse(std::string_view text) {
    Toml config;
    config.Load(text);
    return config;
}

/**
 * @brief Publish a parsed document only after successful validation.
 * @param text UTF-8 TOML text borrowed during parsing.
 * @param source UTF-8 file name or an empty view for memory input.
 * @return The load status, retaining the previous table on failure.
 * @throws TomlError For syntax errors with exceptions enabled.
 */
Toml::LoadStatus Toml::Replace(std::string_view text, std::string_view source) {
#if TOML_EXCEPTIONS
    try {
        root_ = toml::parse(text, source);
    } catch (const toml::parse_error& error) {
        status_ = LoadStatus::INVALID_INPUT;
        throw TomlError(
            TomlError::Kind::SYNTAX,
            FormatSource(error.source()) + ": " + std::string(error.description()));
    }
#else
    auto result = toml::parse(text, source);
    if (!result) {
        status_ = LoadStatus::INVALID_INPUT;
        return status_;
    }
    root_ = std::move(result).table();
#endif
    status_ = LoadStatus::LOADED;
    return status_;
}

/**
 * @brief Load a document from memory.
 * @param text UTF-8 TOML text borrowed during parsing.
 * @return The load status.
 * @throws TomlError For syntax errors with exceptions enabled.
 */
Toml::LoadStatus Toml::Load(std::string_view text) {
    return Replace(text, {});
}

/**
 * @brief Parse a local file, keeping its path in parse diagnostics.
 * @param path Local file path, ignored on memory-only builds.
 * @return LOADED, UNSUPPORTED or a failure status in exception-free builds.
 * @throws TomlError For invalid input or file errors with exceptions enabled.
 */
Toml::LoadStatus Toml::LoadFile(const FilePath& path) {
#if defined(XOS_TOML_NO_FILE_IO)
    (void)path;
    status_ = LoadStatus::UNSUPPORTED;
    return status_;
#else
#if defined(__cpp_lib_filesystem)
    const auto& native = path.native();
#else
    const std::string native(path);
#endif
    if (std::find(native.begin(), native.end(), FilePath::value_type{}) != native.end()) {
        status_ = LoadStatus::INVALID_INPUT;
#if TOML_EXCEPTIONS
        throw TomlError(TomlError::Kind::FILE, "TOML file path contains a null byte");
#else
        return status_;
#endif
    }

#if defined(_WIN32) && !defined(__CYGWIN__) && defined(__cpp_lib_filesystem)
    // Windows file APIs accept native wide paths. TOML diagnostics use UTF-8.
    const auto             utf8 = path.u8string();
    const std::string_view source(reinterpret_cast<const char*>(utf8.data()), utf8.size());
    errno        = 0;
    auto* handle = native.empty() ? nullptr : _wfsopen(native.c_str(), L"rb", _SH_DENYNO);
#else
    const std::string_view source(native);
    errno        = 0;
    auto* handle = std::fopen(native.c_str(), "rb");
#endif
    const std::unique_ptr<std::FILE, decltype(&std::fclose)> file(handle, &std::fclose);
    std::string                                              text;
    if (file) {
        // The C stream reports directory reads and short reads separately from clean EOF.
        std::array<char, 16 * 1024> buffer;
        for (;;) {
            errno            = 0;
            const auto count = std::fread(buffer.data(), 1, buffer.size(), file.get());
            if (count < buffer.size() && std::ferror(file.get())) {
                break;
            }
            text.append(buffer.data(), count);
            if (count < buffer.size()) {
                return Replace(text, source);
            }
        }
    }

    const int error = errno;
    if (IsUnsupported(error)) {
        status_ = LoadStatus::UNSUPPORTED;
        return status_;
    }
    status_ = LoadStatus::IO_ERROR;
#if TOML_EXCEPTIONS
    throw TomlError(
        TomlError::Kind::FILE,
        std::string(source) + (file ? ": cannot read TOML file" : ": cannot open TOML file"));
#else
    return status_;
#endif
#endif
}

/**
 * @brief Accept common configuration spellings without changing the process locale.
 * @param text Unmodified TOML string.
 * @return A boolean or std::nullopt for an unrecognized spelling.
 */
std::optional<bool> Toml::ParseBoolean(std::string_view text) noexcept {
    // The longest accepted token is "false".
    std::array<char, 5> buffer;
    if (text.size() > buffer.size()) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char ch = text[i];
        buffer[i]     = ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + ('a' - 'A')) : ch;
    }
    const std::string_view word(buffer.data(), text.size());
    if (word == "true" || word == "yes" || word == "on" || word == "1") {
        return true;
    }
    if (word == "false" || word == "no" || word == "off" || word == "0") {
        return false;
    }
    return std::nullopt;
}

/**
 * @brief Consume an entire finite decimal using the destination precision.
 * @tparam T Floating-point destination type.
 * @param text Nonempty token with an optional minus sign.
 * @return The number, or std::nullopt for syntax and range errors.
 */
template <typename T>
std::optional<T> Toml::ParseFloat(std::string_view text) {
    T value{};
#if TOML_FLOAT_CHARCONV
    if constexpr (requires { std::from_chars(text.data(), text.data(), value); }) {
        const auto* end    = text.data() + text.size();
        const auto  result = std::from_chars(text.data(), end, value);
        if (result.ec != std::errc{} || result.ptr != end) {
            return std::nullopt;
        }
    } else
#endif
    {
        // Older C++ libraries lack floating-point charconv. Keep the decimal separator fixed.
        if (text.find_first_not_of("0123456789-.eE+") != std::string_view::npos) {
            return std::nullopt;
        }
        std::istringstream input{std::string(text)};
        input.imbue(std::locale::classic());
        input >> std::noskipws >> value;
        if (input.fail() || !input.eof()) {
            return std::nullopt;
        }
        // Some stream implementations silently round underflow to zero.
        if (value == 0 && text.substr(0, text.find_first_of("eE")).find_first_of("123456789") !=
                              std::string_view::npos) {
            return std::nullopt;
        }
    }
    return std::isfinite(value) ? std::optional<T>(value) : std::nullopt;
}

template std::optional<float>       Toml::ParseFloat<float>(std::string_view);
template std::optional<double>      Toml::ParseFloat<double>(std::string_view);
template std::optional<long double> Toml::ParseFloat<long double>(std::string_view);

/**
 * @brief Format scalar values with the parser's locale-independent TOML formatting.
 * @param node Non-string scalar.
 * @return Owned TOML representation.
 */
std::string Toml::ScalarText(const toml::node& node) {
    if (const auto* flag = node.as_boolean()) {
        return flag->get() ? "true" : "false";
    }
    if (const auto* integer = node.as_integer()) {
        return std::to_string(integer->get());
    }
    std::ostringstream output;
    node.visit([&](const auto& value) {
        if constexpr (requires { value.get(); }) {
            toml::impl::print_to_stream(output, value.get());
        }
    });
    return std::move(output).str();
}

/**
 * @brief Walk ordinary dotted paths directly through their tables.
 * @param path Path to resolve relative to the root.
 * @param separator Position of the first separator.
 * @return A borrowed node or nullptr for an absent path.
 * @throws TomlError If the path is malformed or a parent has the wrong type.
 */
const toml::node* Toml::LookupNested(std::string_view path, std::size_t separator) const {
    if (path.find_first_of("[]", separator) != std::string_view::npos) {
        return LookupIndexed(path);
    }

    // Walk the table segments as views and stop as soon as one is absent.
    const auto* table     = &root_;
    auto        remaining = path;
    do {
        const auto* node = table->get(remaining.substr(0, separator));
        if (!node) {
            return nullptr;
        }
        table = node->as_table();
        if (!table) {
#if TOML_EXCEPTIONS
            ThrowInvalidValue(path, *node, toml::node_type::table);
#else
            return nullptr;
#endif
        }
        remaining.remove_prefix(separator + 1);
        separator = remaining.find('.');
    } while (separator != std::string_view::npos);

    return table->get(remaining);
}

/**
 * @brief Traverse array indices with the bundled parser's path tokenization.
 * @param path Path to resolve relative to the root.
 * @return A borrowed node or nullptr for an absent path.
 * @throws TomlError If the path is malformed or a parent has the wrong type.
 */
const toml::node* Toml::LookupIndexed(std::string_view path) const {
    LookupState state{&root_};

    // Move into each table key or array index. Keep checking syntax after an absent segment.
    const bool valid = toml::impl::parse_path(
        path,
        &state,
        [](void* data, std::string_view key) {
            auto& state = *static_cast<LookupState*>(data);
            if (state.node_) {
                const auto* table = state.node_->as_table();
                if (!table) {
                    state.expected_ = toml::node_type::table;
                    return false;
                }
                state.node_ = table->get(key);
            }
            return true;
        },
        [](void* data, std::size_t index) {
            auto& state = *static_cast<LookupState*>(data);
            ++state.indices_;
            if (state.node_) {
                const auto* array = state.node_->as_array();
                if (!array) {
                    state.expected_ = toml::node_type::array;
                    return false;
                }
                state.node_ = array->get(index);
            }
            return true;
        });

    // The bundled path tokenizer allows omitted closing brackets. Typed lookups require them.
    if (valid && (state.indices_ == 0 || state.indices_ == static_cast<std::size_t>(std::count(
                                                               path.begin(), path.end(), ']')))) {
        return state.node_;
    }
#if TOML_EXCEPTIONS
    if (state.expected_ != toml::node_type::none) {
        ThrowInvalidValue(path, *state.node_, state.expected_);
    }
    throw TomlError(
        TomlError::Kind::INVALID_PATH,
        FormatSource(root_.source(), false) + ": invalid key path '" + std::string(path) + "'");
#else
    return nullptr;
#endif
}

#if TOML_EXCEPTIONS
/**
 * @brief Describe a malformed setting without including its value in the diagnostic.
 * @param path Configuration key requested by the caller.
 * @param node Value or parent that could not be used.
 * @param expected Required TOML type.
 * @throws TomlError Always, with the key and source location.
 */
void Toml::ThrowInvalidValue(
    std::string_view  path,
    const toml::node& node,
    toml::node_type   expected) {
    const auto actual  = node.type();
    auto       message = FormatSource(node.source()) + ": key '" + std::string(path) + "': ";
    if (actual == expected) {
        message += "value is outside the range of the requested type";
    } else {
        const auto& names = toml::impl::node_type_friendly_names;
        message += "expected ";
        message += names[static_cast<std::size_t>(expected)];
        message += ", found ";
        message += names[static_cast<std::size_t>(actual)];
    }
    throw TomlError(TomlError::Kind::INVALID_VALUE, message);
}

/**
 * @brief Describe a missing setting using the document name and the requested path.
 * @param path Configuration key requested by the caller.
 * @throws TomlError Always, with the key and source name.
 */
void Toml::ThrowMissingKey(std::string_view path) const {
    throw TomlError(
        TomlError::Kind::MISSING_KEY,
        FormatSource(root_.source(), false) + ": missing required key '" + std::string(path) + "'");
}

#endif

}  // namespace XOS
