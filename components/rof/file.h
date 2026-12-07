/**
 * @file file.h
 * @brief Open read-only handle for an archive entry or a local file.
 */

#ifndef NXR_ROF_FILE_H
#define NXR_ROF_FILE_H

#include "file-info.h"
#include "result.h"
#include "common/files/file.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace XOS::Rof {
namespace Detail {
struct Entry;
}

/**
 * @brief Move-only readable file obtained from an Archive or FileSystem.
 * @details Positioned reads may run concurrently with each other using distinct output buffers.
 *          An open handle retains its backing storage independently of the mount table.
 */
class File final {
public:

    /**
     * @brief Transfer the opened file and its backing storage.
     * @param other Handle to consume.
     */
    File(File&& other) noexcept = default;

    /**
     * @brief Borrow the metadata captured when this handle was opened.
     * @return Metadata valid while this handle remains alive and unmoved.
     */
    [[nodiscard]] const FileInfo& GetInfo() const noexcept;

    /**
     * @brief Read up to the given buffer length starting at a byte offset.
     * @param offset First logical byte, with offsets at or beyond EOF returning zero.
     * @param output Borrowed writable buffer. A failed read may have filled a prefix.
     * @return Bytes copied or an I/O or format error.
     * @throws std::bad_alloc If block decode storage cannot be allocated.
     */
    [[nodiscard]] Result<std::size_t> ReadAt(std::uint64_t offset, std::span<std::uint8_t> output)
        const;

    /**
     * @brief Read and own the contents up to the length captured when this handle was opened.
     * @param maxBytes Largest permitted logical file length in bytes.
     * @return Owned data or an I/O, format or size error.
     * @throws std::bad_alloc If output or scratch storage cannot be allocated.
     */
    [[nodiscard]] Result<std::vector<std::uint8_t>> ReadAll(std::size_t maxBytes) const;

    /**
     * @brief Borrow stored archive bytes without copying.
     * @return Span valid while this handle owns the archive, or empty optional for other files.
     */
    [[nodiscard]] std::optional<std::span<const std::uint8_t>> BorrowBytes() const noexcept;

private:

    friend class Archive;
    friend class FileSystem;

    /**
     * @brief Retain an entry together with its owning archive mapping and index.
     * @param entry Aliasing owner of the entry.
     * @param info Public metadata snapshot with an owned basename.
     */
    File(std::shared_ptr<const Detail::Entry> entry, FileInfo info) noexcept;

    /**
     * @brief Adopt a read-only local file with metadata from the same opened handle.
     * @param file Open native file.
     * @param info File metadata captured from the handle.
     */
    File(XOS::Common::File file, FileInfo info) noexcept;

    /**
     * @brief Backing handle and open-time file information.
     */
    std::variant<XOS::Common::File, std::shared_ptr<const Detail::Entry>> source_;
    FileInfo                                                              info_;
};

}  // namespace XOS::Rof

#endif  // NXR_ROF_FILE_H
