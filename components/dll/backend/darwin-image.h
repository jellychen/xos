/**
 * @file darwin-image.h
 * @brief Retains the native Darwin loader reference and its file-backed metadata.
 */

#ifndef XOS_DLL_BACKEND_DARWIN_IMAGE_H
#define XOS_DLL_BACKEND_DARWIN_IMAGE_H

#include <filesystem>

#include <sys/stat.h>

namespace XOS::Dll::Detail {

/**
 * @brief Check whether dyld path overrides prevent identifying an image's backing file.
 * @return True when an override can redirect library loads to a different file.
 */
[[nodiscard]] bool HasDyldPathOverrides() noexcept;

/**
 * @brief Owns one dyld reference and optionally pins the file it was opened from.
 * @details Allocate this object before calling dlopen(). The descriptor follows the inode
 *          through an atomic rename or unlink of the original path.
 */
struct DarwinImage final {
    /**
     * @brief Create an empty image with no owned native resources.
     */
    DarwinImage() = default;

    /**
     * @brief Release the dyld reference and close the inspection descriptor.
     */
    ~DarwinImage();

    /**
     * @brief Prevent copying the owned loader reference and descriptor.
     * @param other Image whose ownership cannot be copied.
     */
    DarwinImage(const DarwinImage& other) = delete;

    /**
     * @brief Prevent overwriting an image with copied native resources.
     * @param other Image whose ownership cannot be copied.
     * @return This image.
     */
    DarwinImage& operator=(const DarwinImage& other) = delete;

    /**
     * @brief Capture file identity before invoking dyld.
     * @param path Absolute path passed to dyld.
     */
    void CaptureFile(const std::filesystem::path& path) noexcept;

    /**
     * @brief Drop the inspection descriptor if the loader path changed during load.
     * @param path Absolute path originally passed to dyld.
     */
    void ConfirmFile(const std::filesystem::path& path) noexcept;

    /**
     * @brief Check that the retained file still has its original size and modification time.
     * @return True when a readable file descriptor still matches the captured metadata.
     */
    [[nodiscard]] bool HasUnmodifiedFile() const noexcept;

    /**
     * @brief Native dyld handle, null until dlopen succeeds.
     */
    void* handle_ = nullptr;

    /**
     * @brief Owned read-only descriptor for Mach-O inspection, or -1 when unavailable.
     */
    int file_ = -1;

private:

    /**
     * @brief Close and invalidate the inspection descriptor if present.
     */
    void ReleaseFile() noexcept;

    /**
     * @brief File identity and content metadata recorded before load.
     */
    struct stat original_{};
};

}  // namespace XOS::Dll::Detail

#endif  // XOS_DLL_BACKEND_DARWIN_IMAGE_H
