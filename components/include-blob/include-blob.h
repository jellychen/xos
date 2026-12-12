/**
 * @file include-blob.h
 * @brief Read-only views of files embedded in a program.
 */

#ifndef XOS_COMPONENTS_INCLUDE_BLOB_INCLUDE_BLOB_H
#define XOS_COMPONENTS_INCLUDE_BLOB_INCLUDE_BLOB_H

#include "system-support.h"

#if XOS_INCLUDE_BLOB_HAS_VIEWS
#include <cstddef>
#include <span>
#include <string_view>
#endif

namespace XOS::IncludeBlob {

/**
 * @brief Borrows an embedded file for the lifetime of its executable or library.
 * @details All views share the original storage and can be read concurrently.
 */
class Blob {
public:

    /**
     * @brief Creates an unavailable asset, distinct from an embedded zero-length file.
     */
    constexpr Blob() noexcept = default;

    /**
     * @brief Checks whether this particular file fits the target's supported representation.
     * @return SUPPORTED for an embedded file, including an empty one, or UNSUPPORTED otherwise.
     */
    [[nodiscard]] constexpr SystemSupport Support() const noexcept {
#if XOS_INCLUDE_BLOB_HAS_VIEWS
        return text_.data() ? SystemSupport::SUPPORTED : SystemSupport::UNSUPPORTED;
#else
        return SystemSupport::UNSUPPORTED;
#endif
    }

#if XOS_INCLUDE_BLOB_HAS_VIEWS
    /**
     * @brief Creates a view over an array whose final byte is a NUL terminator.
     * @tparam Size Array size including the terminator.
     * @param storage NUL-terminated array with static storage duration.
     */
    template <std::size_t Size>
    constexpr explicit Blob(const char (&storage)[Size]) noexcept {
        if constexpr (IsCurrentSystemSupported() == SystemSupport::SUPPORTED) {
            text_ = std::string_view(storage, Size - 1);
        }
    }

    /**
     * @brief Returns the complete file as bytes.
     * @return Borrowed bytes excluding the appended terminator, or an empty span if unavailable.
     */
    [[nodiscard]] std::span<const std::byte> Bytes() const noexcept {
        return std::as_bytes(std::span(text_.data(), text_.size()));
    }

    /**
     * @brief Returns the start of the file's byte storage.
     * @return Borrowed pointer even for an empty file, or null for an unavailable asset.
     */
    [[nodiscard]] const std::byte* Data() const noexcept {
        return Bytes().data();
    }

    /**
     * @brief Returns the complete file as text without interpreting its encoding.
     * @return Borrowed text retaining embedded NUL bytes, or an empty view if unavailable.
     */
    [[nodiscard]] constexpr std::string_view Text() const noexcept {
        return text_;
    }

    /**
     * @brief Returns the file as a NUL-terminated string for use with C APIs.
     * @return Borrowed pointer up to the first NUL, or an empty string if unavailable.
     */
    [[nodiscard]] constexpr const char* CStr() const noexcept {
        return text_.data() ? text_.data() : "";
    }

    /**
     * @brief Returns the original file size in bytes.
     * @return File size excluding the appended terminator, or zero if unavailable.
     */
    [[nodiscard]] constexpr std::size_t Size() const noexcept {
        return text_.size();
    }

    /**
     * @brief Checks whether the original file was empty.
     * @return True for an empty or unavailable file. Use Support() to distinguish the two.
     */
    [[nodiscard]] constexpr bool IsEmpty() const noexcept {
        return text_.empty();
    }

private:

    /**
     * @brief Borrowed contents excluding the terminator. A null data pointer marks unavailability.
     */
    std::string_view text_{};
#endif
};

}

#endif  // XOS_COMPONENTS_INCLUDE_BLOB_INCLUDE_BLOB_H
