/**
 * @file workspace-catalog.cc
 * @brief Durable directory operations outside all workspace version graphs.
 */

#include "workspace-catalog.h"

#include "container.h"
#include "engine.h"
#include "volume.h"
#include "workspace-file.h"

#include <algorithm>
#include <cerrno>
#include <new>

namespace XOS::Strata::Detail {

namespace {

/**
 * @brief The outer CONFIG contains exactly three numbers and cannot be a legacy volume.
 */
constexpr Number kSeparate = 0x5354524157533031LL;
constexpr Number kCatalog  = 0x5354524157533032LL;
constexpr Number kExact    = 0x5354524157533033LL;

/**
 * @brief Validate one name before encoding an ordered key.
 * @param name Caller-provided byte string, without case folding or normalization.
 * @return Zero or a positive errno.
 */
int Validate(View name) noexcept {
    if (name.size() > 255) {
        return ENAMETOOLONG;
    }
    if (name.empty() || name == "." || name == ".." || name.find_first_of("/\\") != name.npos ||
        name.find('\0') != name.npos) {
        return EINVAL;
    }
    return 0;
}

}

/**
 * @brief Open the directory with its own bounded LOG cache and no payload codec.
 * @param path New or existing multi-workspace file.
 * @param cache Shared decoded byte ceiling.
 * @param pages Shared metadata page cache limit in bytes, rounded down to whole MiB.
 * @param interval Physical collection period in milliseconds, zero for manual only.
 * @return Zero or a positive errno.
 */
int WorkspaceCatalog::Open(
    const std::filesystem::path& path,
    Number                       cache,
    Number                       pages,
    Number                       interval) {
    std::lock_guard lock(mutex_);
    if (!SupportsBackend(MetadataBackend::LOG)) {
        return ENOTSUP;
    }
    if (db_.IsOpen()) {
        return EBUSY;
    }
    std::error_code error;
    path_           = std::filesystem::absolute(path, error);
    const auto name = path_.u8string();
    if (interval < 0 || interval > INT32_MAX || cache < 0 || pages < 0 || error || path.empty() ||
        path == ":memory:" || name.find(u8'\0') != name.npos) {
        return EINVAL;
    }
    interval_ = std::chrono::milliseconds(interval);
    deadline_ = interval ? std::chrono::steady_clock::now() + interval_
                         : std::chrono::steady_clock::time_point::max();
    group_.Reset(cache);
    group_.pages_.SetLimit(pages);
    Changed();
    Options options;
    options.metadata_backend_      = MetadataBackend::LOG;
    options.metadata_memory_bytes_ = Options::min_metadata_bytes_;
    options.zstd_                  = false;
    options.compression_           = 0;
    options.log_wal_               = false;

    /*
     * A catalog update usually replaces the same root sector and stream
     * length. Fold these short-lived records before they fill the initial
     * index region. Each child keeps its own large file metadata threshold.
     */
    options.metadata_checkpoint_bytes_ = 96 << 10;
    db_.error_                         = 0;
    next_ = blocks_ = tail_ = 0;
    scan_id_ = scan_index_ = 0;
    maintenance_error_     = 0;
    remaining_             = false;
    dirty_ = creating_ = false;
    joint_ = exact_   = true;
    int         fresh = 0;
    const auto* vfs   = RegisterContainer();
    if (!vfs || !db_.Open(
                    reinterpret_cast<const char*>(name.c_str()),
                    vfs,
                    options,
                    fresh,
                    nullptr,
                    &group_.pages_)) {
        db_.Close();
        return db_.error_ ? db_.error_ : EIO;
    }
    if (fresh) {
        dirty_ = true;
        Publish();
    } else {
        Row row;
        if (!db_.Read(Data(Table::CONFIG), row) || row.Value().size() != 24 ||
            (row.Int() != kExact && row.Int() != kCatalog && row.Int() != kSeparate) ||
            row.Int(1) < 0 || row.Int(2) < 0 ||
            row.Int(2) > (row.Int() == kExact ? kCapacity : kCapacity / extent_)) {
            db_.Fail(EINVAL);
        } else {
            next_   = row.Int(1);
            joint_  = row.Int() != kSeparate;
            exact_  = row.Int() == kExact;
            tail_   = exact_ ? row.Int(2) : row.Int(2) * extent_;
            blocks_ = (tail_ + extent_ - 1) / extent_;
#ifndef STRATA_NO_METADATA
            auto& host        = Backing(db_);
            host.content_end_ = tail_;
            if (host.PhysicalSize() < host.CommittedSize(host.content_end_)) {
                db_.Fail(EIO);
            } else {
                group_.Resize(host.CommittedSize(tail_));
                if (!db_.inspection_) {
                    host.Trim(host.content_end_);
                }
            }
#endif
        }
    }
    if (!db_.error_ && !fresh && interval) {
        /*
         * A previous shutdown can leave unreferenced interior blocks. Schedule
         * the normal timer even if no workspace will be opened in this session.
         */
        Row        row;
        const Data free(Table::WORKSPACE_FREE);
        if (db_.Read(free, row, 1, free)) {
            if (const auto error = group_.Start()) {
                db_.Fail(error);
            }
        }
    }
    if (db_.error_) {
        db_.Close();
    } else {
        /*
         * Wake a scheduler left parked by a previous use of the same owner.
         * The initial visit only installs the new deadline.
         */
        group_.pending_.store(true, std::memory_order_release);
        group_.signal_.Notify();
    }
    return db_.error_;
}

/**
 * @brief Check availability and preserve any failed publication until reopen.
 * @return Zero or a positive errno.
 */
int WorkspaceCatalog::Ready() const noexcept {
    return db_.IsOpen() ? db_.error_ : EBADF;
}

/**
 * @brief Order stream contents before a child root or a directory publication.
 * @param force Request a native durability barrier even with no pending directory edits.
 * @return Zero or a positive errno.
 */
int WorkspaceCatalog::Publish(bool force) {
    if (const auto error = Ready()) {
        return error;
    }
    if (dirty_ && !creating_) {
        /*
         * The same transaction publishes block ownership and the exact high-water mark.
         * Legacy readers must reject the new units before interpreting this field.
         */
        const auto format = exact_ ? kExact : joint_ ? kCatalog : kSeparate;
        db_.Put(Data(Table::CONFIG), Data(format, next_, exact_ ? tail_ : blocks_));
        if (!db_.error_ && db_.Check(db_.End(true)) && db_.Check(db_.Begin(true))) {
            dirty_ = false;
            ++generation_;
            if (waiting_) {
                committed_.notify_all();
            }
#ifndef STRATA_NO_METADATA
            auto& host = Backing(db_);
            group_.Resize(host.CommittedSize(tail_));
            if (host.content_end_ > tail_) {
                host.content_end_ = tail_;
                host.Trim(host.content_end_);
            }
#endif
        }
    } else if (force && !(joint_ && creating_)) {
        db_.Check(db_.file_->pMethods->xSync(db_.file_, SQLITE_SYNC_FULL));
    }
    return db_.error_;
}

/**
 * @brief Resolve the current name without consulting a workspace history.
 * @param name Directory name.
 * @param id Positive identifier for the lifetime of the workspace.
 * @return Zero or a positive errno.
 */
int WorkspaceCatalog::Find(const std::string& name, Number& id) {
    if (const auto error = Ready()) {
        return error;
    }
    if (const auto error = Validate(name)) {
        return error;
    }
    Row row;
    if (!db_.Read(Data(Table::WORKSPACE, name), row)) {
        return db_.error_ ? db_.error_ : ENOENT;
    }
    if (row.Value().size() != 8 || row.Int() <= 0 || row.Int() > next_) {
        return EIO;
    }
    id = row.Int();
    return 0;
}

/**
 * @brief Initialize the entire child before publishing its first directory entry.
 * @param name Name to resolve or reserve.
 * @param output Unopened ordinary workspace volume.
 * @param options LOG workspace settings.
 * @param create Require a new name instead of an existing one.
 * @return Zero or a positive errno.
 */
int WorkspaceCatalog::Attach(
    const std::string& name,
    Volume&            output,
    const Options&     options,
    bool               create) {
#ifdef STRATA_NO_METADATA
    (void)name;
    (void)output;
    (void)options;
    (void)create;
    return ENOTSUP;
#else
    if (options.metadata_backend_ != MetadataBackend::LOG || !options.workspace_ ||
        options.unsafe_no_sync_) {
        return ENOTSUP;
    }
    if (!output.engine_) {
        return ENOMEM;
    }
    auto&           engine = *output.engine_;
    std::lock_guard guard(engine.mutex_);
    if (engine.db_.IsOpen() || engine.exit_.load(std::memory_order_acquire) != ExitState::RUNNING ||
        engine.failed_.load(std::memory_order_acquire)) {
        return EBUSY;
    }

    std::lock_guard lock(mutex_);
    Number          id = 0, size = 0;
    const auto      status = Find(name, id);
    if (create) {
        if (status != ENOENT) {
            return status ? status : EEXIST;
        }
        if (next_ == kMax) {
            return EFBIG;
        }
        if (const auto error = Publish()) {
            return error;
        }
        id = next_ + 1;
    } else {
        if (status) {
            return status;
        }
        if (active_.contains(id)) {
            return EBUSY;
        }
        Row row;
        if (!db_.Need(Data(Table::WORKSPACE_LENGTH, id), row, 8) ||
            row.Int() < 2 * Metadata::kSector || row.Int() > kCapacity) {
            return db_.error_ ? db_.error_ : EIO;
        }
        size = row.Int();
    }

    if (const auto error = group_.Start()) {
        return error;
    }
    auto* stream = new (std::nothrow) WorkspaceFile(*this, id, size);
    if (!stream) {
        return ENOMEM;
    }
    /*
     * Suppress directory publication during creation only. The child still
     * executes its own two ordered barriers before its name can be observed.
     */
    const auto blocks = blocks_, tail = tail_;
    creating_                   = create;
    auto settings               = options;
    settings.mapped_read_bytes_ = 0;
    engine.db_.error_           = 0;
    engine.group_               = &group_;
    engine.buffered_.signal_    = &group_.signal_;
    engine.Init(path_, settings, &stream->base_);
    creating_ = false;
    int error = engine.db_.error_;
    if (create && error) {
        /*
         * No other workspace can append to this private transaction. Restore
         * the published allocation cursor and discard all staged extent rows.
         */
        if (!db_.error_ && db_.Check(db_.End(false)) && db_.Check(db_.Begin(true))) {
            blocks_                   = blocks;
            tail_                     = tail;
            Backing(db_).content_end_ = tail;
            dirty_                    = false;
        }
    } else if (create) {
        next_ = id;
        db_.Put(Data(Table::WORKSPACE, name), Data(id));
        dirty_ = true;
        error  = Publish();
    }
    if (error || !engine.db_.IsOpen()) {
        engine.db_.Close();
        engine.buffered_.signal_ = &engine.buffered_.local_;
        engine.buffered_.started_.store(false, std::memory_order_release);
        group_.Return(engine);
        engine.group_ = nullptr;
        delete stream;
        return error ? error : EIO;
    }
    if (create) {
        Changed();
    }
    active_.emplace(id, &engine);
    engine.parent_ = this;
    engine.stream_ = stream;
    engine.buffered_.started_.store(true, std::memory_order_release);
    group_.Add(engine);
    references_.fetch_add(1, std::memory_order_relaxed);
    stream->attached_ = true;
    return 0;
#endif
}

/**
 * @brief Scan a consistent directory without disturbing any branch or version.
 * @param names Destination replaced on success.
 * @return Zero or a positive errno.
 */
int WorkspaceCatalog::List(std::vector<std::string>& names) {
    std::lock_guard lock(mutex_);
    if (const auto error = Ready()) {
        return error;
    }
    std::vector<std::string> result;
    db_.Scan(Data(Table::WORKSPACE), [&](const Row& entry) {
        auto key = entry.Key().substr(1);
        if (key.empty() || key.back() || Validate(key.substr(0, key.size() - 1)) ||
            entry.Value().size() != 8 || entry.Int() <= 0 || entry.Int() > next_) {
            db_.Fail(EIO);
            return false;
        }
        result.emplace_back(key.data(), key.size() - 1);
        return true;
    });
    if (!db_.error_) {
        names.swap(result);
    }
    return db_.error_;
}

/**
 * @brief Publish one directory rename or removal as a single outer transaction.
 * @param name Existing name.
 * @param replacement New unused name, or null to delete.
 * @return Zero or a positive errno.
 */
int WorkspaceCatalog::Change(const std::string& name, const std::string* replacement) {
    std::lock_guard lock(mutex_);
    Number          id = 0;
    if (const auto error = Find(name, id)) {
        return error;
    }
    if (replacement) {
        if (*replacement == name) {
            return 0;
        }
        Number     other  = 0;
        const auto status = Find(*replacement, other);
        if (status != ENOENT) {
            return status ? status : EEXIST;
        }
        db_.Put(Data(Table::WORKSPACE, *replacement), Data(id));
    } else {
        if (active_.contains(id)) {
            return EBUSY;
        }
        if (const auto error = group_.Start()) {
            return error;
        }
        if (const auto error = Recycle(id, 0)) {
            return error;
        }
        if (joint_) {
            db_.Erase(Data(Table::WORKSPACE_ROOT, id, 0));
            db_.Erase(Data(Table::WORKSPACE_ROOT, id, 1));
        }
        db_.Erase(Data(Table::WORKSPACE_LENGTH, id));
    }
    db_.Erase(Data(Table::WORKSPACE, name));
    dirty_           = true;
    const auto error = Publish();
    if (!error) {
        Changed();
    }
    return error;
}

/**
 * @brief Refuse to close the parent while a child or its mount is live.
 * @return Zero or a positive errno.
 */
int WorkspaceCatalog::Shutdown() {
    std::lock_guard lock(mutex_);
    if (views_ || !active_.empty()) {
        return EBUSY;
    }
    /*
     * Do not wait for the scheduler while holding the registry or a stream
     * close callback. Remaining durable holes are rediscovered at open.
     */
    if (requested_ != completed_) {
        completed_ = requested_;
        group_.pending_.store(false, std::memory_order_release);
        serviced_.notify_all();
    }
    const auto error = db_.IsOpen() ? Publish() : 0;
    db_.Close();
    return error;
}

/**
 * @brief Release a session or the catalog owner without invalidating surviving sessions.
 * @param id Positive stream identity or zero for the directory owner.
 */
void WorkspaceCatalog::Release(Number id) noexcept {
    if (id) {
        std::lock_guard lock(mutex_);
        active_.erase(id);
        if (abandoned_ && !views_ && active_.empty()) {
            Shutdown();
        }
        return;
    }
    if (references_.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        Shutdown();
        delete this;
    }
}

}
