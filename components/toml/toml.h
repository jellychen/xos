/**
 * @file toml.h
 * @brief Declares typed, read-only access to a TOML configuration.
 */

#ifndef NXR_COMPONENTS_TOML_TOML_H
#define NXR_COMPONENTS_TOML_TOML_H

#include "toml-error.h"

// Compile the bundled parser in toml.cc so consumers only see its declarations and templates.
#define TOML_HEADER_ONLY 0
#include "vendor/toml.hpp"
#undef TOML_HEADER_ONLY

#include <common/types/system-support.h>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>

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

    /**
     * @brief Query the TOML parsing capabilities of the current system and build.
     * @return The component's system support level.
     */
    [[nodiscard]] static SystemSupport IsCurrentSystemSupported() noexcept;

    /**
     * @brief Open a TOML configuration in one expression.
     * @param path Path to the TOML file.
     * @return The parsed configuration.
     * @throws TomlError If the file cannot be loaded.
     */
    [[nodiscard]] static Toml FromFile(const std::filesystem::path& path);

    /**
     * @brief Parse a TOML configuration in one expression.
     * @param text UTF-8 TOML text borrowed for this call.
     * @return The parsed configuration.
     * @throws TomlError If the document is malformed.
     */
    [[nodiscard]] static Toml Parse(std::string_view text);

    /**
     * @brief Replace the configuration with a parsed document.
     * @param text UTF-8 TOML text borrowed for this call. Empty text clears the configuration.
     * @details A failed load preserves the previous document and views.
     * @throws TomlError If the document is malformed.
     */
    void Load(std::string_view text);

    /**
     * @brief Read a file and replace the configuration after successful parsing.
     * @param path Path to the file, relative to the working directory if applicable.
     * @details A failed load preserves the previous document and views.
     * @throws TomlError If the file cannot be loaded.
     */
    void LoadFile(const std::filesystem::path& path);

    /**
     * @brief Find a scalar by its case-sensitive path.
     * @tparam T Requested value type. Defaults to a borrowed string view.
     * @param path Dot-separated keys and optional array indices, such as servers[0].port.
     * @return The value, or std::nullopt if the path is absent.
     * @throws TomlError If the path or configured value is invalid.
     */
    template <typename T = std::string_view>
    [[nodiscard]] std::optional<T> Get(std::string_view path) const& {
        const auto* node = Lookup(path);
        if (!node) {
            return std::nullopt;
        }

        // Use the bundled parser's type mapping for narrower numeric types and string views.
        constexpr auto expected = toml::impl::node_type_of<T>;
        if constexpr (toml::impl::is_native<T> || toml::impl::can_represent_native<T>) {
            if (auto value = node->template value_exact<T>()) {
                return value;
            }
        } else if (node->type() == expected) {
            if (auto value = node->template value<T>()) {
                return value;
            }
        }
        ThrowInvalidValue(path, *node, expected);
    }

    /**
     * @brief Find a scalar or use a supplied default.
     * @tparam T Requested type, inferred from the fallback when omitted.
     * @param path Dot-separated keys with optional zero-based array indices.
     * @param fallback Value used when the path is absent.
     * @return The configured value or fallback. Character strings yield a std::string_view and
     *         borrow from the fallback when used. A std::string fallback yields an owning string.
     * @throws TomlError If the path or configured value is invalid.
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

    /**
     * @brief Prevent a required lookup from borrowing from a temporary document.
     * @tparam T Requested value type.
     * @param path Path to the value.
     */
    template <typename T = std::string_view>
    T Require(std::string_view path) const&& = delete;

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

    /**
     * @brief Owns the parsed values and their table and array structure.
     */
    toml::table root_;
};

}  // namespace XOS

#endif
