/**
 * @file pending.cc
 * @brief Read the current workspace directly from pending writes and EOF changes.
 */

#include "engine.h"

#include "history.h"
#include "io.h"
#include "pages.h"

#include <algorithm>
#include <cstring>
#include <fcntl.h>

namespace XOS::Strata::Detail {

/**
 * @brief Read a clipped range without changing the retry source of a pending write.
 * @param file Locked writer holding the whole file.
 * @param output Borrowed destination.
 * @param count Number of requested bytes.
 * @param offset Nonnegative starting position.
 * @return Zero on success or minus one with a sticky error.
 */
int Engine::ReadImage(
    const WriteRun& file,
    unsigned char*  output,
    std::size_t     count,
    Number          offset) {
#ifndef STRATA_NO_COMPRESSION
    if (file.packed_) {
        const auto size = static_cast<std::size_t>(file.size_);
        if (count != size) {
            page_.resize(size);
        }
        auto*      bytes = count == size ? output : page_.data();
        const auto error = codec_.Decode(file.image_, {bytes, size}, options_);
        if (error) {
            return db_.Fail(error);
        }
        if (output != bytes) {
            std::memcpy(output, bytes + offset, count);
        }
        return 0;
    }
#endif
    file.CopyOut(output, count, offset);
    return 0;
}

/**
 * @brief Collapse consecutive shrinks without carrying discarded bytes across an extension.
 * @param fd File descriptor, or zero for a path-based operation.
 * @param path Validated path to the current file.
 * @param size Requested end of file.
 * @param immediate True for descriptors that require synchronous completion.
 */
void Engine::StageResize(int fd, const std::string& path, Number size, bool immediate) {
    if (db_.error_) {
        return;
    }
    auto& group = buffered_;
    if (group.error_ || size < 0 || size > options_.max_file_size_) {
        db_.Fail(group.error_ ? group.error_ : size < 0 ? EINVAL : EFBIG);
        return;
    }

    /*
     * A complete clear supersedes every unpublished byte on this path. Keep
     * the original deadline and descriptor so Close still observes the cut.
     */
    group.Evict();
    auto* active = group.Find(path);
    if (!immediate && !size && active && group.files_.size() == 1 && !active->shrinking_ &&
        !active->Split() && options_.writeback_bytes_ >= static_cast<Number>(sizeof(size))) {
        active->image_.clear();
        active->packed_ = false;
        active->ClearDirty();
        active->ClearEdits();
        active->linear_    = -1;
        active->shrinking_ = true;
        active->size_      = 0;
        active->bytes_ = active->growth_ = 0;
        group.images_ = group.growth_ = 0;
        group.bytes_                  = sizeof(size);
        return;
    }
    if (!immediate && active && active->shrinking_ && active->fd_ == fd && size <= active->size_) {
        active->size_ = size;
        return;
    }

    /*
     * Extending, changing files or crossing a write boundary must first make the
     * previous EOF permanent. Otherwise a later extension could uncover old data.
     */
    if (group.pending_) {
        Drain();
        if (db_.error_) {
            return;
        }
    }
    if (immediate || batch_ || options_.log_wal_ ||
        options_.writeback_bytes_ < static_cast<Number>(sizeof(size)) || !path.starts_with('/')) {
        Resize(*this, path, size, !immediate);
        return;
    }
    auto info = Get(*this, path);
    if (db_.error_) {
        return;
    }
    if (IsDirectory(info) || !info.key_.empty() || size > info.size_) {
        Resize(*this, path, size);
        return;
    }
    if (size == info.size_ || (options_.writeback_interval_ms_ && StartWorker() < 0)) {
        return;
    }
    group.Evict();
    auto& run = group.files_.front();
    run.path_ = path;
    run.Capture(info);
    run.size_      = size;
    run.shrinking_ = true;
    group.bytes_   = sizeof(size);
    run.ResetWriter(fd);
    group.pending_ = true;
    if (options_.writeback_interval_ms_) {
        group.deadline_ = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(options_.writeback_interval_ms_);
        group.Notify();
    }
}

/**
 * @brief Overlay pending data on the committed view without forcing a transaction.
 * @param fd Open description which may differ from the writer.
 * @param buffer Borrowed destination.
 * @param count Maximum number of bytes to return.
 * @param offset Absolute offset for positioned reads.
 * @param positioned Keep the descriptor cursor unchanged.
 * @return Number of bytes read, or minus one on failure.
 */
Number
Engine::ReadCurrent(int fd, void* buffer, std::size_t count, Number offset, bool positioned) {
    if (!buffered_.pending_) {
        return Transfer(*this, fd, buffer, nullptr, count, offset, false, positioned);
    }
    auto* handle = Lookup(*this, fd);
    if (!handle || (handle->flags_ & 3) == O_WRONLY) {
        return db_.Fail(EBADF);
    }
    auto* pending = buffered_.Find(handle->path_, &handle->slot_);
    if (!pending) {
        return Transfer(*this, fd, buffer, nullptr, count, offset, false, positioned);
    }
    auto& run = *pending;
    if (count && !buffer) {
        return db_.Fail(EFAULT);
    }
    if (!positioned) {
        offset = handle->offset_;
    }
    if (offset < 0 || count > static_cast<std::size_t>(kMax - offset)) {
        return db_.Fail(EINVAL);
    }
    count = std::min<std::size_t>(count, std::max<Number>(0, run.size_ - offset));
    if (!count) {
        return 0;
    }
    auto* output = static_cast<unsigned char*>(buffer);
    if (run.shrinking_) {
        return Transfer(*this, fd, output, nullptr, count, offset, false, positioned);
    }
    if (!run.image_.empty()) {
        if (ReadImage(run, output, count, offset)) {
            return -1;
        }
    } else if (run.linear_ >= 0 && offset >= run.linear_) {
        std::memcpy(output, run.Scratch().inputs_.data() + (offset - run.linear_), count);
    } else {
        /*
         * Satisfy read-after-write probes directly when the newest fragment
         * supplies the whole result, including repeated small random writes.
         */
        if (const auto* recent = run.Recent(options_.page_size_, offset, count)) {
            std::memcpy(output, recent, count);
            if (!positioned) {
                handle->offset_ += count;
            }
            return static_cast<Number>(count);
        }
        const auto source = run.Locate(options_.page_size_, offset, count);
        if (source > 0) {
            std::memcpy(output, run.Scratch().inputs_.data() + (source - 1), count);
            if (!positioned) {
                handle->offset_ += count;
            }
            return static_cast<Number>(count);
        }
        auto loaded = Transfer(*this, fd, output, nullptr, count, offset, false, true);
        if (loaded < 0 || db_.error_) {
            return -1;
        }
        if (static_cast<std::size_t>(loaded) < count) {
            std::memset(output + loaded, 0, count - loaded);
        }
        if (source < 0) {
            Overlay(run, output, count, offset);
        }
    }
    if (!positioned) {
        handle->offset_ += count;
    }
    return static_cast<Number>(count);
}

/**
 * @brief Merge sorted and recently appended fragments in last-write order.
 * @param run Per-file edits protected by the volume lock.
 * @param output Read result initialized with the base bytes and zero extension.
 * @param count Number of visible bytes in the result.
 * @param offset First byte in the file.
 */
void Engine::Overlay(WriteRun& run, unsigned char* output, std::size_t count, Number offset) {
    if (!count) {
        return;
    }
    if (run.linear_ < 0 && !run.HasEdits()) {
        return;
    }
    auto& state = run.Scratch();
    if (run.linear_ >= 0) {
        const auto left  = std::max(offset, run.linear_);
        const auto right = std::min(offset + static_cast<Number>(count), run.size_);
        if (left < right) {
            std::memcpy(
                output + (left - offset),
                state.inputs_.data() + (left - run.linear_),
                right - left);
        }
        return;
    }

    /*
     * The sorted prefix supports binary search. Keep a short recent suffix in
     * arrival order so alternating reads and writes need no per-write sort.
     */
    const auto end  = offset + static_cast<Number>(count);
    const auto span = options_.page_size_;
    if (state.edits_.size() - state.sorted_ > std::max<std::size_t>(64, state.sorted_ / 8)) {
        std::sort(state.edits_.begin(), state.edits_.end());
        state.sorted_ = state.edits_.size();
    }
    auto split = state.edits_.begin() + state.sorted_;
    auto first = std::lower_bound(state.edits_.begin(), split, EditRecord{offset / span, 0, 0, 0});
    auto last  = std::lower_bound(first, split, EditRecord{(end - 1) / span + 1, 0, 0, 0});
    auto overlay = [&](auto begin, auto stop) {
        for (auto it = begin; it != stop; ++it) {
            const auto base  = it->page_ * span + it->start_;
            const auto left  = std::max(offset, base);
            const auto right = std::min(end, base + it->count_);
            if (left < right) {
                std::memcpy(
                    output + (left - offset),
                    state.inputs_.data() + it->source_ + (left - base),
                    right - left);
            }
        }
    };
    overlay(first, last);
    overlay(split, state.edits_.end());
}

}
