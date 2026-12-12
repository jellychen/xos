/**
 * @file ini.h
 * @brief Declares an in-memory index for INI configuration.
 */

#ifndef NXR_COMPONENTS_INI_INI_H
#define NXR_COMPONENTS_INI_INI_H

#include "common/types/system-support.h"

#include <charconv>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <version>

#if defined(__cpp_lib_filesystem)
#include <filesystem>
#endif

namespace XOS {

/**
 * @brief Owns a configuration loaded from INI text or a local file.
 * @details A default-constructed instance is empty. Concurrent reads are safe when no thread
 *          mutates the instance. Synchronize reloads and keep borrowed views within that scope.
 */
class Ini final {
public:

    /**
     * @brief Describes a load attempt. Only LOADED replaces the previous configuration.
     */
    enum class LoadStatus {
        /**
         * @brief The complete input was parsed and published.
         */
        LOADED,

        /**
         * @brief The build or runtime cannot perform file I/O.
         */
        UNSUPPORTED,

        /**
         * @brief The text or path is malformed in an exception-free build.
         */
        INVALID_INPUT,

        /**
         * @brief Opening or reading the file failed in an exception-free build.
         */
        IO_ERROR,
    };

    /**
     * @brief Query the capabilities compiled into this library without opening a file.
     * @return SUPPORTED for memory and file loading, PARTIALLY_SUPPORTED for memory only.
     * @details Emscripten reads its virtual filesystem. WASI needs a preopened directory.
     *          Access to a specific file depends on the host permissions.
     */
    [[nodiscard]] static SystemSupport IsCurrentSystemSupported() noexcept;

    /**
     * @brief Construct an empty configuration without allocating.
     */
    Ini() noexcept;

    /**
     * @brief Construct an independent copy of a configuration.
     * @param other Configuration to copy.
     */
    Ini(const Ini& other);

    /**
     * @brief Transfer a configuration in constant time.
     * @param other Configuration left empty after the move.
     */
    Ini(Ini&& other) noexcept;

    /**
     * @brief Replace this configuration with an independent copy.
     * @param other Configuration to copy.
     * @return This configuration.
     */
    Ini& operator=(const Ini& other);

    /**
     * @brief Replace this configuration by transferring another configuration.
     * @param other Configuration left empty after the move.
     * @return This configuration.
     */
    Ini& operator=(Ini&& other) noexcept;

    /**
     * @brief Release owned configuration storage.
     */
    ~Ini();

    /**
     * @brief Replace the configuration with a parsed copy of the input.
     * @param text INI text borrowed for the duration of this call.
     * @details A successful load invalidates existing views. A failed load preserves the previous
     *          configuration and its views. Empty text clears the configuration.
     *          Input supports LF, CRLF and an optional UTF-8 BOM. Blank lines and full-line
     *          comments starting with ';' or '#' are skipped. Entries use key=value syntax.
     *          Whitespace around names and values is trimmed. The rest of each value is literal.
     *          Repeated sections merge and the last occurrence of a key wins within its section.
     * @return LOADED on success, or INVALID_INPUT for malformed text when exceptions are disabled.
     * @throws std::invalid_argument For malformed text with exceptions enabled, including the line.
     */
    LoadStatus Load(std::string_view text);

    /**
     * @brief Read a local file and replace the configuration.
     * @param path Path to the INI file. Relative paths resolve from the working directory.
     * @details Each call rereads the file and has the same replacement semantics as Load.
     * @return LOADED on success or UNSUPPORTED when file I/O is unavailable. Exception-free
     *         builds return INVALID_INPUT for malformed input and IO_ERROR for file errors.
     * @throws std::invalid_argument For a null byte in the path or invalid INI with exceptions.
     * @throws std::filesystem::filesystem_error For open or read failures with exceptions.
     */
#if defined(__cpp_lib_filesystem)
    LoadStatus LoadFile(const std::filesystem::path& path);
#else
    LoadStatus LoadFile(std::string_view path);
#endif

    /**
     * @brief Look up a global key declared before the first section.
     * @param key Case-sensitive key name.
     * @return A borrowed view of the value, including an empty value, or std::nullopt if absent.
     * @see Get(std::string_view, std::string_view)
     */
    [[nodiscard]] std::optional<std::string_view> Get(std::string_view key) const& noexcept;

    /**
     * @brief Look up a key without allocating or copying its value.
     * @param section Case-sensitive section name, or an empty view for global keys.
     * @param key Case-sensitive key name.
     * @return A view borrowed until the next successful load, assignment, move or destruction,
     *         or std::nullopt if the section or key is absent. Use value_or for a default.
     */
    [[nodiscard]] std::optional<std::string_view> Get(
        std::string_view section,
        std::string_view key) const& noexcept;

    /**
     * @brief Look up and convert a global value.
     * @tparam T Arithmetic type, std::string_view or std::string.
     * @param key Exact global key name.
     * @return Converted value or std::nullopt for a missing or invalid value.
     * @throws std::bad_alloc If an owning string cannot be allocated.
     */
    template <typename T>
    [[nodiscard]] std::optional<T> Get(std::string_view key) const& noexcept(
        !std::is_same_v<T, std::string>) {
        return Get<T>({}, key);
    }

