/**
 * @file toml.h
 * @brief Declares typed, read-only access to a TOML configuration.
 */

#ifndef NXR_COMPONENTS_TOML_TOML_H
#define NXR_COMPONENTS_TOML_TOML_H

#include "toml-error.h"

// Compile the bundled parser in toml.cc so consumers only see its declarations and templates.
#define TOML_HEADER_ONLY 0
#if defined(XOS_TOML_PORTABLE_PARSER)
#include <toml-portable.hpp>
#else
#include "vendor/toml.hpp"
#endif
#undef TOML_HEADER_ONLY

#include "common/types/system-support.h"

#include <charconv>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <version>

#if defined(__cpp_lib_filesystem)
#include <filesystem>
#endif

namespace XOS {

/**
 * @brief Owns a TOML document loaded from UTF-8 text or a local file.
 * @details A default-constructed configuration is empty. Concurrent reads are safe while the
 *          instance is unmodified. String and node views borrow from the document and must not
 *          outlive its next successful load, assignment, move or destruction.
 */
class Toml final {
public:

    /**
     * @brief Read-only borrowed view of a TOML value, table or array.
     */
    using NodeView = toml::node_view<const toml::node>;

#if defined(__cpp_lib_filesystem)
    /**
     * @brief Native path accepted by file loaders.
     */
    using FilePath = std::filesystem::path;
#else
    /**
     * @brief UTF-8 path accepted when the standard library lacks filesystem types.
     */
    using FilePath = std::string_view;
#endif

    /**
     * @brief Result of the most recent load. Only LOADED publishes a new document.
     */
    enum class LoadStatus {
        /**
         * @brief The configuration is ready for queries.
         */
        LOADED,
        /**
         * @brief File I/O is unavailable in the build or runtime.
         */
        UNSUPPORTED,
        /**
         * @brief The TOML text or file path is invalid.
         */
        INVALID_INPUT,
        /**
         * @brief An individual file could not be opened or read.
         */
        IO_ERROR,
    };

    /**
     * @brief Query the TOML parsing capabilities of the current system and build.
     * @return SUPPORTED for file and text loading, PARTIALLY_SUPPORTED for text only.
     */
    [[nodiscard]] static SystemSupport IsCurrentSystemSupported() noexcept;

    /**
     * @brief Check the latest load, including a factory call on exception-free targets.
     * @return The last load result, initially LOADED for an empty document.
     */
    [[nodiscard]] LoadStatus Status() const noexcept {
        return status_;
    }

    /**
     * @brief Open a TOML configuration in one expression.
     * @param path Path to the TOML file.
     * @return The parsed configuration. Check Status() when exceptions are disabled.
     * @throws TomlError If the file cannot be loaded, including unsupported file I/O.
     */
    [[nodiscard]] static Toml FromFile(const FilePath& path);

    /**
     * @brief Parse a TOML configuration in one expression.
     * @param text UTF-8 TOML text borrowed for this call.
     * @return The parsed configuration. Check Status() when exceptions are disabled.
     * @throws TomlError If the document is malformed.
     */
    [[nodiscard]] static Toml Parse(std::string_view text);

    /**
     * @brief Replace the configuration with a parsed document.
     * @param text UTF-8 TOML text borrowed for this call. Empty text clears the configuration.
     * @details A failed load preserves the previous document and views.
     * @return LOADED on success or INVALID_INPUT for malformed input without exceptions.
     * @throws TomlError For malformed input with exceptions enabled.
     */
    LoadStatus Load(std::string_view text);

    /**
     * @brief Read a file and replace the configuration after successful parsing.
     * @param path Path to the file, relative to the working directory if applicable.
     * @details A failed load preserves the previous document and views.
     * @return LOADED or UNSUPPORTED. Without exceptions, errors also return a status.
     * @throws TomlError For invalid input or file errors with exceptions enabled.
     */
    LoadStatus LoadFile(const FilePath& path);

    /**
     * @brief Find a scalar by its case-sensitive path.
     * @tparam T Requested value type. Defaults to a borrowed string view.
     * @param path Dot-separated keys and optional array indices, such as servers[0].port.
     * @details Numbers and booleans accept compatible scalar and string values.
     *          Request std::string to format a scalar. Views only borrow stored strings.
     * @return The converted value or std::nullopt if absent. Without exceptions, invalid
     *         paths and values also produce std::nullopt.
     * @throws TomlError For invalid paths and failed conversions with exceptions enabled.
     */
    template <typename T = std::string_view>
    [[nodiscard]] std::optional<T> Get(std::string_view path) const& {
        const auto* node = Lookup(path);
        if (!node) {
            return std::nullopt;
        }

        if (auto value = Convert<T>(*node)) {
            return value;
        }
#if TOML_EXCEPTIONS
        ThrowInvalidValue(path, *node, toml::impl::node_type_of<T>);
#else
        return std::nullopt;
#endif
    }

