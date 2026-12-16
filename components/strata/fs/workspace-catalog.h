/**
 * @file workspace-catalog.h
 * @brief A durable name-to-stream directory, independent of every user history.
 */

#ifndef STRATA_FS_WORKSPACE_CATALOG_H
#define STRATA_FS_WORKSPACE_CATALOG_H

#include "database/database.h"
#include "work-group.h"

#include <atomic>
#include <filesystem>
#include <mutex>
#include <shared_mutex>
#include <map>

namespace XOS::Strata {

class Volume;

namespace Dev {
class WorkspaceVolume;
}

namespace Detail {

struct Container;
struct WorkspaceFile;

/**
 * @brief Share one exclusive physical file across isolated LOG engines.
 * @details The lock order is workspace engine, then directory. Host callbacks
 * never acquire a different engine. Names are not used for physical addressing.
 */
class WorkspaceCatalog {
public:

    /**
     * @brief Acquire the outer LOG, validating its distinct configuration record.
     * @param path Single host filename.
     * @param cache Shared decoded byte ceiling.
     * @param pages Shared metadata page cache limit in bytes, rounded down to whole MiB.
     * @param interval Physical collection period in milliseconds, zero for manual only.
     * @return Zero or a positive errno.
     */
    int Open(const std::filesystem::path& path, Number cache, Number pages, Number interval);

    /**
     * @brief Open an independent host stream on a fresh child engine.
     * @param name Workspace directory entry.
     * @param output Unopened child.
     * @param options Runtime settings and initial creation geometry.
     * @param create Require a missing name and publish it only after initialization.
     * @return Zero or a positive errno.
     */
    int Attach(const std::string& name, Volume& output, const Options& options, bool create);

    /**
     * @brief Borrow a live workspace without opening an inactive one.
     * @param name Current workspace name.
     * @param output Fresh, unopened handle. Destroy it to release this reference.
     * @return Zero on success, ENOENT if inactive or another positive errno.
     */
    int Borrow(const std::string& name, Volume& output);

    /**
     * @brief Read names without exposing incomplete workspace creation.
     * @param names Destination replaced on success.
     * @return Zero or a positive errno.
     */
    int List(std::vector<std::string>& names);

    /**
     * @brief Rename one entry without replacement or permanently unlink it.
     * @param name Existing directory entry.
     * @param replacement New name or null for deletion.
     * @return Zero or a positive errno.
     */
    int Change(const std::string& name, const std::string* replacement);

    /**
     * @brief Move entire host extents into earlier gaps without changing logical streams.
     * @param more Receives the continuation flag on success.
     * @return Zero or a positive storage error.
     */
    int Compact(bool& more);

    /**
     * @brief Try one physical maintenance slice on the volume's only worker.
     * @return Next automatic deadline or the maximum time point to park.
     */
    std::chrono::steady_clock::time_point Service();

    /**
     * @brief Close the physical file if no workspace still owns a stream.
     * @return Zero or a positive errno.
     */
    int Shutdown();

    /**
     * @brief Drop an open stream or the owner reference after the final use.
     * @param id Stream id, or zero for the owning directory.
     */
    void Release(Number id) noexcept;

    /**
     * @brief Drop the directory owner and close on the last stream even if handles survive.
     */
    void Abandon() noexcept;

    /**
     * @brief Take a stable directory reference for path routing.
     * @param volume Developer's directory owner.
     * @param result Borrowed directory, valid through Unpin.
     * @return Zero or positive errno.
     */
    static int Pin(Dev::WorkspaceVolume& volume, WorkspaceCatalog*& result);

    /**
     * @brief Drop a pinned view after releasing its borrowed workspaces.
     */
    void Unpin();

    /**
     * @brief Resolve a path component and pin its engine on first use.
     * @param name Current directory name.
     * @param id Receives a stable workspace identifier.
     * @param sessions Caller's owned handles, indexed by identifier.
     * @param wal Use the recoverable append log for newly opened handles only.
     * @return Zero or positive errno.
     */
    int Access(
        const std::string&         name,
        Number&                    id,
        std::map<Number, Volume*>& sessions,
        bool                       wal = false);

    /**
     * @brief Resolve the current name of an open workspace after a rename.
     * @param id Immutable workspace identifier.
     * @param name Receives the current directory entry.
     * @return Zero or positive errno.
     */
    int Name(Number id, std::string& name);

    /**
     * @brief Resolve a directory entry without opening the child pager.
     * @param name Exact workspace name.
     * @param id Receives its stable identifier.
     * @return Zero or positive errno.
     */
    int Lookup(const std::string& name, Number& id) {
        std::lock_guard lock(mutex_);
        return Find(name, id);
    }

    /**
     * @brief Get a monotonic directory timestamp for enumeration cursors.
     * @return Microseconds since epoch, unique per directory change in this session.
     */
    Number Revision();

    /**
     * @brief Query available host storage for all streams.
     * @param bytes Free bytes near the backing file.
     * @return Zero or minus one with errno.
     */
    int Available(Number& bytes) const;

    /**
     * @brief Submit or join all active workspace collection requests.
     * @param wait Join instead of posting.
     * @param more Optional remaining work across directory and open workspaces.
     * @return Zero or positive errno.
     */
    int Maintain(bool wait, bool* more = nullptr);

