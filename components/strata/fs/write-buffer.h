/**
 * @file write-buffer.h
 * @brief Bounded file groups and their shared publication deadline.
 */

#ifndef STRATA_FS_WRITE_BUFFER_H
#define STRATA_FS_WRITE_BUFFER_H

#include "name-change.h"
#include "write-run.h"
#include "work-group.h"
#include "../platform/worker.h"

#include <array>
#include <atomic>
#include <chrono>
#include <functional>
#include <semaphore>

namespace XOS::Strata::Detail {

/**
 * @brief Retain accepted writes until a deadline, observation or explicit flush.
 */
struct WriteBuffer {
    /**
     * @brief Block lock-free metadata hits until all edits have been published.
     */
    std::atomic<bool> pending_{false};

    /**
     * @brief One reusable slot doubles as scratch for an explicit single-file Edit.
     */
    std::vector<WriteRun> files_{1};

    /**
     * @brief Direct-mapped writer hints. A miss in a large group uses the descriptor and path.
     */
    std::array<std::size_t, 64> writers_{};

    /**
     * @brief One-based heads of path chains for groups larger than the writer hint table.
     * @details Slot numbers survive vector growth. No path string is copied or borrowed.
     */
    std::vector<std::uint32_t> paths_;

    /**
     * @brief Reusable one-based sibling hints for a single publication, at most 32 KiB.
     */
    std::vector<std::uint32_t> parents_;

    /**
     * @brief Find the last visible child of each parent in this atomic prefix.
     * @param files Slots being published together, excluding all deferred work.
     */
    void MarkParents(std::span<WriteRun> files);

    /**
     * @brief Look up a bucket while the power-of-two index is active.
     * @param path Canonical live path.
     * @return Mutable one-based head, or zero for an empty bucket.
     */
    std::uint32_t& Bucket(const std::string& path) noexcept {
        return paths_[std::hash<std::string>{}(path) & (paths_.size() - 1)];
    }

    /**
     * @brief Index the last writer, growing on demand only for wide groups.
     */
    void IndexLast();

    /**
     * @brief Count earlier images retained across prospective publication boundaries.
     */
    std::size_t predecessors_ = 0;

    /**
     * @brief Keep a full overwrite independent of the preceding slice.
     * @param file Writable image in a previous slice.
     * @return New final slot. The input reference is no longer valid.
     */
    WriteRun& Advance(WriteRun& file);

    /**
     * @brief Discard redundant images before closing one writer out of order.
     * @param only Latest slot selected by the closing descriptor.
     * @return Its new address in the coalesced group.
     */
    WriteRun* Coalesce(WriteRun* only);

    /**
     * @brief Remove a published slot, moving the last writer into the gap.
     * @param file Borrowed slot in a group of at least two pending files.
     */
    void Remove(WriteRun& file) noexcept;

    /**
     * @brief Select the oldest prefix closed under interleaved writes.
     * @param target Preferred slot count, zero to include all slots.
     * @return Number of slots to publish in a single transaction.
     */
    [[nodiscard]] std::size_t Prefix(std::size_t target) const noexcept;

    /**
     * @brief Resolve the last slot for a private writer, including after a partial close.
     * @param fd Writer descriptor to match.
     * @return Borrowed slot or null until the next group mutation.
     */
    WriteRun* Writer(int fd) noexcept {
        auto& slot = writers_[static_cast<unsigned>(fd) % writers_.size()];
        if (slot < files_.size() && files_[slot].Owns(fd)) {
            return &files_[slot];
        }
        if (!paths_.empty()) {
            return nullptr;
        }
        for (std::size_t i = 0; i < files_.size(); ++i) {
            if (files_[i].Owns(fd)) {
                slot = i;
                return &files_[i];
            }
        }
        return nullptr;
    }

    /**
     * @brief Total charged bytes, pending logical growth and pinned cache bytes for the group.
     */
    Number bytes_ = 0, growth_ = 0, images_ = 0;

    /**
     * @brief Reclaim redundant overwrite charges before spilling an interleaved group.
     * @param span Logical page size in bytes.
     */
    void ReclaimOverwrites(Number span);

    /**
     * @brief The prefix has reached the container in a private, still reversible transaction.
     */
    bool prepared_ = false;

    /**
     * @brief Release a clean split image before reusing its writeback space or changing versions.
     * @details A pending image is the retry source and must never be evicted.
     */
    void Evict() noexcept {
        auto& file = files_.front();
        if (!pending_.load(std::memory_order_relaxed) && file.Split()) {
            Bytes{}.swap(file.image_);
            Bytes{}.swap(file.Scratch().inputs_);
            images_ = 0;
        }
    }

    /**
     * @brief Find pending data by canonical name, including reads through another descriptor.
     * @param path Canonical live path.
     * @param hint Optional descriptor-local index, always checked against the canonical path.
     * @return Borrowed slot until the next group mutation, or null for a committed path.
     */
    WriteRun* Find(const std::string& path, std::size_t* hint = nullptr) noexcept {
        if (pending_.load(std::memory_order_relaxed)) {
            if (hint && *hint < files_.size() && !files_[*hint].successor_ &&
                files_[*hint].path_ == path) {
                return &files_[*hint];
            }
            if (!paths_.empty()) {
                /*
                 * A hash collision never authorizes a different path. The
                 * descriptor hint is refreshed only after an exact match.
                 */
                for (auto id = Bucket(path); id; id = files_[id - 1].next_path_) {
                    if (!files_[id - 1].successor_ && files_[id - 1].path_ == path) {
                        if (hint) {
                            *hint = id - 1;
                        }
                        return &files_[id - 1];
                    }
                }
                return nullptr;
            }
            for (auto& file : files_) {
                if (!file.successor_ && file.path_ == path) {
                    if (hint) {
                        *hint = static_cast<std::size_t>(&file - files_.data());
                    }
                    return &file;
                }
            }
        }
        return nullptr;
    }

    /**
     * @brief Number of namespace edits in the open pager group and the first edit deadline.
     */
    Number                                metadata_ = 0;
    std::chrono::steady_clock::time_point metadata_deadline_{};

    /**
     * @brief Unapplied, prevalidated name mutations and their net file-count reservation.
     * @details The pager and command prefix share a single deadline and operation limit.
     */
    std::vector<NameChange> names_;
    ChangedNames            changed_;
    Number                  added_ = 0;

    /**
     * @brief First WAL append deadline, valid while a group awaits durable publication.
     */
    std::chrono::steady_clock::time_point wal_deadline_{};

    /**
     * @brief Request one early, bounded pass for durable work discovered during open.
     */
    bool resume_gc_ = false;

    /**
     * @brief The volume lock protects the timer, shutdown request and deferred failure.
     */
    Platform::Worker                      worker_;
    WorkSignal                            local_;
    WorkSignal*                           signal_ = &local_;
    std::atomic<bool>                     started_{false};
    std::chrono::steady_clock::time_point deadline_{};
    bool                                  stopping_ = false;
    int                                   error_    = 0;

    /**
     * @brief Coalesce notifications without losing a wake between inspection and sleep.
     */
    void Notify() noexcept {
        signal_->Notify();
    }
};

}

#endif