    /**
     * @brief Find a scalar or use a supplied default.
     * @tparam T Requested type, inferred from the fallback when omitted.
     * @param path Dot-separated keys with optional zero-based array indices.
     * @param fallback Value used when Get<T> returns std::nullopt.
     * @return The configured value or fallback. Character strings yield a std::string_view and
     *         borrow from the fallback when used. A std::string fallback yields an owning string.
     * @throws TomlError For invalid paths and failed conversions with exceptions enabled.
     */
    template <typename T>
    [[nodiscard]] auto Get(std::string_view path, const T& fallback) const& {
        // A literal or character pointer should yield a sized, borrowed string.
        using Default = std::decay_t<T>;
        using Value   = std::conditional_t<
              std::is_same_v<Default, const char*> || std::is_same_v<Default, char*>,
              std::string_view,
              T>;
        return Get<Value>(path).value_or(fallback);
    }

#if TOML_EXCEPTIONS
    /**
     * @brief Read a required configuration value.
     * @tparam T Requested value type. Defaults to a borrowed string view.
     * @param path Dot-separated keys with optional zero-based array indices.
     * @return The configured value.
     * @throws TomlError If the value is missing or the path or configured value is invalid.
     */
    template <typename T = std::string_view>
    [[nodiscard]] T Require(std::string_view path) const& {
        if (auto value = Get<T>(path)) {
            return *std::move(value);
        }
        ThrowMissingKey(path);
    }
#endif

    /**
     * @brief Find any TOML node without allocating or copying the value.
     * @param path Dot-separated keys with optional zero-based array indices.
     * @return A borrowed view, or an empty view if the path cannot be resolved.
     */
    [[nodiscard]] NodeView Find(std::string_view path) const& noexcept {
        return root_.at_path(path);
    }

    /**
     * @brief Access the root table for iteration or literal keys such as "name.with.dots".
     * @return A borrowed view of the root table. Index it with exact keys.
     */
    [[nodiscard]] NodeView Root() const& noexcept {
        return NodeView{root_};
    }

    /**
     * @brief Prevent a scalar lookup from borrowing from a temporary document.
     * @tparam T Requested value type.
     * @param path Path to the value.
     */
    template <typename T = std::string_view>
    std::optional<T> Get(std::string_view path) const&& = delete;

    /**
     * @brief Prevent a defaulted lookup from borrowing from a temporary document.
     * @tparam T Requested value type.
     * @param path Path to the value.
     * @param fallback Value to return if lookup fails.
     */
    template <typename T>
    auto Get(std::string_view path, const T& fallback) const&& = delete;

#if TOML_EXCEPTIONS
    /**
     * @brief Prevent a required lookup from borrowing from a temporary document.
     * @tparam T Requested value type.
     * @param path Path to the value.
     */
    template <typename T = std::string_view>
    T Require(std::string_view path) const&& = delete;
#endif

    /**
     * @brief Prevent borrowing a node from a temporary document.
     * @param path Path to the node.
     */
    NodeView Find(std::string_view path) const&& = delete;

    /**
     * @brief Prevent borrowing the root of a temporary document.
     */
    NodeView Root() const&& = delete;

private:

    /**
     * @brief Convert an entire decimal token, rejecting partial or out-of-range input.
     * @tparam T Arithmetic destination other than bool.
     * @param text Original TOML string value.
     * @return Converted number, or std::nullopt for an invalid token.
     */
    template <typename T>
    static std::optional<T> ParseNumber(std::string_view text) {
        if (text.starts_with('+')) {
            text.remove_prefix(1);
            if (text.starts_with('-') || text.starts_with('+')) {
                return std::nullopt;
            }
        }
        if (text.empty()) {
            return std::nullopt;
        }
        if constexpr (std::is_floating_point_v<T>) {
            return ParseFloat<T>(text);
        } else {
            // Read through an integer accepted by charconv even for character destinations.
            using Signed   = std::make_signed_t<T>;
            using Unsigned = std::make_unsigned_t<T>;
            using Integer  = std::conditional_t<std::is_signed_v<T>, Signed, Unsigned>;
            Integer     value;
            const auto* end    = text.data() + text.size();
            const auto  result = std::from_chars(text.data(), end, value);
            if (result.ec != std::errc{} || result.ptr != end) {
                return std::nullopt;
            }
            return static_cast<T>(value);
        }
    }