    /**
     * @brief Convert a complete value on demand without changing the stored text.
     * @tparam T Arithmetic type, std::string_view (borrowed) or std::string (owned).
     * @param section Exact section name, or an empty name for global keys.
     * @param key Exact key name.
     * @return Converted value or std::nullopt for missing, malformed or out-of-range values.
     * @details Numbers are decimal and may start with a plus. Finite floating-point values
     *          may use scientific notation. Booleans accept 1/0, true/false, yes/no and on/off
     *          ignoring ASCII case. Empty values are valid only for strings.
     * @throws std::bad_alloc If an owning string cannot be allocated.
     */
    template <typename T>
    [[nodiscard]] std::optional<T> Get(std::string_view section, std::string_view key)
        const& noexcept(!std::is_same_v<T, std::string>) {
        auto text = Get(section, key);
        if constexpr (std::is_same_v<T, std::string_view> || std::is_same_v<T, std::string>) {
            return std::optional<T>(text);
        } else {
            static_assert(std::is_arithmetic_v<T>, "Expected an arithmetic type or string");
            if (!text || text->empty()) {
                return std::nullopt;
            }
            if constexpr (std::is_same_v<T, bool>) {
                return ParseBoolean(*text);
            } else {
                return ParseNumber<T>(*text);
            }
        }
    }

    /**
     * @brief Read a global number or boolean with a default.
     * @tparam T Requested type, inferred from the default when omitted.
     * @tparam U Arithmetic default type. Two string arguments always select a section and key.
     * @param key Exact global key name.
     * @param fallback Value used when the key is missing or conversion fails.
     * @return Converted value or the supplied default.
     */
    template <typename T = void, typename U>
        requires std::is_arithmetic_v<U> && (std::is_void_v<T> || std::is_arithmetic_v<T>)
    [[nodiscard]] auto Get(std::string_view key, U fallback) const& noexcept {
        using Value = std::conditional_t<std::is_void_v<T>, U, T>;
        return Get<Value>(key).value_or(fallback);
    }

    /**
     * @brief Read a value with a default, inferring the requested type when omitted.
     * @tparam T Arithmetic type, std::string or std::string_view.
     * @param section Exact section name, or an empty name for global keys.
     * @param key Exact key name.
     * @param fallback Value used for a missing key or failed conversion.
     * @return Converted value or the supplied default. String views borrow from the selected
     * source.
     * @throws std::bad_alloc If an owning string cannot be allocated.
     */
    template <typename T>
        requires(
            std::is_arithmetic_v<T> || std::is_same_v<T, std::string> ||
            std::is_same_v<T, std::string_view>)
    [[nodiscard]] T Get(std::string_view section, std::string_view key, const T& fallback)
        const& noexcept(!std::is_same_v<T, std::string>) {
        return Get<T>(section, key).value_or(fallback);
    }

    /**
     * @brief Supply a borrowed string default, including a string literal.
     * @param section Section name, or an empty name for global keys.
     * @param key Exact key name.
     * @param fallback Text that must outlive the returned view when used.
     * @return Borrowed text, preserving an explicitly empty value.
     */
    [[nodiscard]] std::string_view
    Get(std::string_view section, std::string_view key, std::string_view fallback) const& noexcept {
        return Get(section, key).value_or(fallback);
    }

    /**
     * @brief Prevent lookups from borrowing text from a temporary configuration.
     * @tparam T Explicitly requested type, if any.
     * @tparam Args Lookup argument types.
     * @param args Lookup arguments.
     */
    template <typename T = void, typename... Args>
    void Get(Args&&... args) const&& = delete;

private:

    class Snapshot;

    /**
     * @brief Recognize a complete ASCII boolean token.
     * @param text Nonempty value borrowed from the index.
     * @return Boolean value or std::nullopt for an unknown spelling.
     */
    static std::optional<bool> ParseBoolean(std::string_view text) noexcept;

    /**
     * @brief Parse a decimal with the destination type's range and precision.
     * @tparam T Floating-point type.
     * @param text Nonempty numeric token with an optional leading minus.
     * @return Finite value or std::nullopt on invalid input or a range error.
     */
    template <typename T>
    static std::optional<T> ParseFloat(std::string_view text) noexcept;

    /**
     * @brief Normalize one optional leading plus and require a complete decimal token.
     * @tparam T Numeric destination other than bool.
     * @param text Nonempty stored value.
     * @return Converted number or std::nullopt on a syntax or range error.
     */
    template <typename T>
    static std::optional<T> ParseNumber(std::string_view text) noexcept {
        if (text.front() == '+') {
            text.remove_prefix(1);
            if (text.empty() || text.front() == '-' || text.front() == '+') {
                return std::nullopt;
            }
        }
        if constexpr (std::is_floating_point_v<T>) {
            return ParseFloat<T>(text);
        } else {
            // Character types also use a same-width integer accepted by from_chars.
            using Integer = std::
                conditional_t<std::is_signed_v<T>, std::make_signed_t<T>, std::make_unsigned_t<T>>;
            Integer     number;
            const auto* end    = text.data() + text.size();
            const auto  parsed = std::from_chars(text.data(), end, number);
            if (parsed.ec != std::errc{} || parsed.ptr != end) {
                return std::nullopt;
            }
            return static_cast<T>(number);
        }
    }

    /**
     * @brief Owns the current text and index. A null pointer represents an empty configuration.
     */
    std::unique_ptr<const Snapshot> snapshot_;
};

}  // namespace XOS

#endif
