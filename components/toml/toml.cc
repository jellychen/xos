/**
 * @file toml.cc
 * @brief Loads TOML documents and instantiates the bundled parser.
 */

#define TOML_IMPLEMENTATION
#include "toml.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <string>
#include <system_error>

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

/**
 * @brief Parse a complete document and translate parser diagnostics.
 * @param text UTF-8 TOML text borrowed during parsing.
 * @param source UTF-8 file name, or an empty view for in-memory text.
 * @return The document and its source metadata.
 * @throws TomlError If the document is malformed.
 */
toml::table ParseDocument(std::string_view text, std::string_view source = {}) {
    try {
        return toml::parse(text, source);
    } catch (const toml::parse_error& error) {
        throw TomlError(
            TomlError::Kind::SYNTAX,
            FormatSource(error.source()) + ": " + std::string(error.description()));
    }
}

}  // namespace

/**
 * @brief Report support for the bundled TOML parser.
 * @return Full support on every build target.
 */
SystemSupport Toml::IsCurrentSystemSupported() noexcept {
    return SystemSupport::SUPPORTED;
}

/**
 * @brief Construct a configuration by reading a file.
 * @param path Path to the TOML file.
 * @return The parsed configuration.
 * @throws TomlError If loading fails.
 */
Toml Toml::FromFile(const std::filesystem::path& path) {
    Toml config;
    config.LoadFile(path);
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
 * @throws TomlError If the document is malformed.
 */
void Toml::Load(std::string_view text) {
    root_ = ParseDocument(text);
}

/**
 * @brief Parse a local TOML file and keep the source path in parse diagnostics.
 * @param path Local file path.
 * @throws TomlError If opening, reading or parsing fails.
 */
void Toml::LoadFile(const std::filesystem::path& path) {
    // Reject embedded nulls before the native file API can truncate the path.
    if (path.native().find(std::filesystem::path::value_type{}) !=
        std::filesystem::path::string_type::npos) {
        throw TomlError(TomlError::Kind::FILE, "TOML file path contains a null byte");
    }

    const auto             utf8Path = path.u8string();
    const std::string_view source(reinterpret_cast<const char*>(utf8Path.data()), utf8Path.size());
    std::ifstream          file(path, std::ios::binary);
    if (!file) {
        throw TomlError(TomlError::Kind::FILE, std::string(source) + ": cannot open TOML file");
    }

    // Read through the native path and pass contiguous bytes to the parser.
    std::array<char, 16 * 1024> buffer;
    std::string                 text;
    while (file) {
        file.read(buffer.data(), buffer.size());
        text.append(buffer.data(), static_cast<std::size_t>(file.gcount()));
    }
    // Some file streams report EOF for a directory as they would for an empty file.
    std::error_code statusError;
    if (file.bad() || !file.eof() ||
        (text.empty() && std::filesystem::is_directory(path, statusError))) {
        throw TomlError(TomlError::Kind::FILE, std::string(source) + ": cannot read TOML file");
    }

    root_ = ParseDocument(text, source);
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
            ThrowInvalidValue(path, *node, toml::node_type::table);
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
    if (state.expected_ != toml::node_type::none) {
        ThrowInvalidValue(path, *state.node_, state.expected_);
    }
    throw TomlError(
        TomlError::Kind::INVALID_PATH,
        FormatSource(root_.source(), false) + ": invalid key path '" + std::string(path) + "'");
}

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

}  // namespace XOS