    /**
     * @brief Convert a scalar, keeping borrowed strings tied to the original node.
     * @tparam T Destination type.
     * @param node Existing configuration value.
     * @return The converted value, or std::nullopt for incompatible input.
     */
    template <typename T>
    static std::optional<T> Convert(const toml::node& node) {
        if constexpr (std::is_arithmetic_v<T>) {
            if (const auto* text = node.as_string()) {
                if constexpr (std::is_same_v<T, bool>) {
                    return ParseBoolean(text->get());
                } else {
                    return ParseNumber<T>(text->get());
                }
            }
            if constexpr (std::is_same_v<T, bool>) {
                // Only zero and one have an unambiguous numeric boolean representation.
                if (node.is_number()) {
                    const auto number = node.value<int>();
                    if (!number || (*number != 0 && *number != 1)) {
                        return std::nullopt;
                    }
                    return *number == 1;
                }
            } else if constexpr (std::is_floating_point_v<T>) {
                if (const auto* flag = node.as_boolean()) {
                    return static_cast<T>(flag->get());
                }
                if constexpr (std::is_same_v<T, float>) {
                    // Reject underflow to zero just as we do for a quoted decimal.
                    if (const auto* number = node.as_floating_point()) {
                        const auto value = node.value<float>();
                        if (value && *value == 0 && number->get() != 0) {
                            return std::nullopt;
                        }
                        return value;
                    }
                }
            }
        } else if constexpr (std::is_same_v<T, std::string>) {
            if (node.is_value() && !node.is_string()) {
                return ScalarText(node);
            }
        }

        // toml++ checks integer widths, floating-point ranges and fractional truncation.
        return node.value<T>();
    }

    /**
     * @brief Interpret a boolean token without locale-dependent case conversion.
     * @param text Original string value.
     * @return Boolean value or std::nullopt for an unknown spelling.
     */
    static std::optional<bool> ParseBoolean(std::string_view text) noexcept;

    /**
     * @brief Read a finite decimal independently of the global locale.
     * @tparam T Destination floating-point type.
     * @param text Nonempty token without an initial plus sign.
     * @return A number or std::nullopt for invalid input.
     */
    template <typename T>
    static std::optional<T> ParseFloat(std::string_view text);

    /**
     * @brief Format a non-string scalar in TOML notation.
     * @param node Boolean, number or temporal value.
     * @return An owned string.
     */
    static std::string ScalarText(const toml::node& node);

    /**
     * @brief Publish the document after validating the complete input.
     * @param text UTF-8 TOML document.
     * @param source UTF-8 path, empty for memory loads.
     * @return LOADED or INVALID_INPUT.
     * @throws TomlError For syntax errors when exceptions are enabled.
     */
    LoadStatus Replace(std::string_view text, std::string_view source);

    /**
     * @brief Resolve a typed lookup and detect incompatible parent nodes.
     * @param path Dot-separated keys with optional zero-based array indices.
     * @return A borrowed node or nullptr for an absent path.
     * @throws TomlError If the path or a parent node is invalid.
     */
    [[nodiscard]] const toml::node* Lookup(std::string_view path) const {
        const auto separator = path.find_first_of(".[]");
        if (separator == std::string_view::npos) {
            return root_.get(path);
        }
        return LookupNested(path, separator);
    }

    /**
     * @brief Traverse a path containing table separators or array indices.
     * @param path Path to resolve relative to the root.
     * @param separator Position of its first separator.
     * @return A borrowed node or nullptr for an absent path.
     * @throws TomlError If the path or a parent node is invalid.
     */
    [[nodiscard]] const toml::node* LookupNested(std::string_view path, std::size_t separator)
        const;

    /**
     * @brief Traverse a path containing array index syntax.
     * @param path Path to resolve relative to the root.
     * @return A borrowed node or nullptr for an absent path.
     * @throws TomlError If an index or parent node is invalid.
     */
    [[nodiscard]] const toml::node* LookupIndexed(std::string_view path) const;

#if TOML_EXCEPTIONS
    /**
     * @brief Report a type mismatch or range error at the configured value.
     * @param path Configuration key requested by the caller.
     * @param node Value or parent that could not be used.
     * @param expected Required TOML type.
     * @throws TomlError Always, with the key and source location.
     */
    [[noreturn]] static void
    ThrowInvalidValue(std::string_view path, const toml::node& node, toml::node_type expected);

    /**
     * @brief Report a missing required configuration key.
     * @param path Configuration key requested by the caller.
     * @throws TomlError Always, with the key and source name.
     */
    [[noreturn]] void ThrowMissingKey(std::string_view path) const;
#endif

    /**
     * @brief Last load result, independent of the retained document.
     */
    LoadStatus status_ = LoadStatus::LOADED;

    /**
     * @brief Owns the parsed values and their table and array structure.
     */
    toml::table root_;
};

}  // namespace XOS

#endif
