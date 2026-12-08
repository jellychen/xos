/**
 * @file mapped-file.h
 * @brief Owns read-only, shared writable or copy-on-write file mappings.
 */

#ifndef COMMON_FILES_MAPPED_FILE_H
#define COMMON_FILES_MAPPED_FILE_H

#include "file.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <system_error>

namespace XOS::Common {

/**
 * @brief Move-only mapping of a regular file or a byte range within it.
 * @details Coordinate concurrent access to mapped bytes, and prevent truncation of the
 *          backing file while a view is live. Page faults may block or fail outside the API.
 */
class MappedFile final {
public:

    /**
     * @brief Protection and persistence policy for a mapping.
     */
    enum class Access {
        /**
         * @brief Borrow read-only mapped bytes.
         */
        READ_ONLY,
        /**
         * @brief Share changes with the backing file.
         */
        READ_WRITE,
        /**
         * @brief Modify private copies of touched pages.
         */
        READ_WRITE_COPY,
        /**
         * @brief Extend the file as needed and map pages shared with it.
         */
        READ_WRITE_EXTEND,
        /**
         * @brief View a whole Windows PE image in virtual layout for prefetching.
         */
        READ_CODE_IMAGE,
    };

    /**
     * @brief An explicit byte range within the backing file.
     */
    struct Region {
        /**
         * @brief Nonnegative first byte offset.
         */
        std::int64_t offset_ = 0;

        /**
         * @brief Number of bytes to expose to the caller.
         */
        std::size_t size_ = 0;
    };

    /**
     * @brief Transfer a mapping and leave the source empty.
     * @param other Mapping to move from.
     */
    MappedFile(MappedFile&& other) noexcept;

    /**
     * @brief Release this mapping and transfer the source mapping.
     * @param other Mapping to move from.
     * @return This instance.
     */
    MappedFile& operator=(MappedFile&& other) noexcept;

    /**
     * @brief Unmap the owned region and invalidate outstanding views.
     */
    ~MappedFile();

    /**
     * @brief Open and map a regular file without allocating storage for its contents.
     * @param path Regular file to map. Links to regular files are followed.
     * @param maxBytes Maximum mapping length in bytes. Empty files require no mapping.
     * @return Owned mapping or an operating-system or range error.
     */
    [[nodiscard]] static Result<MappedFile, std::error_code> Open(
        const std::filesystem::path& path,
        std::size_t                  maxBytes);

    /**
     * @brief Open an existing path and map the whole file with the requested protection.
     * @param path Regular file to map.
     * @param maxBytes Maximum mapping length.
     * @param access Protection and persistence policy. Extension requires an explicit range.
     * @return Owned mapping or an error.
     * @details READ_CODE_IMAGE measures maxBytes against the virtual image size and requires
     *          a native non-executable image view. Unavailable platforms return unsupported.
     */
    [[nodiscard]] static Result<MappedFile, std::error_code>
    Open(const std::filesystem::path& path, std::size_t maxBytes, Access access);

    /**
     * @brief Consume an open file and map its complete contents.
     * @param file File open for reading, and for writing if sharing changes.
     * @param maxBytes Maximum mapping length.
     * @param access Protection and persistence policy. Extension requires an explicit range.
     * @return Owned mapping or an error.
     * @details READ_CODE_IMAGE maps a non-executable PE image in its virtual layout.
     */
    [[nodiscard]] static Result<MappedFile, std::error_code>
    Map(File file, std::size_t maxBytes, Access access = Access::READ_ONLY) noexcept;

    /**
     * @brief Consume an open file and map the specified byte range.
     * @param file File open for reading, and for writing if sharing changes.
     * @param region First byte offset and length. Byte offsets need not be page-aligned.
     * @param access Protection and persistence policy. READ_CODE_IMAGE requires a whole file.
     * @return Owned mapping or an error.
     * @details A nonempty extending range may grow the file even if mapping later fails.
     *          The caller must serialize extension with other writes and size changes.
     */
    [[nodiscard]] static Result<MappedFile, std::error_code>
    Map(File file, Region region, Access access = Access::READ_ONLY) noexcept;

    /**
     * @brief Borrow the mapped range without copying its contents.
     * @return Span valid until the mapping's owner is destroyed or replaced.
     */
    [[nodiscard]] std::span<const std::uint8_t> Bytes() const noexcept;

    /**
     * @brief Borrow writable bytes for a shared or copy-on-write mapping.
     * @return Writable span with the same lifetime as Bytes(), or empty for a read-only view.
     */
    [[nodiscard]] std::span<std::uint8_t> WritableBytes() noexcept;

    /**
     * @brief Ask the operating system to synchronize shared changes to storage.
     * @return Empty status, operation_not_supported for read-only or private mappings,
     *         or a concrete filesystem failure.
     */
    [[nodiscard]] std::error_code Flush() const noexcept;

private:

    /**
     * @brief Construct a mapping with both native and caller-visible bounds.
     * @param file File backing the view.
     * @param address Start of the native view, or nullptr for an empty view.
     * @param displacement Offset from the native view to the first exposed byte.
     * @param size Length in bytes exposed to the caller.
     * @param access Protection and persistence policy.
     */
    MappedFile(
        File        file,
        void*       address,
        std::size_t displacement,
        std::size_t size,
        Access      access) noexcept;

    /**
     * @brief Validate access and perform the native map.
     * @param file File to consume.
     * @param region Requested byte range, or empty to map the entire file.
     * @param maxBytes Maximum exposed mapping length.
     * @param access Protection and persistence policy.
     * @return Owned mapping or a validation or native error.
     */
    static Result<MappedFile, std::error_code>
    MapImpl(File file, std::optional<Region> region, std::size_t maxBytes, Access access) noexcept;

    /**
     * @brief Unmap the nonempty region, if any.
     */
    void Reset() noexcept;

    /**
     * @brief Owner retained for synchronization and closed after unmapping.
     */
    File file_;

    /**
     * @brief Native aligned base address, raw prefix size and exposed byte count.
     */
    void* address_ = nullptr;

    /**
     * @brief Byte offset from the aligned native view to the requested region.
     */
    std::size_t displacement_ = 0;

    /**
     * @brief Number of bytes exposed to callers starting at the requested offset.
     */
    std::size_t size_ = 0;

    /**
     * @brief Protection and persistence policy of the active mapping.
     */
    Access access_ = Access::READ_ONLY;
};

}  // namespace XOS::Common

#endif  // COMMON_FILES_MAPPED_FILE_H
