/**
 * @file storage.h
 * @brief Maps logical torrent offsets onto the destination filesystem.
 */

#ifndef XOS_TORRENT_STORAGE_H
#define XOS_TORRENT_STORAGE_H

#include "metainfo.h"

#include <fstream>
#include <mutex>
#include <span>

namespace XOS::Torrent::Detail {

/**
 * @brief Serializes file access for one immutable torrent layout.
 */
class Storage {
public:

    /**
     * @brief Attaches to the destination without writing to disk.
     * @param meta Layout borrowed for the storage lifetime.
     * @param root User-selected destination directory.
     */
    Storage(const Metainfo& meta, const std::filesystem::path& root);

    /**
     * @brief Releases the exclusive payload path after closing open files.
     */
    ~Storage();

    /**
     * @brief Reads a logical block from existing files.
     * @param offset Absolute logical offset.
     * @param bytes Destination, including synthesized padding.
     * @return True when all data exists.
     */
    [[nodiscard]] bool Read(std::int64_t offset, std::span<char> bytes);

    /**
     * @brief Writes verified bytes to their mapped files.
     * @param offset Absolute logical offset.
     * @param bytes Verified data.
     * @return Number of non-padding bytes written.
     */
    std::int64_t Write(std::int64_t offset, std::span<const char> bytes);

    /**
     * @brief Sets final file lengths and releases pending output.
     * @return Absolute file path or top-level payload directory once finalization succeeds.
     */
    [[nodiscard]] std::filesystem::path Finish();

    /**
     * @brief Calculates the number of non-padding bytes in a verified piece.
     * @param offset Absolute logical offset.
     * @param size Logical byte count.
     * @return Non-padding bytes.
     */
    [[nodiscard]] std::int64_t PayloadBytes(std::int64_t offset, std::size_t size) const;

private:

    /**
     * @brief Finds the file that contains an absolute stream offset.
     * @param offset Offset within the torrent.
     * @return Index of the enclosing file.
     */
    [[nodiscard]] std::size_t Locate(std::int64_t offset) const;

    /**
     * @brief Reuses an open stream for neighboring operations.
     * @param index Mapped file index.
     * @param write Whether write access is required.
     * @return True if the file could be opened.
     */
    [[nodiscard]] bool Open(std::size_t index, bool write);

    /**
     * @brief Checks path components within the destination for escapes and special files.
     * @param file Validated file relative to the root.
     * @return Path suitable for regular-file I/O.
     */
    [[nodiscard]] std::filesystem::path CheckPath(const File& file) const;

    /**
     * @brief Layout owned by the parent swarm.
     */
    const Metainfo& meta_;
    /**
     * @brief Root selected by the caller.
     */
    const std::filesystem::path root_;
    /**
     * @brief Serializes seek and I/O on the reused stream.
     */
    std::mutex mutex_;
    /**
     * @brief Stream for the file accessed most recently.
     */
    std::fstream stream_;
    /**
     * @brief Index of the file currently opened, or the sentinel.
     */
    std::size_t open_index_ = static_cast<std::size_t>(-1);
    /**
     * @brief Most recent absent file, so checks of successive pieces avoid reopening it.
     */
    std::size_t missing_index_ = static_cast<std::size_t>(-1);
    /**
     * @brief Whether the open stream can write.
     */
    bool writable_ = false;
    /**
     * @brief Next byte in the current stream direction, or minus one after open or failure.
     */
    std::int64_t stream_offset_ = -1;
    /**
     * @brief Whether the last operation wrote to the stream.
     */
    bool writing_ = false;
    /**
     * @brief Canonical path key held by this transfer until I/O has stopped.
     */
    const std::u8string target_;
};

}

#endif
