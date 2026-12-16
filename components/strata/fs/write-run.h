/**
 * @file write-run.h
 * @brief Keep the retryable edits of one file separate from the shared commit boundary.
 */

#ifndef STRATA_FS_WRITE_RUN_H
#define STRATA_FS_WRITE_RUN_H

#include "version.h"
#include "write-scratch.h"

#include <algorithm>
#include <chrono>
#include <span>
#include <vector>

namespace XOS::Strata::Detail {

/**
 * @brief Mutable file state owned by the volume mutex until its transaction succeeds.
 */
struct WriteRun {
    /**
     * @brief Writer descriptor, zero for a path-only cut or minus one for idle edit scratch.
     */
    int fd_ = -1;

    /**
     * @brief A second writer needs no allocation. Rare extra writers share one list.
     */
    int second_ = -1;

    /**
     * @brief Next one-based slot in the buffered path index. Zero ends a collision chain.
     */
    std::uint32_t next_path_ = 0;

    /**
     * @brief Number of later slots already present at this file's most recent write.
     * @details A relative distance survives removal of earlier committed prefixes.
     */
    std::uint32_t followers_ = 0;

    /**
     * @brief Bind a fresh run, discarding all previous descriptor identities.
     * @param fd Initial writer, zero for a path-only cut or minus one for idle scratch.
     */
    void ResetWriter(int fd) noexcept {
        fd_     = fd;
        second_ = -1;
        if (!scratch_.empty()) {
            scratch_.front().others_.clear();
        }
    }

    /**
     * @brief Check participation before allowing a fast write or a close-time drain.
     * @param fd Private descriptor.
     * @return True only for a validated writer in this run.
     */
    [[nodiscard]] bool Owns(int fd) const noexcept {
        if (fd < 3) {
            return false;
        }
        if (fd_ == fd || second_ == fd) {
            return true;
        }
        if (scratch_.empty()) {
            return false;
        }
        const auto& others = scratch_.front().others_;
        return std::find(others.begin(), others.end(), fd) != others.end();
    }

    /**
     * @brief Register a validated, previously unseen writer after its first successful write.
     * @param fd Descriptor referring to the same canonical file.
     */
    void Join(int fd) {
        if (second_ < 0) {
            second_ = fd;
        } else {
            Scratch().others_.push_back(fd);
        }
    }

    /**
     * @brief Canonical name, base revision, visible EOF, persistent identity and mode.
     * @details Only ordinary unencrypted writes use buffered publication. Times and
     * prior-head links are assigned by Publish when the revision becomes visible.
     */
    std::string path_;
    Number      version_ = 0, size_ = 0, identity_ = 0;
    int         mode_ = 0;

    /**
     * @brief A descending EOF uses Resize instead of publishing a data image.
     */
    bool shrinking_ = false;

    /**
     * @brief A whole independent compressed replacement held until commit succeeds.
     */
    bool packed_ = false;

    /**
     * @brief This slot must publish its ancestors in the current transaction.
     */
    bool touch_parent_ = true;

    /**
     * @brief Saved fingerprint prefix for an already counted private revision, or zero.
     */
    std::uint32_t baseline_tag_ = 0;

    /**
     * @brief Distance to a later complete image. Only the last slot is writable.
     * @details An earlier image is needed solely for a recoverable writeback prefix.
     * Removing a committed prefix leaves every surviving distance unchanged.
     */
    std::uint32_t successor_ = 0;

    /**
     * @brief Deadline assigned when this slot was accepted, never on an in-place update.
     */
    std::chrono::steady_clock::time_point deadline_{};

    /**
     * @brief Fingerprint of an exact complete base, or zero when unknown.
     */
    Number base_hash_ = 0;

    /**
     * @brief Capture the fields needed by an ordinary edit or pending truncation.
     * @param head Validated current revision.
     */
    void Capture(const Version& head) noexcept {
        packed_       = false;
        base_hash_    = 0;
        baseline_tag_ = 0;
        successor_    = 0;
        version_      = head.version_;
        size_         = head.size_;
        identity_     = head.identity_;
        mode_         = head.mode_;
    }

    /**
     * @brief Restore the input to Publish for a buffered ordinary file.
     * @return Revision with a cleared rename or rollback source.
     */
    [[nodiscard]] Version Head() const {
        return {version_, size_, mode_, 0, 0, identity_};
    }

    /**
     * @brief Writeback charge, positive logical growth and unindexed stream start.
     */
    Number bytes_ = 0, growth_ = 0, linear_ = -1;

    /**
     * @brief Cached image and coverage for the first logical page.
     */
    Bytes     image_;
    DirtyPage first_{};

