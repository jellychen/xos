/**
 * @file include-blob.h
 * @brief Read-only views of files embedded in a program.
 */

#ifndef XOS_COMPONENTS_INCLUDE_BLOB_INCLUDE_BLOB_H
#define XOS_COMPONENTS_INCLUDE_BLOB_INCLUDE_BLOB_H

#include <cstddef>
#include <span>
#include <string_view>

namespace XOS::IncludeBlob {

/**
 * @brief Borrows an embedded file for the lifetime of its executable or library.
 * @details All views share the original storage and can be read concurrently.
 */
class Blob {
public:

    /**
     * @brief Creates a view over an array whose final byte is a NUL terminator.
     * @tparam Size Array size including the terminator.
     * @param storage NUL-terminated array with static storage duration.
     */
    template <std::size_t Size>
    constexpr explicit Blob(const char (&storage)[Size]) noexcept : text_(storage, Size - 1) {
    }

    /**
     * @brief Returns the complete file as bytes.
     * @return Borrowed bytes excluding the appended terminator.
     */
    [[nodiscard]] std::span<const std::byte> Bytes() const noexcept {
        return std::as_bytes(std::span(text_.data(), text_.size()));
    }

    /**
     * @brief Returns the start of the file's byte storage.
     * @return Borrowed byte pointer, including for an empty file.
     */
    [[nodiscard]] const std::byte* Data() const noexcept {
        return Bytes().data();
    }

    /**
     * @brief Returns the complete file as text without interpreting its encoding.
     * @return Borrowed text including any NUL bytes already present in the file.
     */
    [[nodiscard]] constexpr std::string_view Text() const noexcept {
        return text_;
    }

    /**
     * @brief Returns the file as a NUL-terminated string for use with C APIs.
     * @return Borrowed character pointer. A C string ends at the first NUL byte.
     */
    [[nodiscard]] constexpr const char* CStr() const noexcept {
        return text_.data();
    }

    /**
     * @brief Returns the original file size in bytes.
     * @return Number of file bytes excluding the appended terminator.
     */
    [[nodiscard]] constexpr std::size_t Size() const noexcept {
        return text_.size();
    }

    /**
     * @brief Checks whether the original file was empty.
     * @return True if the file contains zero bytes.
     */
    [[nodiscard]] constexpr bool IsEmpty() const noexcept {
        return text_.empty();
    }

private:

    /**
     * @brief Borrowed file contents, excluding the appended terminator.
     */
    std::string_view text_;
};

}

#endif  // XOS_COMPONENTS_INCLUDE_BLOB_INCLUDE_BLOB_H
