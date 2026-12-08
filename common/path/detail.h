/**
 * @file detail.h
 * @brief Shares internal path text, root parsing and native error helpers.
 */

#ifndef COMMON_PATH_DETAIL_H
#define COMMON_PATH_DETAIL_H

#include "path.h"

#include <optional>

namespace XOS::Common::Path::Detail {

#ifdef _WIN32
inline constexpr char             kSeparator  = '\\';
inline constexpr std::string_view kSeparators = "\\/";
#else
inline constexpr char             kSeparator  = '/';
inline constexpr std::string_view kSeparators = "/";
#endif

/**
 * @brief Keeps path text borrowed unless a Windows native path must be encoded.
 */
class Text final {
public:

    /**
     * @brief Borrow path bytes or encode a native Windows path to UTF-8.
     * @param path Path to read.
     */
    explicit Text(PathView path);

    /**
     * @brief Access the UTF-8 or POSIX byte spelling.
     * @return Text valid while this object and the original argument are alive.
     */
    [[nodiscard]] std::string_view Get() const noexcept;

private:

    /**
     * @brief Borrowed input with its original lifetime.
     */
    std::string_view view_;
#ifdef _WIN32
    /**
     * @brief Optional storage for a translated native path.
     */
    std::string encoded_;
#endif
};

/**
 * @brief Borrows the exact drive, root and tail spans of a path string.
 */
struct Root {
    /**
     * @brief Windows drive or UNC prefix, empty for drive-free paths.
     */
    std::string_view drive_;

    /**
     * @brief Root separators between the drive prefix and the first relative component.
     */
    std::string_view root_;

    /**
     * @brief Remainder of the original path after the drive and root spans.
     */
    std::string_view tail_;
};

/**
 * @brief Locate drive and root boundaries without allocating.
 * @param path Input text.
 * @return Three views covering the entire input.
 */
[[nodiscard]] Root ParseRoot(std::string_view path) noexcept;

/**
 * @brief Test whether the character is a host path separator.
 * @param character Input character.
 * @return True when the character delimits path components.
 */
[[nodiscard]] inline bool IsSeparator(char character) noexcept {
    return kSeparators.find(character) != std::string_view::npos;
}

/**
 * @brief Check whether the path has a Windows drive or POSIX absolute root.
 * @param root Parsed root spans.
 * @return True for an absolute path.
 */
[[nodiscard]] bool IsAbsolute(const Root& root) noexcept;

/**
 * @brief Convert a path spelling to native filesystem units.
 * @param text POSIX bytes or UTF-8 on Windows.
 * @return Owned native path, decoded on Windows.
 */
[[nodiscard]] std::filesystem::path MakeNative(std::string_view text);

/**
 * @brief Borrow a native argument or convert a narrow argument into scratch storage.
 * @param argument Input path.
 * @param scratch Storage used for a narrow input.
 * @return Native path owned by the caller or by scratch.
 */
[[nodiscard]] const std::filesystem::path& BorrowNative(
    PathView               argument,
    std::filesystem::path& scratch);

/**
 * @brief Encode a native path without changing its separator spelling.
 * @param path Native path.
 * @return POSIX bytes or UTF-8 on Windows.
 */
[[nodiscard]] std::string EncodeNative(const std::filesystem::path& path);

/**
 * @brief Read an environment value in the platform's path encoding.
 * @param name Borrowed variable name.
 * @return Owned literal value, including an empty one, or no value when unset or invalid.
 */
[[nodiscard]] std::optional<std::string> ReadEnvironment(std::string_view name);

/**
 * @brief Test whether text contains an embedded native terminator.
 * @param path Borrowed path text.
 * @return True when the string contains NUL.
 */
[[nodiscard]] inline bool HasNul(std::string_view path) noexcept {
    return path.find('\0') != std::string_view::npos;
}

#ifdef _WIN32
/**
 * @brief Translate a Win32 error into portable conditions where available.
 * @param error Native error number.
 * @return Error code for the failing filesystem operation.
 */
[[nodiscard]] std::error_code WinError(unsigned long error) noexcept;
#endif

}  // namespace XOS::Common::Path::Detail

#endif  // COMMON_PATH_DETAIL_H
