/**
 * @file journal.cc
 * @brief Sequential metadata blocks with two independently checksummed publication sectors.
 */

#include "store.h"

#include "../container.h"

#include <algorithm>

namespace XOS::Strata::Detail::Metadata {

namespace {

/**
 * @brief Each root copy fits a single 512-byte unit including all B+ tree references.
 */
constexpr unsigned kHeaderBytes = 8;
constexpr unsigned kDescriptor  = 512;
constexpr char     kMagic[]     = "STRATAM3";
constexpr char     kPacked[]    = "STRATAM4";
constexpr unsigned kHalf        = kSector / 2;
static_assert(kDescriptor + 8 * Layout::limit_ <= kHalf);
static_assert(32 + 16 * kRuns <= 480);

/**
 * @brief Place two independently verifiable records at opposite ends of a publication sector.
 * @param bytes One writable sector.
 * @param root Committed log interval or the initial generation-zero marker.
 */
void EncodeRoot(unsigned char* bytes, const Root& root) noexcept {
    std::memset(bytes, 0, kSector);
    const auto& layout = root.layout_;
    std::memcpy(bytes, layout.count_ ? kPacked : kMagic, 8);
    Put(bytes + 8, root.sequence_, 8);
    Put(bytes + 16, root.end_, 8);
    Put(bytes + 480, root.start_, 8);
    Put(bytes + 488, root.wal_, 1);
    Put(bytes + 24, root.checksum_, 4);
    Put(bytes + 28, root.count_, 4);
    for (unsigned i = 0; i < root.count_; ++i) {
        auto*       fields = bytes + 32 + i * 16;
        const auto& run    = root.runs_[i];
        Put(fields, run.first_, 4);
        Put(fields + 4, run.leaves_, 4);
        Put(fields + 8, run.pages_, 4);
        Put(fields + 12, run.checksum_, 4);
    }
    /*
     * Each half of an M4 sector is self-contained. A damaged mapping
     * invalidates its own descriptor even if the sequence still looks valid.
     */
    std::uint32_t checksum = 0;
    if (layout.count_) {
        Put(bytes + 489, layout.count_, 1);
        Put(bytes + 490, layout.zstd_, 1);
        layout.Encode(bytes + kDescriptor);
        std::memcpy(bytes + kHalf, bytes + kDescriptor, kHalf - kDescriptor);
        checksum = Checksum(0, bytes + kDescriptor, kHalf - kDescriptor);
    }
    Put(bytes + kDescriptor - 4, Checksum(checksum, bytes, kDescriptor - 4), 4);
    std::memcpy(bytes + kSector - kDescriptor, bytes, kDescriptor);
}

/**
 * @brief Choose the newest verified sector copy, including a torn prefix or suffix write.
 * @param bytes One full publication sector.
 * @param slot Expected generation parity, odd generations occupy slot zero.
 * @param result Receives the newest valid descriptor in this sector.
 * @param repair Receives the offset of one stale or invalid copy, or minus one.
 * @return False when neither copy survives or valid copies contradict the format.
 */
bool DecodeRoot(const unsigned char* bytes, unsigned slot, Root& result, int& repair) noexcept {
    bool found = false;
    repair     = -1;
    for (const auto* copy : {bytes, bytes + kSector - kDescriptor}) {
        const bool  packed = !std::memcmp(copy, kPacked, 8);
        const auto* map    = bytes + (copy == bytes ? kDescriptor : kHalf);
        const auto  seed   = packed ? Checksum(0, map, kHalf - kDescriptor) : 0;
        if ((!packed && std::memcmp(copy, kMagic, 8)) ||
            Get(copy + kDescriptor - 4, 4) != Checksum(seed, copy, kDescriptor - 4)) {
            continue;
        }
        if (found && packed != static_cast<bool>(result.layout_.count_)) {
            return false;
        }
        const auto sequence = Get(copy + 8, 8);
        const auto start    = Get(copy + 480, 8);
        const auto end      = Get(copy + 16, 8);
        const auto checksum = static_cast<unsigned>(Get(copy + 24, 4));
        const auto count    = static_cast<unsigned>(Get(copy + 28, 4));
        if ((sequence & 1) == slot || start < kSector || start > end || end > kIndexCapacity ||
            end - start > kLogLimit || (start - kPageBase) % kPageSize || end % kSector ||
            count > kRuns || copy[488] > 1 || (end == start && checksum) ||
            (!sequence && (end != kSector || count))) {
            return false;
        }

        /*
         * A torn overwrite may leave two different generations in the same sector.
         * Only the immediate predecessor in this slot can legitimately survive.
         */
        if (found && sequence == result.sequence_) {
            repair = -1;
            return !std::memcmp(bytes, copy, kDescriptor) &&
                   (!packed || !std::memcmp(bytes + kDescriptor, map, kHalf - kDescriptor));
        }
        if (found &&
            std::max(sequence, result.sequence_) - std::min(sequence, result.sequence_) != 2) {
            return false;
        }
        if (!found || sequence > result.sequence_) {
            if (packed) {
                if (copy[490] > 1 || !result.layout_.Decode(map, copy[489])) {
                    return false;
                }
                result.layout_.zstd_ = copy[490] != 0;
            }
            repair = copy == bytes ? static_cast<int>(packed ? kHalf : kSector - kDescriptor) : 0;
            result.sequence_ = sequence;
            result.wal_      = copy[488] != 0;
            result.start_    = static_cast<Number>(start);
            result.end_      = static_cast<Number>(end);
            result.checksum_ = checksum;
            result.count_    = count;
            for (unsigned i = 0; i < count; ++i) {
                const auto* fields = copy + 32 + i * 16;
                auto&       run    = result.runs_[i];
                run.first_         = static_cast<unsigned>(Get(fields, 4));
                run.leaves_        = static_cast<unsigned>(Get(fields + 4, 4));
                run.pages_         = static_cast<unsigned>(Get(fields + 8, 4));
                run.checksum_      = static_cast<unsigned>(Get(fields + 12, 4));
                if (!run.leaves_ || run.leaves_ > run.pages_ || run.End() > kIndexCapacity ||
                    (start < end && run.End() > result.start_ &&
                     kPageBase + Number(run.first_) * kPageSize < result.end_)) {
                    return false;
                }
                for (unsigned j = 0; j < i; ++j) {
                    const auto& other = result.runs_[j];
                    if (run.first_ < other.first_ + other.pages_ &&
                        other.first_ < run.first_ + run.pages_) {
                        return false;
                    }
                }
            }
        }
        found = true;
    }
    return found;
}

/**
 * @brief Round a nonempty bounded block to a fresh sector boundary.
 * @param bytes Block length in bytes.
 * @return Physical block length including zero padding.
 */
unsigned Aligned(unsigned bytes) noexcept {
    return (bytes + kSector - 1) & ~(kSector - 1);
}

/**
 * @brief Restore verified records in write order, validating lengths before allocation.
 * @param tree New in-memory index not yet visible to readers.
 * @param data Block body starting after its header.
 * @param size Number of meaningful bytes in the body.
 * @return Storage status.
 */
int Decode(Tree& tree, const unsigned char* data, unsigned size) {
    while (size) {
        if (size < 4) {
            return SQLITE_CORRUPT;
        }
        const auto key   = static_cast<unsigned>(Get(data, 2));
        const auto tag   = static_cast<unsigned>(Get(data + 2, 2));
        const auto value = tag == kDeleted ? 0U : tag;
        if (!key || key + value > STRATA_RECORD_MAX - 12 || key + value > size - 4) {
            return SQLITE_CORRUPT;
        }
        const auto* bytes  = reinterpret_cast<const char*>(data + 4);
        int         status = tree.Set({bytes, key}, {bytes + key, value}, tag == kDeleted, true);
        if (status != SQLITE_OK) {
            return status;
        }
        data += 4 + key + value;
        size -= 4 + key + value;
    }
    return SQLITE_OK;
}

}

/**
 * @brief Read a complete frame without decoding or allocating any records.
 * @param offset Logical start, advanced only after the full CRC matches.
 * @param end Exclusive bound of the reserved log interval.
 * @param checksum Cumulative checksum up to the previous frame.
 * @return Storage status. The caller distinguishes a torn WAL tail from a bad durable frame.
 */
int Store::ReadFrame(Number& offset, Number end, std::uint32_t& checksum) {
    auto& container = *reinterpret_cast<Container*>(file_);
    auto* bytes     = block_.data();
    if (end - offset < kSector) {
        return SQLITE_CORRUPT;
    }
    auto status = container.Transfer(true, false, bytes, kSector, offset);
    if (status != SQLITE_OK) {
        return status;
    }
    const auto length = static_cast<unsigned>(Get(bytes + 4, 4));
    if (length < kHeaderBytes || length > block_.size() || Aligned(length) > end - offset) {
        return SQLITE_CORRUPT;
    }
    if (Aligned(length) > kSector) {
        status = container.Transfer(
            true, false, bytes + kSector, Aligned(length) - kSector, offset + kSector);
        if (status != SQLITE_OK) {
            return status;
        }
    }
    const auto verified = Checksum(checksum, bytes + 4, length - 4);
    if (verified != Get(bytes, 4)) {
        return SQLITE_CORRUPT;
    }
    used_ = length;
    offset += Aligned(length);
    checksum = verified;
    return SQLITE_OK;
}

/**
 * @brief Apply only a verified interval. Fail closed on damage inside it.
 * @param offset First logical frame to decode.
 * @param checksum CRC immediately before the first frame.
 * @return Storage status.
 */
int Store::Replay(Number offset, std::uint32_t checksum) {
    while (offset < root_.end_) {
        if (inspection_ && !inspection_->Step()) {
            return SQLITE_INTERRUPT;
        }
        int status = ReadFrame(offset, root_.end_, checksum);
        if (status != SQLITE_OK) {
            return status;
        }
        status = Decode(tree_, block_.data() + kHeaderBytes, used_ - kHeaderBytes);
        if (status != SQLITE_OK) {
            return status;
        }
    }
    return checksum == root_.checksum_ ? SQLITE_OK : SQLITE_CORRUPT;
}

/**
 * @brief Require both publication sectors, including the initial marker.
 * @param slots Two decoded roots in physical order.
 * @param repairs Receives the damaged copy offset in each sector, or minus one.
 * @return Storage status.
 */
int Store::ReadRoots(Root (&slots)[2], int (&repairs)[2]) {
    auto* host  = reinterpret_cast<Container*>(file_)->host_;
    auto* bytes = block_.data();
    for (unsigned slot = 0; slot < 2; ++slot) {
        int status = host->pMethods->xRead(host, bytes, kSector, slot * kSector);
        if (status != SQLITE_OK) {
            return status;
        }
        if (!slot && !std::memcmp(bytes, "STRATA02", 8)) {
            return inspection_ ? SQLITE_FORMAT : SQLITE_NOTADB;
        }
        if (!DecodeRoot(bytes, slot, slots[slot], repairs[slot])) {
            return SQLITE_CORRUPT;
        }
    }
    return SQLITE_OK;
}

/**
 * @brief Select the newest complete root. Never hide corruption in its referenced log.
 * @param size Physical host length under the exclusive lock.
 * @return Storage status.
 */
int Store::Recover(Number size) {
    auto& container = *reinterpret_cast<Container*>(file_);
    if (size < 2 * kSector) {
        return SQLITE_NOTADB;
    }

    /*
     * Losing a complete sector cannot be distinguished from losing the last
     * acknowledged commit. Require both slots, including the initial marker.
     */
    Root slots[2];
    int  repairs[2];
    if (const auto error = ReadRoots(slots, repairs)) {
        return error;
    }
    const bool first  = slots[0].sequence_ > slots[1].sequence_;
    root_             = slots[first ? 0 : 1];
    container.layout_ = root_.layout_;
    const auto last   = container.Position(true, root_.Limit() - 1);
    if (root_.sequence_ - slots[first ? 1 : 0].sequence_ != 1 ||
        static_cast<bool>(slots[0].layout_.count_) != static_cast<bool>(slots[1].layout_.count_) ||
        slots[0].layout_.zstd_ != slots[1].layout_.zstd_ || last < 0 || last >= size) {
        return SQLITE_CORRUPT;
    }
#ifndef STRATA_HAS_ZSTD
    if (root_.layout_.zstd_) {
        return SQLITE_FORMAT;
    }
#endif
    container.index_ = root_.Limit();
    active_          = root_;
    for (unsigned i = 0; i < root_.count_; ++i) {
        int status = pages_.Verify(
            root_.runs_[i], inspection_ && inspection_->full_ ? inspection_ : nullptr);
        if (status != SQLITE_OK) {
            return status;
        }
    }

    /*
     * Read only the selected interval. Extra host bytes may belong to an
     * interrupted append or a checkpoint that never reached publication.
     */
    const auto replay = Replay(root_.start_, 0);
    if (replay != SQLITE_OK) {
        return replay;
    }

    const auto damaged = (repairs[0] >= 0) + (repairs[1] >= 0);
    if (inspection_) {
        inspection_->damaged_ += damaged;
        if (!inspection_->Step()) {
            return SQLITE_INTERRUPT;
        }
        /*
         * All inspection opens are non-mutating. The user can still cancel
         * before metadata, payload and ownership checks have all passed.
         */
        return root_.wal_ ? RecoverWal(size) : SQLITE_OK;
    }
    if (const auto error = Stabilize(slots, repairs)) {
        return error;
    }
    return root_.wal_ || wal_limit_ ? RecoverWal(size) : SQLITE_OK;
}

/**
 * @brief Order root publication before repairing a lost descriptor in either slot.
 * @param slots Verified sector contents.
 * @param repairs Damaged copy offsets, or minus one for a healthy sector.
 * @return Storage status.
 */
int Store::Stabilize(const Root (&slots)[2], const int (&repairs)[2]) {
    auto& container = *reinterpret_cast<Container*>(file_);
    auto* bytes     = block_.data();

    /*
     * A process killed after writing the root may have left it in the host
     * cache. Stabilize it before another transaction reuses displaced extents.
     */
    if (!unsafe_) {
        const auto status = file_->pMethods->xSync(file_, SQLITE_SYNC_FULL);
        if (status != SQLITE_OK) {
            return status;
        }
    }

    /*
     * Restore a lost copy only after verifying the authoritative log. Write
     * just the bad record so a second interruption cannot damage its sibling.
     * Finish the repair before any later transaction can rotate this slot.
     */
    bool repaired = false;
    for (unsigned slot = 0; slot < 2; ++slot) {
        if (repairs[slot] >= 0) {
            EncodeRoot(bytes, slots[slot]);
            const auto offset = slot * kSector + repairs[slot];
            const auto count  = slots[slot].layout_.count_ ? kHalf : kDescriptor;
            const auto status = container.WriteHost(bytes + repairs[slot], count, offset);
            if (status != SQLITE_OK) {
                return status;
            }
            repaired = true;
        }
    }
    if (repaired && !unsafe_) {
        const auto status = file_->pMethods->xSync(file_, SQLITE_SYNC_FULL);
        if (status != SQLITE_OK) {
            return status;
        }
    }
    return SQLITE_OK;
}

/**
 * @brief Commit only after an offline scan succeeds under uninterrupted exclusive ownership.
 * @return Storage status. Replaying a verified WAL never drops an acknowledged generation.
 */
int Store::CommitRecovery() {
    if (!inspection_ || !inspection_->repair_ || !writer_ || publication_error_ != SQLITE_OK) {
        return SQLITE_MISUSE;
    }
    if (inspection_->damaged_ != inspection_->repaired_) {
        /*
         * Re-read the original descriptors. In-memory WAL replay has already
         * advanced the logical end, which must never leak into a replica repair.
         */
        Root slots[2];
        int  repairs[2];
        if (const auto error = ReadRoots(slots, repairs)) {
            return error;
        }
        const auto count = static_cast<unsigned>((repairs[0] >= 0) + (repairs[1] >= 0));
        if (std::max(slots[0].sequence_, slots[1].sequence_) != root_.sequence_ ||
            inspection_->damaged_ - inspection_->repaired_ != count) {
            return SQLITE_CORRUPT;
        }
        if (const auto error = Stabilize(slots, repairs)) {
            return error;
        }
        inspection_->repaired_ += count;
    }
    if (!root_.wal_) {
        return SQLITE_OK;
    }
    next_ = root_;
    ++next_.sequence_;
    return Rotate();
}

/**
 * @brief Append a sector-aligned block and advance the tentative end only on success.
 * @param marker Commit this transaction in the padding of its last frame.
 * @return Storage status.
 */
int Store::FlushBlock(bool marker) {
    auto&      container = *reinterpret_cast<Container*>(file_);
    auto*      bytes     = block_.data();
    const auto length    = Aligned(used_);
    if (next_.end_ > kIndexCapacity - length || next_.end_ - next_.start_ > kLogLimit - length) {
        return SQLITE_FULL;
    }
    Put(bytes + 4, used_, 4);
    next_.checksum_ = Checksum(next_.checksum_, bytes + 4, used_ - 4);
    Put(bytes, next_.checksum_, 4);
    std::memset(bytes + used_, 0, length - used_);
    if (marker) {
        const auto start = root_.start_ == root_.end_ ? next_.start_ : root_.end_;
        payload_.Encode(
            bytes + length - WalPayload::footer_, root_.sequence_, start, next_.checksum_);
    }
    int status = container.Transfer(true, true, bytes, length, next_.end_);
    if (status == SQLITE_OK) {
        next_.end_ += length;
        used_ = kHeaderBytes;
    }
    return status;
}

/**
 * @brief Pack immutable records, distinguishing deletion from a zero-length value.
 * @param entry Current key and value or deletion to encode.
 * @return Storage status.
 */
int Store::Encode(const Entry& entry) {
    const unsigned size = 4 + entry.key_ + entry.value_;
    if (size > block_.size() - used_) {
        int status = FlushBlock();
        if (status != SQLITE_OK) {
            return status;
        }
    }
    auto* bytes = block_.data() + used_;
    Put(bytes, entry.key_, 2);
    Put(bytes + 2, entry.removed_ ? kDeleted : entry.value_, 2);
    std::memcpy(bytes + 4, entry.Key().data(), size - 4);
    used_ += size;
    return SQLITE_OK;
}

/**
 * @brief Append a transaction or checkpoint and decide whether to seal the group.
 * @param defer Allow a WAL commit if all content and metadata fit the recovery limits.
 * @param pressure Permit a private checkpoint only for a bounded group of buffered files.
 * @return First storage error. The owner disconnects on ambiguous publication.
 */
int Store::Publish(bool defer, bool pressure) {
    if (root_.sequence_ == UINT64_MAX) {
        return SQLITE_FULL;
    }

    /*
     * Bound replay by both encoded bytes and actual arena usage. Compute the
     * exact rounded length before the first write, including record boundaries.
     */
    Number   projected = active_.end_ - active_.start_;
    unsigned packed    = kHeaderBytes;
    for (auto* item = tree_.head_; item; item = item->previous_) {
        if (!item->current_) {
            continue;
        }
        if (item->Size() > static_cast<Number>(block_.size() - packed)) {
            projected += Aligned(packed);
            packed = kHeaderBytes;
        }
        packed += static_cast<unsigned>(item->Size());
    }
    if (packed != kHeaderBytes) {
        projected += Aligned(packed);
    }

    /*
     * The footer fits in the unused padding of most final frames. A short
     * no-op frame keeps full records compatible with the strict M3 decoder.
     */
    const auto limit   = spill_limit_ ? spill_limit_ : wal_limit_;
    bool       journal = defer && limit && root_.wal_ && !staged_ && !checkpoint_ &&
                         payload_.length_ >= 0 && payload_.length_ <= limit - pending_bytes_;
    const bool extra   = journal && Aligned(packed) - packed < WalPayload::footer_;
    if (extra) {
        projected += kSector;
    }
    /*
     * Recovery can only see extents published in the last durable root.
     * A transaction growing the mapping must publish its own ordered root.
     */
    if (journal && root_.layout_.count_) {
        const auto start = root_.start_ == root_.end_ ? root_.LogStart() : root_.start_;
        journal          = start + projected <= Layout::Boundary(root_.layout_.count_);
    }
    int status = SQLITE_OK;
    if (checkpoint_ || projected >= threshold_ || tree_.used_ >= (20U << 20)) {
        status = Stage(checkpoint_);
        if (status != SQLITE_OK) {
            return status;
        }
    }
    next_           = active_;
    next_.sequence_ = root_.sequence_ + 1;
    used_           = kHeaderBytes;
    if (tree_.head_) {
        /*
         * After a spill the previous journal is still needed for rollback.
         * Never write a new delta at its beginning until the root has rotated.
         */
        if (staged_) {
            status = Stage(false);
            if (status != SQLITE_OK) {
                return status;
            }
            next_           = active_;
            next_.sequence_ = root_.sequence_ + 1;
        } else {
            if (next_.start_ == next_.end_) {
                next_.start_ = next_.end_ = next_.LogStart(protected_end_);
            }
            for (auto* item = tree_.head_; item; item = item->previous_) {
                if (item->current_) {
                    status = Encode(*item);
                    if (status != SQLITE_OK) {
                        return status;
                    }
                }
            }
            if (extra) {
                status = FlushBlock();
                if (status != SQLITE_OK) {
                    return status;
                }
            }
            status = FlushBlock(journal);
            if (status != SQLITE_OK) {
                return status;
            }
            if (journal) {
                /*
                 * Extend only the logical end. The last durable root's generation,
                 * log prefix and immutable tables stay pinned through the group.
                 */
                root_.start_    = next_.start_;
                root_.end_      = next_.end_;
                root_.checksum_ = next_.checksum_;
                ++pending_;
                pending_bytes_ += payload_.length_;
                return SQLITE_OK;
            }
        }
    }

    /*
     * Keep full checkpoints private. When WAL replay is unavailable, also
     * avoid arming a new generation just to drain a batch whose payload is
     * already as large as the redo region. Keep the resulting
     * descriptor private and protect the old trees and all earlier WAL frames.
     * Subsequent batches see the private tree, while a crash can only recover
     * the old root and its checked WAL prefix. Never advance the on-disk
     * sequence or authorize replay of a delta based on an unpublished tree.
     */
    if (pressure && defer && spill_limit_ && !checkpoint_ && root_.sequence_ &&
        (staged_ || protected_end_ || payload_.length_ >= kLogLimit) && payload_.length_ > 0 &&
        payload_.length_ <= spill_limit_ - pending_bytes_) {
        if (!protected_end_) {
            protected_end_ = root_.Limit();
        }
        next_.sequence_ = root_.sequence_;
        next_.wal_      = false;
        next_.layout_   = reinterpret_cast<Container*>(file_)->layout_;
        root_           = next_;
        ++pending_;
        pending_bytes_ += payload_.length_;
        return SQLITE_OK;
    }

    /*
     * Arm replay in a durable root before accepting the first spill marker.
     * Clean opens of ordinary LOG volumes do not need an extra recovery pass.
     */
    return Rotate(defer && spill_limit_ > 0);
}

/**
 * @brief Publish an already appended WAL prefix without serializing it a second time.
 * @return Zero when clean or synchronized, otherwise the storage error.
 */
int Store::Seal() {
    if (publication_error_ != SQLITE_OK) {
        return publication_error_;
    }
    if (!pending_) {
        return SQLITE_OK;
    }
    if (writer_ || publishing_) {
        return SQLITE_MISUSE;
    }
    next_ = root_;
    ++next_.sequence_;
    return Rotate();
}

/**
 * @brief Order all new content and metadata before the alternate root becomes visible.
 * @param spill Arm the next generation to accept pressure spill markers.
 * @return First failure from the native writer or either barrier.
 */
int Store::Rotate(bool spill) {
    auto& container = *reinterpret_cast<Container*>(file_);
    next_.wal_      = wal_limit_ != 0 || spill || branch_wal_;
    /*
     * At an exact extent boundary an armed WAL would have no space for
     * even its first sector. Publish its mapping with the arming root.
     */
    if (next_.wal_ && container.layout_.count_ && container.layout_.count_ < Layout::limit_ &&
        next_.end_ == Layout::Boundary(container.layout_.count_)) {
        container.layout_.Grow(next_.end_ + kSector, container.content_end_);
    }
    next_.layout_ = container.layout_;
    int status    = SQLITE_OK;
    if (!root_.sequence_) {
        /*
         * Seed both copies of the inactive slot before the first publication.
         * A lost second commit must never look like a brand-new volume.
         */
        EncodeRoot(block_.data(), root_);
        status = container.WriteHost(block_.data(), kSector, kSector);
        if (status != SQLITE_OK) {
            return status;
        }
    }
    /*
     * A joint stream stages the sector in the outer LOG transaction. Its
     * first physical barrier covers payload, mapping, length and sector
     * before the outer root is written. The second publishes all four.
     * Native and older streams still write directly to a visible root slot.
     */
    if (!unsafe_ && !container.joint_root_) {
        /*
         * The standalone LOG host may order payload before the alternate root without
         * draining the device twice. Never pass this hint to the SQLite VFS or a child
         * stream. The full publication sync below remains mandatory, even after an error
         * on a previous attempt (which poisons the connection).
         */
        int barrier = SQLITE_SYNC_FULL;
#if defined(__APPLE__) && defined(STRATA_NO_SQLITE)
        if (!container.shared_host_) {
            barrier = SQLITE_SYNC_NORMAL;
        }
#endif
        status = file_->pMethods->xSync(file_, barrier);
        if (status != SQLITE_OK) {
            /*
             * A later successful sync cannot prove that failed dirty pages were
             * written. Even a full-disk error here is not a retryable append.
             */
            publication_error_ = status == SQLITE_FULL ? SQLITE_IOERR_FSYNC : status;
            return publication_error_;
        }
    }

    /*
     * The alternate sector is either a private record or follows a durable
     * payload barrier. Recovery validates each descriptor independently.
     */
    auto* bytes = block_.data();
    EncodeRoot(bytes, next_);
    const auto slot = (next_.sequence_ - 1) & 1;
    if (container.window_.address_ && !container.window_.Release()) {
        return SQLITE_IOERR_MMAP;
    }
    publishing_ = true;
    status      = container.WriteHost(bytes, kSector, slot * kSector);
    if (status == SQLITE_OK && container.joint_root_ && container.trim_on_commit_ >= 0) {
        /*
         * Only the virtual stream may shorten here. Its truncate publishes
         * the staged root, logical length and freed extents together under
         * the catalog lock before allowing a different stream to reuse them.
         */
        const auto prior = container.index_;
        container.index_ = next_.Limit();
        status           = container.Trim(container.trim_on_commit_);
        container.index_ = prior;
    }
    if (status == SQLITE_OK && !unsafe_) {
        status = file_->pMethods->xSync(file_, SQLITE_SYNC_FULL);
    }
    if (status == SQLITE_OK) {
        root_            = next_;
        active_          = root_;
        publishing_      = false;
        pending_         = 0;
        pending_bytes_   = 0;
        protected_end_   = 0;
        container.index_ = root_.Limit();
    } else {
        publication_error_ = status;
    }
    return status;
}

}
