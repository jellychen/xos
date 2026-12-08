/**
 * @file mapped-file-native.h
 * @brief Internal platform operations for mapped file views.
 */

#ifndef COMMON_FILES_MAPPED_FILE_NATIVE_H
#define COMMON_FILES_MAPPED_FILE_NATIVE_H

#include "mapped-file.h"

namespace XOS::Common::Detail {

/**
 * @brief Unnamed native image view with its exact PE virtual image length.
 */
struct CodeImageView {
    /**
     * @brief Native image base address to unmap.
     */
    void* address_;

    /**
     * @brief Number of readable non-executable image bytes.
     */
    std::size_t size_;
};

/**
 * @brief Create a native non-executable view of a complete Windows PE image.
 * @param file Borrowed open file.
 * @param maxBytes Maximum accepted virtual image size.
 * @return Native view, unsupported, or a format, size or filesystem error.
 */
Result<CodeImageView, std::error_code> MapNativeCodeImage(
    const File& file,
    std::size_t maxBytes) noexcept;

/**
 * @brief Query the minimum alignment of a native view's file offset.
 * @return Alignment in bytes or zero if mapping is unavailable.
 */
std::size_t FileMappingAlignment() noexcept;

/**
 * @brief Back an extending view with storage without overwriting existing bytes.
 * @param file Open writable file.
 * @param offset First requested byte.
 * @param end Exclusive end of the view.
 * @param currentLength File length observed under the caller's synchronization.
 * @return Empty status or a filesystem error.
 */
std::error_code AllocateFileView(
    File&        file,
    std::int64_t offset,
    std::int64_t end,
    std::int64_t currentLength) noexcept;

/**
 * @brief Create a view with an aligned base and validated nonempty length.
 * @param handle Borrowed backing file handle.
 * @param offset Aligned native file offset.
 * @param size View length including its hidden prefix.
 * @param access Requested access policy.
 * @return Native base address or a system error.
 */
Result<void*, std::error_code> MapNativeFile(
    File::Native       handle,
    std::int64_t       offset,
    std::size_t        size,
    MappedFile::Access access) noexcept;

/**
 * @brief Release a native mapped view.
 * @param address Native base address.
 * @param size Length of the native view.
 */
void UnmapNativeFile(void* address, std::size_t size) noexcept;

/**
 * @brief Synchronize dirty pages in a shared native file view.
 * @param address Native base address.
 * @param size Length of the native view.
 * @return Empty status or a system error.
 */
std::error_code FlushNativeFileView(void* address, std::size_t size) noexcept;

}  // namespace XOS::Common::Detail

#endif  // COMMON_FILES_MAPPED_FILE_NATIVE_H