    /**
     * @brief Read the current volume-wide content ceiling.
     * @return Bytes available to all members together.
     */
    Number CacheBudget() const noexcept {
        return group_.Budget();
    }

    /**
     * @brief Query the shared decoded content allowance.
     * @return Reserved bytes across the volume.
     */
    Number Reserved() const noexcept {
        return group_.Reserved();
    }

    /**
     * @brief Query shared metadata page allocations.
     * @return Bytes held by all LOG pagers in this volume.
     */
    Number PageBytes() const noexcept {
        return group_.pages_.Reserved();
    }

private:

    friend struct WorkspaceFile;
    friend class DoctorScan;

    /**
     * @brief Borrow an existing engine under the registry lock.
     * @param engine Live engine registered with this catalog.
     * @param output Receives an owning alias.
     * @return Zero or positive errno.
     */
    static int Share(Engine& engine, Volume*& output);

    /**
     * @brief Advance the live directory cookie after a durable name change.
     */
    void Changed();

    /**
     * @brief Publish pending extent mappings and exact logical lengths.
     * @param force Flush native writes even if the directory has not changed.
     * @return Zero or a sticky positive errno.
     */
    int Publish(bool force = false);

    /**
     * @brief Verify an open, usable directory under its mutex.
     * @return Zero or a positive errno.
     */
    int Ready() const noexcept;

    /**
     * @brief Resolve a validated name under the directory lock.
     * @param name Exact directory name.
     * @param id Receives a positive immutable identifier.
     * @return Zero, ENOENT or another positive errno.
     */
    int Find(const std::string& name, Number& id);

    /**
     * @brief Drop whole logical extents and return them to the shared free list.
     * @param id Stable workspace identifier.
     * @param first First logical extent to remove.
     * @return Zero or a positive errno.
     */
    int Recycle(Number id, Number first);

    /**
     * @brief Remove the contiguous free suffix before publishing a smaller physical end.
     * @param limit Maximum number of free rows to retire.
     */
    void DropFreeTail(Number limit);

    /**
     * @brief Resolve a logical extent and initialize its physical space when needed.
     * @param id Stable workspace identifier.
     * @param index Logical extent number.
     * @param allocate True only on a write.
     * @param block Physical extent number plus one, zero for a hole.
     * @return Zero or a positive errno.
     */
    int Resolve(Number id, Number index, bool allocate, Number& block);

    /**
     * @brief Clear stale host bytes before extending the last mapped extent across a gap.
     * @param first First previously unaddressable byte in the content stream.
     * @param end Exclusive new write position, bounded by the active mapping.
     * @return Zero or a sticky directory error.
     */
    int ClearGap(Number first, Number end);

    /**
     * @brief Lifetime extends through the last workspace's VFS close callback.
     */
    std::atomic<unsigned> references_{1};
    std::recursive_mutex  mutex_;
#ifdef STRATA_NO_SQLITE
    /**
     * @brief Immutable mapping during physical commit barriers. Readers borrow
     * it under the shared gate without taking the writer's directory mutex.
     */
    std::shared_mutex       view_mutex_;
    std::atomic<Container*> view_{nullptr};
#endif

    /**
     * @brief Live workspace engines and outstanding directory view references.
     */
    std::map<Number, Engine*> active_;
    unsigned                  views_     = 0;
    bool                      abandoned_ = false;
    Number                    revision_  = 0;
    std::filesystem::path     path_;
    Database                  db_;

    /**
     * @brief One logical host extent, independent of a workspace's own page geometry.
     */
    static constexpr Number extent_ = 1 << 20;

    /**
     * @brief Monotonic identity, physical high-water mark and directory transaction state.
     */
    Number next_ = 0, blocks_ = 0;
    bool   dirty_ = false, creating_ = false;
    bool   joint_ = false;

    /**
     * @brief Exclusive physical content bound. WS03 permits a partial final extent.
     * @details Older catalogs keep a whole-extent bound and retain their original format.
     */
    Number tail_  = 0;
    bool   exact_ = false;

    /**
     * @brief Concurrent root writers can share a physical publication. Each participant
     * checks its own target generation before returning from a successful sync.
     */
    std::condition_variable_any committed_;
    std::uint64_t               generation_ = 0;
    unsigned                    writing_ = 0, waiting_ = 0;

    /**
     * @brief Last examined logical key. Reuse or retirement resets the ordered scan.
     * The cursor is an optimization only. Ownership and free rows are always durable.
     */
    Number scan_id_ = 0, scan_index_ = 0;

    /**
     * @brief Coalesced outer requests and the last result under the directory mutex.
     */
    std::uint64_t               requested_ = 0, completed_ = 0;
    int                         maintenance_error_ = 0;
    bool                        remaining_         = false;
    std::condition_variable_any serviced_;

    /**
     * @brief Physical collection timer, independent of the active child timer settings.
     */
    std::chrono::milliseconds             interval_{0};
    std::chrono::steady_clock::time_point deadline_{};

    /**
     * @brief Join the shared worker before destroying any state it may access.
     */
    WorkGroup group_{*this};
};

}
}

#endif
