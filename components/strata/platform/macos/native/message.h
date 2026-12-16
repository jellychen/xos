/**
 * @file message.h
 * @brief Local FSKit protocol exchanged only by the bundled host and its extension.
 */

#ifndef STRATA_PLATFORM_MACOS_NATIVE_MESSAGE_H
#define STRATA_PLATFORM_MACOS_NATIVE_MESSAGE_H

#include <cstdint>

namespace XOS::Strata::Platform::Native {

/**
 * @brief Operations accepted over a dedicated local connection.
 */
enum class Operation : std::uint32_t {
    /**
     * @brief Check the root and start the session.
     */
    ROOT,
    /**
     * @brief Resolve one direct child.
     */
    LOOKUP,
    /**
     * @brief Describe an item or its open descriptor.
     */
    STAT,
    /**
     * @brief Create an exclusive file or directory.
     */
    CREATE,
    /**
     * @brief Set size or mode.
     */
    CHANGE,
    /**
     * @brief Keep a file open across transfers.
     */
    OPEN,
    /**
     * @brief Release a file after the last open mode is dropped.
     */
    CLOSE,
    /**
     * @brief Forget an inactive item.
     */
    RECLAIM,
    /**
     * @brief Fetch a bounded byte range.
     */
    READ,
    /**
     * @brief Write a bounded byte range.
     */
    WRITE,
    /**
     * @brief Remove a named entry.
     */
    REMOVE,
    /**
     * @brief Atomically move or replace an entry.
     */
    RENAME,
    /**
     * @brief Return one page of directory entries.
     */
    LIST,
    /**
     * @brief Query capacity and free space.
     */
    SPACE,
    /**
     * @brief Synchronize all active workspaces.
     */
    SYNC
};

/**
 * @brief Same-machine, fixed-width header with a bounded optional byte payload.
 * @details Names are individual components. No host path or pointer crosses the wire.
 */
struct Message {
    /**
     * @brief Reject mismatched bundles before dispatch.
     */
    static constexpr std::uint32_t signature_ = 0x53544601;
    /**
     * @brief Maximum bytes following one header.
     */
    static constexpr std::uint32_t limit_ = 1024 * 1024;
    /**
     * @brief Apple reserves item two for the root.
     */
    static constexpr std::uint64_t root_ = 2;

    /**
     * @brief Protocol revision and operation echoed in replies.
     */
    std::uint32_t magic_ = signature_;
    Operation     op_    = Operation::ROOT;

    /**
     * @brief Following byte count and positive POSIX error in replies.
     */
    std::uint32_t length_ = 0;
    std::int32_t  error_  = 0;

    /**
     * @brief Item, source parent, destination parent and replacement identity.
     */
    std::uint64_t item_ = root_, parent_ = 0, other_ = 0, expected_ = 0;

    /**
     * @brief Byte or directory offset, file length and modification time in microseconds.
     */
    std::int64_t offset_ = 0, size_ = -1, time_ = 0;

    /**
     * @brief POSIX mode or minus one if omitted, and operation-specific options.
     */
    std::int32_t  mode_  = -1;
    std::uint32_t flags_ = 0;
};

static_assert(sizeof(Message) == 80);

}

#endif
