/**
 * @file workspace-access.cc
 * @brief Share live engines across directory views and volume-wide operations.
 */

#include "workspace-catalog.h"

#include "engine.h"
#include "workspace-volume.h"
#include "../platform/storage.h"

#include <algorithm>
#include <chrono>
#include <new>

namespace XOS::Strata::Detail {

/**
 * @brief Keep cursors distinct even across several changes in one clock tick.
 */
void WorkspaceCatalog::Changed() {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    revision_      = std::max<Number>(
        revision_ + 1, std::chrono::duration_cast<std::chrono::microseconds>(now).count());
}

/**
 * @brief Observe the latest published directory generation.
 * @return Synthetic root modification time.
 */
Number WorkspaceCatalog::Revision() {
    std::lock_guard lock(mutex_);
    return revision_;
}

/**
 * @brief Cache neither a per-stream quota nor a sum of repeated host capacities.
 * @param bytes Free bytes near the shared physical file.
 * @return Host space query status.
 */
int WorkspaceCatalog::Available(Number& bytes) const {
    return Platform::Available(path_, bytes);
}

/**
 * @brief Release the public owner but preserve independent open streams.
 */
void WorkspaceCatalog::Abandon() noexcept {
    {
        std::lock_guard lock(mutex_);
        abandoned_ = true;
        if (active_.empty() && !views_) {
            Shutdown();
        }
    }
    Release(0);
}

/**
 * @brief Pin an open directory independently of the lifetime of its public owner.
 * @param volume Owning developer object.
 * @param result Receives the pinned directory.
 * @return Zero or positive errno.
 */
int WorkspaceCatalog::Pin(Dev::WorkspaceVolume& volume, WorkspaceCatalog*& result) {
    auto* catalog = volume.catalog_;
    if (!catalog) {
        return ENOMEM;
    }
    std::lock_guard lock(catalog->mutex_);
    if (const auto error = catalog->Ready()) {
        return error;
    }
    ++catalog->views_;
    catalog->references_.fetch_add(1, std::memory_order_relaxed);
    result = catalog;
    return 0;
}

/**
 * @brief Release a view after all users have completed their requests.
 */
void WorkspaceCatalog::Unpin() {
    {
        std::lock_guard lock(mutex_);
        --views_;
        if (abandoned_ && !views_ && active_.empty()) {
            Shutdown();
        }
    }
    Release(0);
}

/**
 * @brief Share an engine without waiting for pager locks under the catalog lock.
 * @param engine Existing child engine.
 * @param output Receives an alias that releases its own reference when destroyed.
 * @return Zero or positive errno.
 */
int WorkspaceCatalog::Share(Engine& engine, Volume*& output) {
    std::lock_guard lock(engine.ownership_);
    if (!engine.owners_ || engine.exit_.load(std::memory_order_acquire) != ExitState::RUNNING) {
        return EBUSY;
    }
    output = new (std::nothrow) Volume(engine);
    if (!output) {
        return ENOMEM;
    }
    ++engine.owners_;
    return 0;
}

/**
 * @brief Borrow a live workspace without opening an inactive one.
 * @param name Current workspace name.
 * @param output Fresh, unopened handle. Destroy it to release this reference.
 * @return Zero on success, ENOENT if inactive or another positive errno.
 */
int WorkspaceCatalog::Borrow(const std::string& name, Volume& output) {
    auto* unused = output.engine_;
    if (!unused) {
        return ENOMEM;
    }
    Volume* alias = nullptr;
    {
        std::lock_guard guard(unused->mutex_);
        if (unused->parent_ || unused->db_.IsOpen() || unused->keys_ ||
            unused->exit_.load(std::memory_order_acquire) != ExitState::RUNNING ||
            unused->failed_.load(std::memory_order_acquire)) {
            return EBUSY;
        }
        std::lock_guard lock(mutex_);
        Number          id = 0;
        if (const auto error = Find(name, id)) {
            return error;
        }
        const auto found = active_.find(id);
        if (found == active_.end()) {
            return ENOENT;
        }
        if (const auto error = Share(*found->second, alias)) {
            return error;
        }
        std::swap(output.engine_, alias->engine_);
    }
    // Destroy the unused engine only after releasing its own mutex.
    delete alias;
    return 0;
}

/**
 * @brief Pin the same engine as the developer session, opening on demand if absent.
 * @param name Directory component.
 * @param id Receives its stable identity.
 * @param sessions Owned session table for the caller.
 * @param wal Select grouped WAL durability only for new sessions.
 * @return Zero or positive errno.
 */
int WorkspaceCatalog::Access(
    const std::string&         name,
    Number&                    id,
    std::map<Number, Volume*>& sessions,
    bool                       wal) {
    std::lock_guard lock(mutex_);
    if (const auto error = Find(name, id)) {
        return error;
    }
    if (sessions.contains(id)) {
        return 0;
    }
    Volume*    handle = nullptr;
    const auto it     = active_.find(id);
    if (it != active_.end()) {
        if (const auto error = Share(*it->second, handle)) {
            return error;
        }
    } else {
        handle = new (std::nothrow) Volume;
        if (!handle) {
            return ENOMEM;
        }
        Options options;
        options.metadata_backend_ = MetadataBackend::LOG;
        options.log_wal_          = wal;
        if (const auto error = Attach(name, *handle, options, false)) {
            delete handle;
            return error;
        }
    }
    sessions.emplace(id, handle);
    return 0;
}

/**
 * @brief Resolve a live descriptor after its workspace entry changes name.
 * @param id Stable identity.
 * @param name Receives the current directory name.
 * @return Zero or positive errno.
 */
int WorkspaceCatalog::Name(Number id, std::string& name) {
    std::lock_guard lock(mutex_);
    if (const auto error = Ready()) {
        return error;
    }
    bool found = false;
    db_.Scan(Data(Table::WORKSPACE), [&](const Row& row) {
        if (row.Value().size() != 8 || row.Key().size() < 3) {
            db_.Fail(EIO);
            return false;
        }
        if (row.Int() == id) {
            name.assign(row.Key().substr(1, row.Key().size() - 2));
            found = true;
        }
        return !found;
    });
    return db_.error_ ? db_.error_ : found ? 0 : ENOENT;
}

/**
 * @brief Snapshot active sessions before touching any engine mutex or waiting for I/O.
 * @param wait True to join previously submitted requests.
 * @param more Optional remaining work across the child and physical layers.
 * @return First observed error, or zero.
 */
int WorkspaceCatalog::Maintain(bool wait, bool* more) {
    std::vector<Volume*> handles;
    int                  error   = 0;
    bool                 pending = false;
    {
        std::unique_lock lock(mutex_);
        if (const auto status = Ready()) {
            return status;
        }
        if (!wait) {
            if (const auto status = group_.Start()) {
                return status;
            }
            if (requested_ == completed_) {
                ++requested_;
                group_.pending_.store(true, std::memory_order_release);
            }
            for (const auto& entry : active_) {
                if (entry.second->PostMaintenance() < 0 && !error) {
                    error = errno;
                }
            }
            group_.signal_.Notify();
            return error;
        }
        const auto target = requested_;
        serviced_.wait(lock, [&] { return completed_ >= target; });
        if (const auto status = Ready()) {
            return status;
        }
        error   = maintenance_error_;
        pending = remaining_;
        handles.reserve(active_.size());
        for (const auto& entry : active_) {
            Volume* child = nullptr;
            if (const auto status = Share(*entry.second, child)) {
                if (!error) {
                    error = status;
                }
            } else {
                handles.push_back(child);
            }
        }
    }
    for (auto* child : handles) {
        bool childPending = false;
        if (child->WaitForMaintenance(more ? &childPending : nullptr) < 0 && !error) {
            error = errno;
        }
        pending |= childPending;
        delete child;
    }
    if (more && !error) {
        std::lock_guard lock(mutex_);
        if (const auto status = Ready()) {
            return status;
        }
        /*
         * A child may have retired a suffix after this turn's directory visit.
         */
        Row        row;
        const Data free(Table::WORKSPACE_FREE);
        *more = pending || db_.Read(free, row, 1, free);
        error = db_.error_;
    }
    return error;
}

}
