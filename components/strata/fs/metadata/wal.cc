/**
 * @file wal.cc
 * @brief Recover only a contiguous prefix of complete, content-verified WAL transactions.
 */

#include "wal.h"

#include "store.h"
#include "../container.h"

#include <algorithm>

namespace XOS::Strata::Detail::Metadata {
namespace {

/**
 * @brief Distinguish a final transaction frame from ordinary zero-padded redo frames.
 */
constexpr char kMagic[] = "STRWAL01";

}

/**
 * @brief Accumulate the CRC of an adjacent content run without copying the input.
 * @param offset Logical payload start.
 * @param bytes Borrowed bytes written by the current transaction.
 * @param size Number of bytes.
 */
void WalPayload::Append(Number offset, const unsigned char* bytes, unsigned size) noexcept {
    if (length_ < 0 || !size) {
        return;
    }
    if (!length_) {
        start_ = offset;
    }
    if (offset != start_ + length_ || size > limit_ - length_) {
        length_ = -1;
        return;
    }
    checksum_ = Checksum(checksum_, bytes, size);
    length_ += size;
}

/**
 * @brief Bind the root generation, first frame and content proof to the metadata CRC.
 * @param output Final padding area of the last frame.
 * @param generation Stable root sequence before this group.
 * @param begin First logical metadata offset in this transaction.
 * @param checksum Cumulative metadata CRC up to and including this frame.
 */
void WalPayload::Encode(
    unsigned char* output,
    std::uint64_t  generation,
    Number         begin,
    std::uint32_t  checksum) const noexcept {
    std::memcpy(output, kMagic, 8);
    Put(output + 8, generation, 8);
    Put(output + 16, begin, 8);
    Put(output + 24, start_, 8);
    Put(output + 32, length_, 8);
    Put(output + 40, checksum_, 4);
    Put(output + 44, Checksum(checksum, output, 44), 4);
}

/**
 * @brief Inspect the unpublished tail without mutating the tree until validation succeeds.
 * @param size Physical file size while the host descriptor is exclusively locked.
 * @return Storage status. Actual I/O errors propagate instead of silently losing transactions.
 */
int Store::RecoverWal(Number size) {
    if (root_.sequence_ == UINT64_MAX || unsafe_) {
        return SQLITE_MISUSE;
    }

    /*
     * A checkpoint leaves an empty log. Its next reserved hole may lie beyond
     * several live immutable runs. Use exactly the same placement as the writer.
     */
    auto&      container = *reinterpret_cast<Container*>(file_);
    const bool empty     = root_.start_ == root_.end_;
    const auto start     = empty ? root_.LogStart() : root_.start_;
    const auto begin     = empty ? start : root_.end_;

    /*
     * Bound the scan by actual metadata bytes in the striped file. An incomplete
     * frame at EOF is a torn tail. A failed read within these bounds is an I/O
     * error and must leave the generation intact for a later recovery attempt.
     */
    constexpr Number kUnit     = kStripe / 2;
    const auto       bytes     = size - kHeader;
    const auto       available = container.layout_.count_
                                     ? container.layout_.Available(bytes)
                                     : bytes / kStripe * kUnit + std::min(bytes % kStripe, kUnit);
    const auto       end       = std::min({start + kLogLimit, kIndexCapacity, available});
    const auto       initial   = root_.checksum_;
    auto             checksum  = initial;
    Number           offset = begin, transaction = begin, remaining = WalPayload::limit_;
    container.index_ = std::max(root_.Limit(), end);

    /*
     * Look only at the bounded suffix of a WAL-enabled generation. A missing
     * transaction footer cannot be skipped because the next marker must name
     * exactly the first frame following the last accepted transaction.
     */
    while (root_.wal_ && offset < end) {
        if (inspection_ && !inspection_->Step()) {
            return SQLITE_INTERRUPT;
        }
        const auto previous = offset;
        int        status   = ReadFrame(offset, end, checksum);
        if (status == SQLITE_CORRUPT) {
            break;
        }
        if (status != SQLITE_OK) {
            return status;
        }
        const auto aligned = offset - previous;
        if (aligned - used_ < WalPayload::footer_) {
            continue;
        }
        const auto* marker = block_.data() + aligned - WalPayload::footer_;
        if (std::memcmp(marker, kMagic, 8)) {
            continue;
        }
        if (Get(marker + 8, 8) != root_.sequence_ ||
            Get(marker + 16, 8) != static_cast<std::uint64_t>(transaction) ||
            Get(marker + 44, 4) != Checksum(checksum, marker, 44)) {
            break;
        }

        /*
         * The host may have persisted the marker before a content stripe.
         * Verify the exact stored bytes before replaying any of its pointers.
         */
        const auto position = Get(marker + 24, 8);
        const auto length   = Get(marker + 32, 8);
        const auto expected = Get(marker + 40, 4);
        if (length > static_cast<std::uint64_t>(remaining) || position > kCapacity - length ||
            (length && container.Position(false, position + length - 1) >= size)) {
            break;
        }
        std::uint32_t actual = 0;
        for (std::uint64_t done = 0; done < length;) {
            if (inspection_ && !inspection_->Step()) {
                return SQLITE_INTERRUPT;
            }
            const auto count =
                static_cast<unsigned>(std::min<std::uint64_t>(block_.size(), length - done));
            status = container.Transfer(false, false, block_.data(), count, position + done);
            if (status != SQLITE_OK) {
                return status;
            }
            actual = Checksum(actual, block_.data(), count);
            done += count;
        }
        if (actual != expected) {
            break;
        }
        if (inspection_) {
            ++inspection_->transactions_;
        }
        remaining -= static_cast<Number>(length);
        transaction     = offset;
        root_.start_    = start;
        root_.end_      = offset;
        root_.checksum_ = checksum;
    }

    /*
     * Reuse the strict replay path. An offline scan defers publication until
     * all consistency checks pass. Normal opens rotate even on an empty or invalid tail so
     * stale markers cannot become valid again after later payload allocations.
     */
    container.index_ = root_.Limit();
    if (transaction != begin) {
        const int status = Replay(begin, initial);
        if (status != SQLITE_OK) {
            return status;
        }
    }
    if (inspection_) {
        return SQLITE_OK;
    }
    /*
     * Keep the preceding root's permission to append checked frames. Branch
     * settings are loaded only after recovery. Dropping the permission here
     * forces the first branch change after every reopen to rotate again.
     * Rotate still publishes a new generation, invalidating all stale markers.
     * Each writer must independently opt in and satisfy the normal WAL bounds.
     */
    next_ = root_;
    ++next_.sequence_;
    return Rotate(root_.wal_);
}

}