    /**
     * @brief Zero or one element. Moving a slot transfers the storage without copying buffers.
     */
    std::vector<WriteScratch> scratch_;

    /**
     * @brief Materialize auxiliary state only for writers that need it.
     * @return Borrowed until the slot is removed or moved.
     */
    WriteScratch& Scratch() {
        return scratch_.empty() ? scratch_.emplace_back() : scratch_.front();
    }

    /**
     * @brief Query the sparse run without allocating a descriptor for a dense image.
     * @return True if there are explicit fragments to replay.
     */
    [[nodiscard]] bool HasEdits() const noexcept {
        return !scratch_.empty() && !scratch_.front().edits_.empty();
    }

    /**
     * @brief Access the dirty pages and preserve page zero when extending the map.
     * @param minimum Required number of addressable pages, zero for observation only.
     * @return Borrowed map until growth or reset. A clean single page has a zero end.
     */
    std::span<DirtyPage> Dirty(std::size_t minimum = 0) {
        if (minimum <= 1 && (scratch_.empty() || scratch_.front().dirty_.empty())) {
            return {&first_, 1};
        }
        auto& pages = Scratch().dirty_;
        if (pages.size() < minimum) {
            const bool promote = pages.empty();
            pages.resize(minimum);
            if (promote) {
                pages.front() = first_;
            }
        }
        return pages;
    }

    /**
     * @brief Discard dense coverage after publication or a superseding clear.
     */
    void ClearDirty() noexcept {
        first_ = {};
        if (!scratch_.empty()) {
            scratch_.front().dirty_.clear();
        }
    }

    /**
     * @brief Reset sparse records after materialization, retaining storage for reuse.
     * @param keepInput Keep an append stream or split image when its bytes are still needed.
     */
    void ClearEdits(bool keepInput = false) noexcept {
        if (!scratch_.empty()) {
            auto& state = scratch_.front();
            state.edits_.clear();
            state.sorted_ = state.indexed_ = 0;
            if (!keepInput) {
                state.inputs_.clear();
            }
        }
    }

    /**
     * @brief Smallest independently indexed random write, in bytes.
     */
    static constexpr Number cell_bytes_ = 4096;

    /**
     * @brief Find bytes covered entirely by the newest unsorted fragment.
     * @param span Logical page size in bytes.
     * @param offset Nonnegative logical position.
     * @param count Nonzero byte length within the checked file bounds.
     * @return Borrowed bytes until the next mutation, null for a miss or a sorted tail.
     */
    [[nodiscard]] unsigned char* Recent(Number span, Number offset, std::size_t count) noexcept {
        if (scratch_.empty() || scratch_.front().sorted_ >= scratch_.front().edits_.size()) {
            return nullptr;
        }
        const auto& edit  = scratch_.front().edits_.back();
        const auto  delta = offset - (edit.page_ * span + edit.start_);
        if (delta < 0 || delta > edit.count_ ||
            count > static_cast<std::size_t>(edit.count_ - delta)) {
            return nullptr;
        }
        return scratch_.front().inputs_.data() + edit.source_ + delta;
    }

    /**
     * @brief Resolve a read within one aligned cell without replaying the entire run.
     * @param span Logical page size.
     * @param offset Absolute read position within the file.
     * @param count Nonempty, EOF-clipped byte count.
     * @return Input offset plus one for a hit, zero for a base read, negative for ordered replay.
     */
    Number Locate(Number span, Number offset, std::size_t count);

    /**
     * @brief A dense prefix and a page-aligned continuation share one logical image.
     * @return True when both the content and writeback allocations are resident.
     */
    [[nodiscard]] bool Split() const noexcept {
        return !image_.empty() && !scratch_.empty() && !scratch_.front().inputs_.empty();
    }

    /**
     * @brief Read a clipped byte range across the page-aligned image boundary.
     * @param output Writable bytes for the entire range.
     * @param count Length in bytes.
     * @param offset Logical start already checked against the visible EOF.
     */
    void CopyOut(unsigned char* output, std::size_t count, std::size_t offset) const noexcept;

    /**
     * @brief Replace existing bytes without growing either half of the image.
     * @param input Source borrowed for the call.
     * @param count Length in bytes.
     * @param offset Logical start already checked against the visible EOF.
     */
    void CopyIn(const unsigned char* input, std::size_t count, std::size_t offset) noexcept;

    /**
     * @brief Expand a contiguous append only when the merge or an overlapping edit needs records.
     * @param span Logical page width in bytes.
     */
    void IndexStream(Number span);
};

}

#endif
