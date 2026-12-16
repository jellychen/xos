/**
 * @file workspace-file.cc
 * @brief Translate independent workspace LOG requests into shared container extents.
 */

#include "workspace-file.h"

#include "container.h"
#include "profile.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>

#ifndef STRATA_NO_METADATA
namespace XOS::Strata::Detail {

namespace {

/**
 * @brief Recover the first-member workspace stream from a host callback.
 * @param file Borrowed callback header.
 * @return Stream belonging to exactly one engine.
 */
WorkspaceFile& Stream(sqlite3_file* file) noexcept {
    return *reinterpret_cast<WorkspaceFile*>(file);
}

/**
 * @brief Keep allocation failures distinct from an invalid storage generation.
 * @param error Nonnegative directory errno.
 * @return Corresponding native storage status.
 */
int Result(int error) noexcept {
    switch (error) {
    case 0:      return SQLITE_OK;
    case ENOMEM: return SQLITE_NOMEM;
    case ENOSPC: return SQLITE_FULL;
    case EFBIG:  return SQLITE_TOOBIG;
    default:     return SQLITE_IOERR;
    }
}

/**
 * @brief Ownership transfers to the child only after a successful attach.
 * @param file Borrowed callback header.
 * @return Successful release.
 */
int Close(sqlite3_file* file) {
    auto& stream = Stream(file);
    if (stream.attached_) {
        stream.Detach();
        delete &stream;
    }
    return SQLITE_OK;
}

/**
 * @brief Striped LOG callbacks. Native locking and memory mapping belong to the parent.
 */
constexpr sqlite3_io_methods kMethods{
    .iVersion = 1,
    .xClose   = Close,
    .xRead =
        [](sqlite3_file* file, void* bytes, int length, sqlite3_int64 offset) {
            return Stream(file).Transfer(false, bytes, length, offset);
        },
    .xWrite =
        [](sqlite3_file* file, const void* bytes, int length, sqlite3_int64 offset) {
            return Stream(file).Transfer(true, const_cast<void*>(bytes), length, offset);
        },
    .xTruncate = [](sqlite3_file* file,
                    sqlite3_int64 length) { return Stream(file).Truncate(length); },
    .xSync     = [](sqlite3_file* file, int) { return Stream(file).Sync(); },
    .xFileSize =
        [](sqlite3_file* file, sqlite3_int64* length) {
            *length = Stream(file).size_;
            return SQLITE_OK;
        },
};

}

/**
 * @brief Bind a freshly constructed host adapter.
 * @param catalog Owner of the physical lock.
 * @param id Stable workspace identifier.
 * @param size Exact recovered length.
 */
WorkspaceFile::WorkspaceFile(WorkspaceCatalog& catalog, Number id, Number size) noexcept
    : base_{&kMethods}, catalog_(&catalog), id_(id), size_(size) {
}

/**
 * @brief Pair the new on-disk format with the transactional VFS implementation.
 * @param file Borrowed virtual stream.
 * @return True if the root write stays private through the parent's first barrier.
 */
bool WorkspaceFile::Joint(sqlite3_file* file) noexcept {
    return file && file->pMethods == &kMethods && Stream(file).catalog_->joint_;
}

/**
 * @brief Store root sectors as opaque records alongside the exact length and extent map.
 * @param writing True on a new root or a repair.
 * @param data Source or destination.
 * @param count Transfer length.
 * @param offset Virtual root sector offset.
 * @return Host status.
 */
int WorkspaceFile::Root(bool writing, unsigned char* data, int count, Number offset) {
    constexpr Number sector = Metadata::kSector;
    const Data       key(Table::WORKSPACE_ROOT, id_, offset / sector);
    auto&            db = catalog_->db_;
    if (writing && count == sector) {
        db.Put(key, View(reinterpret_cast<const char*>(data), sector));
    } else {
        Row row;
        if (!db.Need(key, row, sector)) {
            return Result(db.error_);
        }
        if (!writing) {
            std::memcpy(data, row.Value().data() + offset % sector, count);
            return SQLITE_OK;
        }
        std::array<char, sector> copy;
        std::memcpy(copy.data(), row.Value().data(), sector);
        std::memcpy(copy.data() + offset % sector, data, count);
        db.Put(key, View(copy.data(), sector));
    }
    catalog_->dirty_ = true;
    target_          = catalog_->generation_ + 1;
    return Result(db.error_);
}

#ifdef STRATA_NO_SQLITE
/**
 * @brief Serve positional reads without touching the active catalog transaction.
 * @param bytes Borrowed destination.
 * @param count Requested bytes.
 * @param offset Validated child offset.
 * @return Host status or SQLITE_NOTFOUND for an unavailable mapping.
 */
int WorkspaceFile::ReadView(void* bytes, int count, Number offset) {
    auto&            owner = *catalog_;
    std::shared_lock guard(owner.view_mutex_);
    auto*            view = owner.view_.load(std::memory_order_acquire);
    if (!view || offset + count > size_ || (owner.joint_ && offset < 2 * Metadata::kSector)) {
        return SQLITE_NOTFOUND;
    }

    /*
     * Only a fully mapped request may bypass the directory mutex. Release
     * the shared gate before seeking missing extents under the normal lock.
     */
    auto*          data    = static_cast<unsigned char*>(bytes);
    constexpr auto kExtent = WorkspaceCatalog::extent_;
    while (count > 0) {
        const auto  index  = offset / kExtent;
        const auto  within = offset % kExtent;
        const auto& entry  = cache_[index % cache_.size()];
        if (entry[0] != index + 1) {
            return SQLITE_NOTFOUND;
        }
        const auto position = (entry[1] - 1) * kExtent + within;
        const auto length   = static_cast<int>(std::min<Number>(count, kExtent - within));
        if (position + length > owner.tail_) {
            return SQLITE_NOTFOUND;
        }
        if (const auto status = view->Transfer(false, false, data, length, position)) {
            return status;
        }
        offset += length;
        data += length;
        count -= length;
    }
    return SQLITE_OK;
}
#endif

/**
 * @brief Translate a bounded child transfer, retaining the last mappings per stream.
 * @param writing True to extend or overwrite the stream.
 * @param bytes Caller buffer, read-only during writes.
 * @param count Nonnegative byte count.
 * @param offset Logical host offset.
 * @return Storage status including short reads at the virtual end of file.
 */
int WorkspaceFile::Transfer(bool writing, void* bytes, int count, Number offset) {
    if (count < 0 || offset < 0 || offset > kCapacity - count) {
        return SQLITE_TOOBIG;
    }
    auto& owner = *catalog_;
#ifdef STRATA_NO_SQLITE
    if (!writing && attached_ && owner.view_.load(std::memory_order_acquire)) {
        const int status = ReadView(bytes, count, offset);
        if (status != SQLITE_NOTFOUND) {
            return status;
        }
    }
#endif
    std::unique_lock lock(owner.mutex_);
    if (const auto error = owner.Ready()) {
        return Result(error);
    }
    auto&      db     = owner.db_;
    const auto extent = owner.extent_;
    auto*      data   = static_cast<unsigned char*>(bytes);
    if (writing && attached_ && owner.joint_) {
        if (!writing_) {
            ++owner.writing_;
            writing_ = true;
        }
        target_ = 0;
    }
    const auto end       = offset + count;
    const bool shortRead = !writing && end > size_;
    if (shortRead) {
        const auto valid = std::max<Number>(0, size_ - offset);
        std::memset(data + valid, 0, count - valid);
        count = static_cast<int>(valid);
    }
    while (count > 0 && owner.joint_ && offset < 2 * Metadata::kSector) {
        const auto length = std::min<int>(count, Metadata::kSector - offset % Metadata::kSector);
        if (const auto status = Root(writing, data, length, offset)) {
            return status;
        }
        count -= length;
        data += length;
        offset += length;
    }
    while (count > 0) {
        const auto index  = offset / extent;
        const auto within = offset % extent;
        const auto length = static_cast<int>(std::min<Number>(count, extent - within));
        auto&      entry  = cache_[index % cache_.size()];
        Number     block  = 0;
        if (entry[0] == index + 1) {
            block = entry[1];
        } else {
            if (const auto error = owner.Resolve(id_, index, writing, block)) {
                return Result(error);
            }
            if (block) {
                entry = {index + 1, block};
            }
        }
        if (block) {
            const auto position = (block - 1) * extent + within;
            const auto beyond   = position + length > owner.tail_;
            auto       actual   = length;
            if (beyond && !writing) {
                /*
                 * Logical holes can extend past the physical content boundary.
                 * Never expose host bytes left behind by an aborted extension.
                 */
                actual = static_cast<int>(std::max<Number>(0, owner.tail_ - position));
                std::memset(data + actual, 0, length - actual);
            } else if (writing && position > owner.tail_) {
                if (const auto error = owner.ClearGap(owner.tail_, position)) {
                    return Result(error);
                }
            }
#ifdef STRATA_NO_SQLITE
            /*
             * Publish the pin before unlocking. Physical compaction skips this
             * stream until the final positional read releases its old offset.
             */
            if (!writing && attached_ && !beyond && length == count && !shortRead &&
                owner.active_.size() > 1) {
                auto&      host  = Backing(db);
                const auto start = host.Position(false, position);
                if (start >= 0 &&
                    host.Position(false, position + length - 1) == start + length - 1) {
                    auto* file = host.host_;
                    readers_.fetch_add(1, std::memory_order_relaxed);
                    lock.unlock();
#ifndef STRATA_NO_PERF
                    if (current_profile) {
                        ++current_profile->reads_;
                        current_profile->read_bytes_ += length;
                    }
#endif
                    const auto result = file->pMethods->xRead(file, data, length, start);
                    readers_.fetch_sub(1, std::memory_order_release);
                    return result;
                }
            }
#endif
            const auto status =
                actual ? Backing(db).Transfer(false, writing, data, actual, position) : SQLITE_OK;
            if (status != SQLITE_OK) {
                /*
                 * A new mapping without its bytes cannot be published by a
                 * sibling after a failed append. Require recovery first.
                 */
                if (writing && beyond) {
                    db.Check(status);
                }
                return status;
            }
            if (writing && beyond) {
                owner.tail_  = position + length;
                owner.dirty_ = true;
            }
        } else {
            std::memset(data, 0, length);
        }
        data += length;
        offset += length;
        count -= length;
    }

    if (writing && end > size_) {
        db.Put(Data(Table::WORKSPACE_LENGTH, id_), Data(end));
        if (db.error_) {
            return Result(db.error_);
        }
        owner.dirty_ = true;
        size_        = end;
    }
    return shortRead ? SQLITE_IOERR_SHORT_READ : SQLITE_OK;
}

/**
 * @brief Recycle complete tail extents only after the child has published both bounds.
 * @param length New end of the virtual host.
 * @return A checked publication result.
 */
int WorkspaceFile::Truncate(Number length) {
    auto&           owner = *catalog_;
    std::lock_guard lock(owner.mutex_);
    if (const auto error = owner.Ready()) {
        return Result(error);
    }
    if (length < 0 || length > size_) {
        return SQLITE_IOERR_TRUNCATE;
    }
    if (length == size_) {
        return SQLITE_OK;
    }
    const auto first = (length + owner.extent_ - 1) / owner.extent_;
    if (first < (size_ + owner.extent_ - 1) / owner.extent_) {
        if (const auto error = owner.Recycle(id_, first)) {
            return Result(error);
        }
        cache_ = {};
    }
    owner.db_.Put(Data(Table::WORKSPACE_LENGTH, id_), Data(length));
    owner.dirty_      = true;
    const auto status = owner.Publish();
    if (!status) {
        size_ = length;
    }
    return Result(status);
}

/**
 * @brief Complete both the shared mapping barrier and all earlier physical writes.
 * @return SQLite-compatible result.
 */
int WorkspaceFile::Sync() {
    auto&            owner = *catalog_;
    std::unique_lock lock(owner.mutex_);
    if (!attached_ || !owner.joint_) {
        target_ = 0;
        return Result(owner.Publish(true));
    }

    /*
     * Wait only for concurrent publishers, and never depend on their
     * completion. A different directory operation can also commit our
     * already-staged root while this call releases the directory mutex.
     */
    if (target_ > owner.generation_ && owner.waiting_ + 1 < owner.active_.size()) {
        const auto delay = std::chrono::microseconds(owner.writing_ > 1 ? 1500 : 350);
        ++owner.waiting_;
        owner.committed_.wait_for(
            lock, delay, [&] { return target_ <= owner.generation_ || owner.db_.error_; });
        --owner.waiting_;
    }
    const auto status =
        target_ && target_ <= owner.generation_ ? owner.Ready() : owner.Publish(true);
    if (writing_) {
        --owner.writing_;
        writing_ = false;
    }
    target_ = 0;
    return Result(status);
}

/**
 * @brief Remove any outstanding write admission before releasing the live stream.
 */
void WorkspaceFile::Detach() {
    std::lock_guard lock(catalog_->mutex_);
    if (writing_) {
        --catalog_->writing_;
    }
    catalog_->Release(id_);
}

}
#endif
