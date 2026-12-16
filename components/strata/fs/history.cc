/**
 * @file history.cc
 * @brief Temporal path index and atomic subtree replacement.
 */

#include "history.h"

#include "branches.h"

#include "index.h"
#include "links.h"

#include <algorithm>
#include <chrono>

namespace XOS::Strata::Detail {

/**
 * @brief Find the canonical parent of a non-root path, mapping root to itself.
 * @param path Absolute path within the volume.
 * @return Parent path including the leading slash.
 */
std::string Parent(const std::string& path) {
    return path.substr(0, std::max<std::size_t>(1, path.rfind('/')));
}

/**
 * @brief Normalize absolute paths and reject parent traversal and embedded NULs.
 * @param db Receives validation errors.
 * @param path Absolute path within the volume.
 * @return Canonical, nonempty absolute path.
 */
std::string Clean(Database& db, const std::string& path) {
    if (!path.starts_with('/') || path.find('\0') != path.npos) {
        db.Fail(EINVAL);
        return {};
    }
    if (path.size() > 4096) {
        db.Fail(ENAMETOOLONG);
        return {};
    }
    std::string result;
    result.reserve(path.size());
    for (std::size_t start = 1; start < path.size();) {
        auto end  = path.find('/', start);
        auto name = View(path).substr(start, end - start);
        if (name.size() > 255 || name == "..") {
            db.Fail(name == ".." ? EINVAL : ENAMETOOLONG);
            return {};
        }
        if (!name.empty() && name != ".") {
            result.push_back('/');
            result.append(name);
        }
        if (end == path.npos) {
            break;
        }
        start = end + 1;
    }
    if (result.empty()) {
        result.push_back('/');
    }
    return result;
}

/**
 * @brief Test the POSIX type bits of a retained state.
 * @param info Metadata of the referenced state.
 * @return True for a directory revision.
 */
bool IsDirectory(const Version& info) {
    return (info.mode_ & 0170000) == kDirectory;
}

namespace {

/**
 * @brief Serialize a complete inode into the inline value buffer.
 * @param info Inode state.
 * @return Owned binary value.
 */
Data Encode(const Version& info) {
    return Data(
        info.version_,
        info.size_,
        info.mode_,
        info.time_,
        info.source_,
        info.identity_,
        info.retained_,
        info.parent_,
        info.key_);
}

/**
 * @brief Store an immutable path revision and refresh its cached live state.
 * @param engine Exclusive writer.
 * @param path Canonical path.
 * @param info Published head.
 */
void Save(Engine& engine, const std::string& path, const Version& info) {
    STRATA_IO_STAGE(NAME);

    engine.db_.Put(Data(Table::REVISION, path, info.version_), Encode(info));
#ifndef STRATA_NO_CACHE
    if (!engine.db_.error_ && engine.options_.cache_bytes_ && path.size() <= 256 &&
        path.starts_with('/')) {
        engine.heads_.Put(path, info);
    }
#endif
}

/**
 * @brief Remove the identity and block edges of an expired revision.
 * @param engine Exclusive writer.
 * @param path Canonical path.
 * @param row Borrowed revision.
 * @param deferred Allow a background retirement to queue large link trees.
 */
void Drop(Engine& engine, View path, const Row& row, bool deferred = false) {
    auto& db   = engine.db_;
    auto  info = DecodeVersion(db, row.Value());
    if (info.identity_) {
        db.Erase(Data(Table::IDENTITY, info.identity_, path, info.version_));
        /*
         * An expired file can contain millions of segments. Publish its
         * discard marker in the very transaction that removes the revision.
         * Other callers, including secure erasure, keep synchronous semantics.
         */
        if (deferred && path.starts_with('/') && info.size_ > engine.options_.page_size_ * 16) {
            QueueBlocks(engine, path, info.version_);
        } else if (info.size_) {
            DropBlocks(engine, path, info.version_);
        }
    }
    db.Erase(row.Key());
}
}

/**
 * @brief Validate the fixed inode fields and external key identifier.
 * @param db Database receiving a possible format error.
 * @param bytes Serialized inode.
 * @return Decoded revision or an empty state on error.
 */
Version DecodeVersion(Database& db, View bytes) {
    /*
     * Early format-two rows have no explicit parent. Their path order remains usable.
     */
    const bool        legacy = bytes.size() == 57 || bytes.size() == 121;
    const std::size_t header = legacy ? 56 : 64;
    if ((!legacy && bytes.size() != 65 && bytes.size() != 129) || bytes.back() != 0) {
        db.Fail(EIO);
        return {};
    }
    Version info{
        Field(bytes),
        Field(bytes, 8),
        static_cast<int>(Field(bytes, 16)),
        Field(bytes, 24),
        Field(bytes, 32),
        Field(bytes, 40),
        std::string(bytes.substr(header, bytes.size() - header - 1)),
        Field(bytes, 48),
        legacy ? 0 : Field(bytes, 56)};
    if (info.version_ <= 0 || info.size_ < 0 || info.size_ > (1LL << 51) || info.retained_ <= 0 ||
        info.retained_ == kMax || info.parent_ < 0 || info.parent_ >= info.version_) {
        db.Fail(EIO);
        return {};
    }
    return info;
}

/**
 * @brief Remove all revisions for a detached file after its last descriptor closes.
 * @param engine Exclusive writer.
 * @param path Detached path.
 */
void RemoveVersions(Engine& engine, View path) {
    engine.db_.Scan(Data(Table::REVISION, path), [&](const Row& row) {
        Drop(engine, path, row);
        return true;
    });
}

/**
 * @brief Clean up anonymous open descriptions left behind by a crashed process.
 * @param engine Exclusive writer during recovery.
 * @return True when cleanup touched the tree.
 */
bool RemoveDetached(Engine& engine) {
    bool changed = false;
    Data prefix(Table::REVISION, "@");
    engine.db_.Scan(View(prefix).substr(0, 2), [&](const Row& row) {
        if (row.Key().size() < 11) {
            engine.db_.Fail(EIO);
            return false;
        }
        auto path = row.Key().substr(1, row.Key().size() - 10);
        Drop(engine, path, row);
        changed = true;
        return true;
    });
    return changed;
}

/**
 * @brief Prune catalog entries without walking their changed paths or data blocks.
 * @param engine Exclusive writer with a loaded snapshot count.
 * @param keep Positive workspace snapshot limit.
 * @param protectedIds Optional pins calculated under the same uninterrupted lock.
 */
void PruneSnapshots(Engine& engine, Number keep, const std::set<Number>* protectedIds) {
    auto& db = engine.db_;
    if (engine.branched_ && engine.snapshot_count_ > keep) {
        /*
         * Expiry can skip a branch head. The collector retains the complete
         * predecessor chain until the oldest surviving marker moves forward.
         */
        const auto pending = protectedIds ? std::set<Number>{} : BranchPins(engine, keep);
        if (db.error_) {
            return;
        }
        const auto& pins = protectedIds ? *protectedIds : pending;
        Data        prefix(Table::SNAPSHOT);
        db.Scan(prefix, [&](const Row& candidate) {
            const auto id = Field(candidate.Key(), 1);
            if (!pins.contains(id)) {
                db.Erase(candidate.Key());
                --engine.snapshot_count_;
            }
            return !db.error_ && engine.snapshot_count_ > keep;
        });
        if (engine.snapshot_count_ > keep) {
            db.Fail(EBUSY);
        }
        return;
    }
    while (!db.error_ && engine.snapshot_count_ > keep) {
        Row oldest;
        if (!db.Read(Data(Table::SNAPSHOT), oldest, 1) || oldest.Key().size() != 9 ||
            !oldest.Key().starts_with(View(Data(Table::SNAPSHOT)))) {
            db.Fail(EIO);
            return;
        }
        const auto id = Field(oldest.Key(), 1);
        if (id <= 0 || id >= engine.snapshot_) {
            db.Fail(EIO);
            return;
        }
        db.Erase(oldest.Key());
        db.Erase(Data(Table::PARENTS, id));
        --engine.snapshot_count_;
        if (id == engine.baseline_) {
            engine.baseline_ = engine.snapshot_;
            engine.Recount();
        }
    }
}

/**
 * @brief Detect predecessor rows belonging to expired snapshots.
 * @param engine Locked volume.
 * @return True if collection has pending history work.
 */
bool HasExpired(Engine& engine) {
    Row   change, first;
    auto& db = engine.db_;
    return engine.snapshot_ && db.Read(Data(Table::CHANGE), change, 1) &&
           change.Key().starts_with(View(Data(Table::CHANGE))) &&
           db.Read(Data(Table::SNAPSHOT), first, 1) &&
           Field(change.Key(), 1) < Field(first.Key(), 1);
}

/**
 * @brief Free predecessors owned solely by expired snapshots in the current transaction.
 * @param engine Exclusive writer.
 * @param limit Maximum number of changed paths to retire.
 */
void CollectExpired(Engine& engine, Number limit) {
    auto& db = engine.db_;
    Row   first;
    if (!engine.snapshot_ || !db.Read(Data(Table::SNAPSHOT), first, 1)) {
        return;
    }
    if (first.Key().size() != 9 || !first.Key().starts_with(View(Data(Table::SNAPSHOT)))) {
        db.Fail(EIO);
        return;
    }
    const auto retained = Field(first.Key(), 1);
    db.Scan(Data(Table::CHANGE), [&](const Row& change) {
        auto       key = change.Key();
        const auto id  = Field(key, 1);
        if (id >= retained) {
            return false;
        }
        if (key.size() < 11 || key[9] != '/' || key.back() ||
            (change.Value().size() != 8 && change.Value().size() != 16) || change.Int() < 0 ||
            change.Int() > id) {
            db.Fail(EIO);
            return false;
        }

        /*
         * Earlier snapshots expire first. No later snapshot can still select this
         * predecessor. A zero predecessor denotes absence before a new creation.
         */
        auto path = key.substr(9, key.size() - 10);
        if (change.Int() > engine.legacy_) {
            Row row;
            if (!db.Read(Data(Table::REVISION, path, change.Int()), row)) {
                db.Fail(EIO);
                return false;
            }
            Drop(engine, path, row, true);
        }
        db.Erase(key);
        return !db.error_ && --limit > 0;
    });
}

/**
 * @brief Erase all owned block references after ruling out live aliases.
 * @param engine Exclusive writer.
 * @param identity Birth revision of the selected file.
 */
void Redact(Engine& engine, Number identity) {
    auto&  db   = engine.db_;
    Number live = 0;
    Data   prefix(Table::IDENTITY, identity);
    db.Scan(prefix, [&](const Row& row) {
        if (row.Key().size() < 19) {
            db.Fail(EIO);
            return false;
        }
        auto path    = std::string(row.Key().substr(9, row.Key().size() - 18));
        auto version = Field(row.Key(), row.Key().size() - 8);
        auto head    = Find(engine, path);
        if (head.mode_ && head.version_ == version) {
            ++live;
        }
        auto info = Find(engine, path, version);
        if (info.identity_ != identity || info.version_ != version) {
            db.Fail(EIO);
            return false;
        }
        DropBlocks(engine, path, version);
        db.Erase(row.Key());
        info.size_ = info.source_ = info.identity_ = info.mode_ = 0;
        info.key_.clear();
        db.Put(Data(Table::REVISION, path, version), Encode(info));
        return true;
    });
    if (live != 0) {
        db.Fail(EBUSY);
    }
}

/**
 * @brief Tombstone retained directory states without breaking snapshot pruning references.
 * @param engine Exclusive writer.
 * @param path Canonical name of the erased subtree.
 */
void RedactDirectories(Engine& engine, const std::string& path) {
    auto& db    = engine.db_;
    auto  erase = [&](const Row& row) {
        auto info = DecodeVersion(db, row.Value());
        if (IsDirectory(info)) {
            info.mode_   = 0;
            info.source_ = 0;
            db.Put(row.Key(), Encode(info));
        }
        return !db.error_;
    };
    db.Scan(Data(Table::REVISION, path), erase);
    Data prefix(Table::REVISION, path + "/");
    db.Scan(View(prefix).substr(0, View(prefix).size() - 1), erase);
}

/**
 * @brief Resolve the latest revision no newer than the selected snapshot.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 * @param version Upper revision bound, kMax for the live state.
 * @return Matching state or a zero-initialized record if absent.
 */
Version Find(Engine& engine, const std::string& path, Number version) {
    STRATA_IO_STAGE(NAME);

    auto& db = engine.db_;
    if (db.error_ || version < 0) {
        return {};
    }
    /*
     * A dependent lookup must observe earlier commands, including a regular
     * file created where a later call expects a directory. Negative lookups
     * for unrelated names can still use the committed cache.
     */
    if (!engine.buffered_.names_.empty() && engine.buffered_.changed_.Contains(path)) {
        engine.ApplyNames();
        if (db.error_) {
            return {};
        }
    }
    Version info;
#ifndef STRATA_NO_CACHE
    if (version == kMax && engine.options_.cache_bytes_ && engine.heads_.Get(path, info)) {
        return info;
    }
    if (version == kMax && !engine.encoded_.empty()) {
        if (auto it = engine.encoded_.find(path); it != engine.encoded_.end()) {
            return it->second.head_;
        }
    }
#endif

    /*
     * A single predecessor seek handles both live and historical reads. Reuse the encoded
     * path prefix to reject a neighbor belonging to another path without a second copy.
     */
    Data probe(Table::REVISION, path, version);
    View key = probe;
    Row  row;
    if (!db.Read(key, row, -1, key.substr(0, key.size() - sizeof(Number)))) {
        return {};
    }
    info = DecodeVersion(db, row.Value());
#ifndef STRATA_NO_CACHE
    if (!db.error_ && version == kMax && engine.options_.cache_bytes_ && path.size() <= 256 &&
        path.starts_with('/')) {
        engine.heads_.Put(path, info);
    }
#endif
    return info;
}

/**
 * @brief Resolve an existing path and reject missing or deleted states.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 * @param version Upper revision bound, kMax for the live state.
 * @return Matching live state.
 */
Version Get(Engine& engine, const std::string& path, Number version) {
    /*
     * Resolve the state before inspecting its type or copying references.
     */
    auto info = Find(engine, path, version);
    if (!info.mode_) {
        engine.db_.Fail(ENOENT);
    }

    return info;
}

/**
 * @brief Resolve one path only at a retained workspace boundary or exact legacy revision.
 * @param engine Locked volume.
 * @param path Canonical absolute path.
 * @param version Public read selector.
 * @return Selected entry with its view identifier, or an empty state on failure.
 */
Version SnapshotEntry(Engine& engine, const std::string& path, Number version) {
    auto& db = engine.db_;
    Row   row;
    if (version <= 0 ||
        (version > engine.legacy_ && !db.Read(Data(Table::SNAPSHOT, version), row))) {
        db.Fail(ENOENT);
        return {};
    }
    auto info = Get(engine, path, version);
    if (version <= engine.legacy_ && info.version_ != version) {
        db.Fail(ENOENT);
        return {};
    }
    info.snapshot_ = version;
    return info;
}

/**
 * @brief Check that a required parent exists and is a directory.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 */
void Directory(Engine& engine, const std::string& path) {
    if (!IsDirectory(Get(engine, path))) {
        engine.db_.Fail(ENOTDIR);
    }
}

/**
 * @brief Enumerate a live or historical subtree in parent-first order.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 * @param version Upper revision bound, kMax for the live state.
 * @return Owned list of absolute paths.
 */
std::vector<std::string> Tree(Engine& engine, const std::string& path, Number version) {
    std::vector<std::string> paths;
    auto                     info = Find(engine, path, version);
    if (!info.mode_) {
        return paths;
    }
    paths.push_back(path);
    if (!IsDirectory(info)) {
        return paths;
    }

    /*
     * Visit a path range. Historical rows are ordered by path then ascending revision.
     */
    auto        live = version == kMax;
    Data        prefix(live ? Table::NAME : Table::REVISION, path == "/" ? path : path + "/");
    std::string previous;
    engine.db_.Scan(View(prefix).substr(0, View(prefix).size() - 1), [&](const Row& row) {
        auto        key    = row.Key();
        std::size_t suffix = live ? 1 : 9;
        if (key.size() <= suffix + 1) {
            engine.db_.Fail(EIO);
            return false;
        }
        auto current = key.substr(1, key.size() - 1 - suffix);
        if (current == path || current == previous) {
            return true;
        }
        if (live) {
            paths.emplace_back(current);
        } else {
            previous = current;
            if (Find(engine, previous, version).mode_) {
                paths.push_back(previous);
            }
        }
        return true;
    });
    return paths;
}

/**
 * @brief Create a path revision and share its unchanged segment references before pruning.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 * @param info Metadata of the referenced state.
 * @param from Source path for shared links, empty for the destination itself.
 * @param captured Unchanged live head captured under the writeback lock, or null to look it up.
 * @param changed Proven difference from the latest snapshot. For a private predecessor,
 * its existing marker must already contribute one to the change count.
 */
void Publish(
    Engine&            engine,
    const std::string& path,
    const Version&     info,
    const std::string& from,
    const Version*     captured,
    bool               changed) {
    STRATA_IO_STAGE(NAME);

    auto& db = engine.db_;
    if (db.error_) {
        return;
    }
    const auto  current = captured ? Version{} : Find(engine, path);
    const auto& old     = captured ? *captured : current;
    auto        regular = info.mode_ && !IsDirectory(info);
    if (regular && info.size_ > engine.options_.max_file_size_) {
        db.Fail(EFBIG);
        return;
    }

    /*
     * Only live paths count toward quotas. Rename can transiently own both names.
     */
    if (path.starts_with('/')) {
        if (old.mode_ && !IsDirectory(old)) {
            --engine.files_;
            engine.bytes_ -= old.size_;
        }
        if (regular) {
            ++engine.files_;
            engine.bytes_ += info.size_;
        }
    }
    Index(
        engine,
        path,
        info.mode_ != 0,
        static_cast<bool>(info.mode_) == static_cast<bool>(old.mode_));
    auto    stamp    = std::chrono::duration_cast<std::chrono::microseconds>(
                           std::chrono::system_clock::now().time_since_epoch())
                           .count();
    auto    identity = regular && !info.identity_ ? engine.seq_ : info.identity_;
    Version head{
        engine.seq_,
        info.size_,
        info.mode_,
        stamp,
        info.source_,
        identity,
        info.key_,
        1,
        old.version_};
    Save(engine, path, head);
    if (identity) {
        db.Put(Data(Table::IDENTITY, identity, path, engine.seq_));
    }

    /*
     * A private same-path update can move links without transiently incrementing
     * and decrementing every segment reference. Protected snapshot links stay shared.
     */
    const bool move = regular && info.size_ && from.empty() && info.version_ == old.version_ &&
                      old.version_ > engine.snapshot_ && old.version_ > engine.legacy_;
    if (regular && info.size_ && info.version_) {
        /*
         * A shrink crossing a whole leaf can leave the last shared segment with
         * the collector. Avoid cloning a large prefix for a small tail edit.
         */
        const auto block = engine.options_.block_size_;
        const auto leaf  = kFanout * engine.options_.page_size_;
        const auto tail  = info.size_ % block;
        const bool split =
            move && engine.options_.reclaim_segments_ && path.starts_with('/') &&
            old.key_.empty() && tail && info.size_ < old.size_ &&
            (tail + leaf - 1) / leaf * leaf < std::min(block, tail + old.size_ - info.size_);
        if (move && !split && old.size_ <= block) {
            /*
             * At most one link can exist. Transfer it directly, including
             * the all-hole case where there is no link to move.
             */
            Row        row;
            const Data key(Table::LINK, path, old.version_, 0);
            if (db.Read(key, row)) {
                db.Put(Data(Table::LINK, path, engine.seq_, 0), row.Value());
                db.Erase(key);
            }
        } else {
            ShareBlocks(
                engine,
                path,
                from.empty() ? path : from,
                info.version_,
                (info.size_ - 1) / block,
                move,
                split);
        }
    }

    /*
     * The first mutation after a snapshot records the old head once, including
     * absence. Later writes in the same workspace only replace private metadata.
     */
    const bool known = changed && captured && engine.snapshot_ &&
                       engine.snapshot_ == engine.baseline_ && !engine.projecting_ &&
                       path.starts_with('/');
    if (known && old.version_ <= engine.snapshot_) {
        db.Put(Data(Table::CHANGE, engine.snapshot_, path), Data(old.version_, 1));
        ++engine.differences_;
        return;
    }
    /*
     * A private predecessor with a proven difference keeps its marker.
     * Retire its links as usual. A possible collision or a return to the
     * saved bytes always takes the normal comparison path.
     */
    if (!known && engine.snapshot_ && !engine.projecting_ && path.starts_with('/') &&
        (!IsDirectory(old) || old.mode_ != info.mode_ || old.identity_ != info.identity_)) {
        engine.comparisons_.push_back(path);
    }
    if (engine.snapshot_ && path.starts_with('/') && old.version_ <= engine.snapshot_) {
        db.Put(Data(Table::CHANGE, engine.snapshot_, path), Data(old.version_));
    } else if (old.version_ > engine.legacy_ || (old.version_ && path.starts_with('@'))) {
        if (old.identity_) {
            db.Erase(Data(Table::IDENTITY, old.identity_, path, old.version_));
            if (old.size_ && !move) {
                if (regular && !info.size_ && engine.options_.reclaim_segments_ &&
                    old.key_.empty() && from.empty() && path.starts_with('/') &&
                    !engine.projecting_) {
                    QueueBlocks(engine, path, old.version_);
                } else {
                    DropBlocks(engine, path, old.version_);
                }
            }
        }
        db.Erase(Data(Table::REVISION, path, old.version_));
    }
}

/**
 * @brief Advance every affected ancestor exactly once in this revision.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 * @param includeRoot False when a later child will publish the root in this transaction.
 */
void Touch(Engine& engine, const std::string& path, bool includeRoot) {
    if (path.starts_with('@') || path == "/") {
        return;
    }

    for (auto parent = Parent(path); includeRoot || parent != "/"; parent = Parent(parent)) {
        auto info = Get(engine, parent);
        if (info.version_ == engine.seq_) {
            break;
        }

        if (!IsDirectory(info)) {
            engine.db_.Fail(ENOTDIR);
            return;
        }
        Publish(engine, parent, {info.version_, 0, info.mode_, 0, 0, info.identity_});

        if (parent == "/") {
            break;
        }
    }
}

/**
 * @brief Publish a deletion or move and retarget descriptors on success.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 * @param destination New name or empty to delete.
 */
void Replace(Engine& engine, const std::string& path, const std::string& destination) {
    /*
     * Descriptor paths change only after COMMIT. Replaced open files survive as
     * private objects, shared by all descriptors that referenced the old name.
     */
    auto pending = engine.handles_;
    engine.Change(
        [&] {
            /*
             * Start with the old destination tree and subtract each replacement as it arrives.
             */
            auto                  previous = Tree(engine, destination.empty() ? path : destination);
            std::set<std::string> removed(previous.begin(), previous.end());
            std::set<std::string> pinned;
            for (const auto fd : pending.Active()) {
                auto& handle = *pending.Find(fd);
                /*
                 * All handles to the same unlinked name must share one detached object.
                 */
                auto old = handle.path_;
                if (removed.contains(old)) {
                    handle.path_ = "@" + std::to_string(engine.seq_) + old;

                    if (pinned.insert(old).second) {
                        Publish(engine, handle.path_, Get(engine, old), old);
                    }
                } else if (!destination.empty() && (old == path || old.starts_with(path + "/"))) {
                    handle.path_ = destination + old.substr(path.size());
                }
            }

            if (!destination.empty()) {
                for (const auto& entry : Tree(engine, path)) {
                    /*
                     * Translate only the subtree prefix, preserving each relative descendant name.
                     */
                    auto target  = Clean(engine.db_, destination + entry.substr(path.size()));
                    auto info    = Get(engine, entry);
                    info.source_ = info.version_;
                    Publish(engine, target, info, entry);
                    removed.erase(target);

                    Publish(engine, entry, {});
                }

                Touch(engine, destination);
            }

            for (const auto& entry : removed) {
                Publish(engine, entry, {});
            }

            Touch(engine, path);
        },
        true);
    if (!engine.db_.error_) {
        std::swap(engine.handles_, pending);
#ifndef STRATA_NO_CACHE
        engine.open_index_.Rebuild(engine);
#endif
    }
}

}
