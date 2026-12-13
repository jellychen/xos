/**
 * @file pp-allocation.h
 * @brief Tracks one pool allocation and its optional debug guard regions.
 */

#ifndef TSCC_PP_ALLOCATION_H
#define TSCC_PP_ALLOCATION_H

#include "pp-strings.h"

#include <cstddef>
#include <cstring>

namespace XOS::TSCC::PP {

#ifndef NDEBUG

/**
 * @brief Enables per-allocation guard regions and debug pool tracking.
 */
#define GUARD_BLOCKS
#endif

/**
 * @brief Tracks one pool allocation and its optional debug guard regions.
 */
class TAllocation {
public:

    /**
     * @brief Initializes an allocation record and fills optional debug guards and payload bytes.
     *
     * @param size Requested payload byte count, excluding debug tracking and guard regions.
     * @param mem Non-null start of an allocation block including its tracking prefix.
     * @param prev Previous allocation record in this page, or null for the first record.
     */
    TAllocation(size_t size, unsigned char* mem, TAllocation* prev = nullptr)
        : size_(size), mem_(mem), prev_alloc_(prev) {
#ifdef GUARD_BLOCKS
        memset(PreGuard(), guard_block_begin_val_, guard_block_size_);
        memset(Data(), user_data_fill_, size);
        memset(PostGuard(), guard_block_end_val_, guard_block_size_);
#endif
    }

    /**
     * @brief Checks the guard bytes surrounding this tracked pool allocation.
     */
    void Check() const {
        CheckGuardBlock(PreGuard(), guard_block_begin_val_, Text::kBefore);
        CheckGuardBlock(PostGuard(), guard_block_end_val_, Text::kAfter);
    }

    /**
     * @brief Checks this allocation and all preceding allocations in its page.
     */
    void CheckAllocList() const;

    /**
     * @brief Returns the bytes required for payload, allocation tracking and guard regions.
     *
     * @param size Requested payload byte count, excluding debug tracking and guard regions.
     * @return Required byte count including both guard regions and any tracking header.
     */
    inline static size_t AllocationSize(size_t size) {
        return size + 2 * guard_block_size_ + HeaderSize();
    }

    /**
     * @brief Returns the user-data address within an allocation block.
     *
     * @param m Non-null start of an allocation block including its tracking prefix.
     * @return Borrowed payload address within the supplied allocation block.
     */
    inline static unsigned char* OffsetAllocation(unsigned char* m) {
        return m + guard_block_size_ + HeaderSize();
    }

private:

    /**
     * @brief Verifies one allocation guard region in debug builds.
     *
     * @param blockMem Non-null start of the guard bytes being checked.
     * @param val Expected byte pattern for every byte of the checked guard region.
     * @param locText Borrowed diagnostic label identifying the guard before or after the payload.
     */
    void CheckGuardBlock(unsigned char* blockMem, unsigned char val, const char* locText) const;

    /**
     * @brief Returns the start address of the leading allocation guard region.
     *
     * @return Borrowed address of the leading guard region within the tracked block.
     */
    unsigned char* PreGuard() const {
        return mem_ + HeaderSize();
    }

    /**
     * @brief Returns the start address of the tracked user payload.
     *
     * @return Borrowed payload address within the tracked block.
     */
    unsigned char* Data() const {
        return PreGuard() + guard_block_size_;
    }

    /**
     * @brief Returns the start address of the trailing allocation guard region.
     *
     * @return Borrowed address of the trailing guard region within the tracked block.
     */
    unsigned char* PostGuard() const {
        return Data() + size_;
    }

    /**
     * @brief User payload size in bytes, excluding tracking headers and guard regions.
     */
    size_t size_;

    /**
     * @brief Backing block containing tracking data, guards and payload; owned by the pool.
     */
    unsigned char* mem_;

    /**
     * @brief Previous tracked allocation in the same pool page, or null for the first allocation.
     */
    TAllocation* prev_alloc_;

    /**
     * @brief Byte pattern expected in the leading debug guard region.
     */
    static inline constexpr unsigned char guard_block_begin_val_ = 0xfb;

    /**
     * @brief Byte pattern expected in the trailing debug guard region.
     */
    static inline constexpr unsigned char guard_block_end_val_ = 0xfe;

    /**
     * @brief Debug byte pattern written to newly tracked payload storage.
     */
    static inline constexpr unsigned char user_data_fill_ = 0xcd;

#ifdef GUARD_BLOCKS

    /**
     * @brief Guard-region size in bytes: 16 in debug tracking builds and zero otherwise.
     */
    static inline constexpr size_t guard_block_size_ = 16;
#else

    /**
     * @brief Guard-region size in bytes: 16 in debug tracking builds and zero otherwise.
     */
    static inline constexpr size_t guard_block_size_ = 0;
#endif

#ifdef GUARD_BLOCKS

    /**
     * @brief Returns the size of the debug allocation header, or zero without guard tracking.
     *
     * @return Tracking-header size in debug builds, otherwise zero.
     */
    inline static size_t HeaderSize() {
        return sizeof(TAllocation);
    }
#else

    /**
     * @brief Returns the size of the debug allocation header, or zero without guard tracking.
     *
     * @return Tracking-header size in debug builds, otherwise zero.
     */
    inline static size_t HeaderSize() {
        return 0;
    }
#endif
};

}  // namespace XOS::TSCC::PP

#endif
