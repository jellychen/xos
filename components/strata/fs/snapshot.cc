/**
 * @file snapshot.cc
 * @brief Read-only historical views and versioned inode operations.
 */

#include "volume.h"

#include "branches.h"
#include "engine.h"
#include "history.h"
#include "io.h"
#include "links.h"
#include "pages.h"

#include <algorithm>
#include <chrono>
#include <cstring>

namespace XOS::Strata {

using namespace Detail;

/**
 * @brief Decode both original label-only markers and extended markers with a description.
 * @param db Database receiving format errors.
 * @param row Borrowed snapshot record.
 * @return Decoded immutable metadata, empty on error.
 */
Snapshot Detail::DecodeSnapshot(Database& db, const Row& row) {
    auto value = row.Value();
    if (row.Key().size() != 9 || value.size() < 9 || value.back()) {
        db.Fail(EIO);
        return {};
    }
    auto label = value.substr(8);
    auto end   = label.find('\0');
    if (end > 255) {
        db.Fail(EIO);
        return {};
    }
    auto message = label.substr(end + 1);
    if (!message.empty()) {
        message.remove_suffix(1);
        if (message.size() > kSnapshotMessageBytes || message.find('\0') != message.npos) {
            db.Fail(EIO);
            return {};
        }
    }
    return {
        Field(row.Key(), 1), row.Int(), std::string(label.substr(0, end)), std::string(message)};
}

/**
 * @brief Copy historical bytes without consulting the current image or descriptor cache.
 * @param engine Locked immutable view.
 * @param name Canonical path.
 * @param info Resolved regular file with an exact revision.
 * @param buffer Destination for count bytes or null for an empty transfer.
 * @param count Maximum transfer length.
 * @param offset Validated nonnegative starting position.
 * @return Transferred count or minus one on storage failure.
 */
Number Detail::CopyHistorical(
    Engine&            engine,
    const std::string& name,
    const Version&     info,
    void*              buffer,
    std::size_t        count,
    Number             offset) {
    auto length   = std::min<std::size_t>(count, std::max<Number>(0, info.size_ - offset));
    auto pageSize = engine.options_.page_size_;

    /*
     * Historical reads deliberately bypass mutable live image and cursor state.
     */
    for (std::size_t done = 0; done < length;) {
        auto position = offset + static_cast<Number>(done);
        auto start    = static_cast<std::size_t>(position % pageSize);
        auto bytes    = Load(engine, name, info.version_, position / pageSize, info.key_);
        if (engine.db_.error_) {
            return -1;
        }
        auto amount = std::min<std::size_t>(length - done, pageSize - start);
        auto data   = static_cast<unsigned char*>(buffer) + done;
        auto prefix = bytes.size() > start ? std::min(amount, bytes.size() - start) : 0;
        if (prefix) {
            std::memcpy(data, bytes.data() + start, prefix);
        }
        if (prefix < amount) {
            std::memset(data + prefix, 0, amount - prefix);
        }
        done += amount;
    }
    return static_cast<Number>(length);
}

namespace {

/**
 * @brief Check a maintained difference count or the root of a never-versioned volume.
 * @param engine Locked volume with pending writes already published.
 * @return True if a new snapshot would expose a different workspace.
 */
bool Changed(Engine& engine) {
    if (engine.snapshot_) {
        return engine.differences_ != 0;
    }
    Data root(Table::CHILD, "/");
    Row  row;
    return (engine.db_.Read(root, row, 1) && row.Key().starts_with(View(root))) ||
           Find(engine, "/").mode_ != (kDirectory | 0755);
}

}

/**
 * @brief Resolve the current path of an open description after rename.
 * @param fd Open volume descriptor.
 * @param path Receives the absolute path.
 * @return Zero on success, minus one for a detached or invalid handle.
 */
int Volume::Path(int fd, std::string& path) const {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    return engine_->Run([&] {
        auto* handle = Lookup(*engine_, fd);
        if (!handle) {
            return -1;
        }
        if (handle->path_.starts_with('@')) {
            return engine_->db_.Fail(ENOENT);
        }
        path = handle->path_;
        return 0;
    });
}

/**
 * @brief Publish new permission bits without changing any data block.
 * @param path Absolute path.
 * @param mode Nine Unix permission bits.
 * @return Zero on success or minus one with errno.
 */
int Volume::Chmod(const std::string& path, int mode) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    return engine.Run([&] {
        auto name = Clean(engine.db_, path);
        auto info = Get(engine, name);
        if (engine.db_.error_) {
            return -1;
        }
        info.mode_   = (info.mode_ & ~0777) | (mode & 0777);
        info.source_ = 0;
        engine.Change([&] {
            Publish(engine, name, info);
            Touch(engine, name);
        });
        return 0;
    });
}

/**
 * @brief Pin the complete workspace in one committed transaction.
 * @param version Receives the workspace identifier only after success.
 * @param label Optional display name up to 255 bytes with no embedded NUL.
 * @param message Optional description up to 8192 bytes without embedded NULs.
 * @return Zero on success, or -1 with errno set. Unchanged views return EALREADY.
 */
int Volume::CreateSnapshot(
    std::int64_t&      version,
    const std::string& label,
    const std::string& message) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    return engine.ViewCall([&] {
#ifdef STRATA_NO_HISTORY
        return engine.db_.Fail(ENOTSUP);
#endif
        if (engine.batch_ || label.size() > 255 || label.find('\0') != label.npos ||
            message.size() > kSnapshotMessageBytes || message.find('\0') != message.npos) {
            return engine.db_.Fail(engine.batch_ ? EBUSY : EINVAL);
        }

        /*
         * Reject identical content before allocating an ID or pruning old views.
         * A restored baseline survives reopening until a new snapshot supersedes it.
         */
        auto& db = engine.db_;
        engine.FlushMetadata();
        if (db.error_ || !Changed(engine)) {
            return db.Fail(EALREADY);
        }

        /*
         * Publish only a fixed number of index entries. Expired block edges stay
         * private until collection. No namespace walk is needed at this boundary.
         */
        engine.Change([&] {
            const auto active = engine.branched_ ? ActiveBranch(engine) : std::string{};
            Branch     branch;
            if (!active.empty() && !ReadBranch(engine, active, branch)) {
                return;
            }
            Capture(engine, label, message, 0, branch.node_);
            if (!active.empty()) {
                Advance(engine, branch, engine.snapshot_);
            }
            PruneSnapshots(engine, engine.options_.retention_);
        });
        if (!engine.db_.error_) {
            version = engine.snapshot_;
        }
        return 0;
    });
}

/**
 * @brief Test for unsaved edits using the same baseline as snapshot creation.
 * @param changed Receives the result only on success. No version is created or pruned.
 * @return Zero on success or minus one with errno on failure.
 */
int Volume::HasChanges(bool& changed) const {
    std::int64_t baseline = 0;
    return GetVersionState(changed, baseline);
}

/**
 * @brief Read the working tree cursor and edit state under one engine lock.
 * @param changed Receives whether saving would create a version.
 * @param baseline Receives the checked-out version, zero before the first save.
 * @return Zero on success or minus one with errno.
 */
int Volume::GetVersionState(bool& changed, std::int64_t& baseline) const {
    std::int64_t differences = 0;
    return GetVersionState(changed, baseline, differences);
}

/**
 * @brief Read all three live indicators under the same view lock.
 * @param changed True when the current checkout has unsaved edits.
 * @param baseline Latest selected snapshot, zero if absent.
 * @param differences Net path count, unknown before the first snapshot.
 * @return Zero on success or minus one with errno.
 */
int Volume::GetVersionState(bool& changed, std::int64_t& baseline, std::int64_t& differences)
    const {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    return engine.ViewCall([&] {
#ifdef STRATA_NO_HISTORY
        return engine.db_.Fail(ENOTSUP);
#else
        if (engine.batch_) {
            return engine.db_.Fail(EBUSY);
        }
        engine.FlushMetadata();
        if (engine.db_.error_) {
            return -1;
        }
        const bool pending = Changed(engine);
        if (engine.db_.error_) {
            return -1;
        }
        changed     = pending;
        baseline    = engine.baseline_;
        differences = baseline ? engine.differences_ : -1;
        return 0;
#endif
    });
}

/**
 * @brief Enumerate retained workspace snapshots, newest first.
 * @param snapshots Receives identifiers, timestamps and labels.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::Snapshots(std::vector<Snapshot>& snapshots) const {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    if (GetExitState() != ExitState::CLOSING && engine_->catalog_.Read(snapshots)) {
        return 0;
    }
    auto& db = engine_->db_;
    return engine_->ViewCall(
        [&] {
#ifdef STRATA_NO_HISTORY
            return db.Fail(ENOTSUP);
#endif
            snapshots.clear();
            db.Scan(Data(Table::SNAPSHOT), [&](const Row& row) {
                snapshots.push_back(DecodeSnapshot(db, row));
                return !db.error_;
            });
            std::reverse(snapshots.begin(), snapshots.end());
            if (db.error_ || static_cast<Number>(snapshots.size()) != engine_->snapshot_count_) {
                return db.Fail(EIO);
            }
            engine_->catalog_.Publish(snapshots);
            return 0;
        },
        true);
}

/**
 * @brief Decode retained versions and their actual edges without modifying the fast label cache.
 * @param snapshots Newest-first public snapshot markers.
 * @param parents Parallel pairs of graph node identifiers, possibly outside retention.
 * @return Zero on success or minus one on a failed read or malformed marker.
 */
int Volume::SnapshotGraph(
    std::vector<Snapshot>&                              snapshots,
    std::vector<std::pair<std::int64_t, std::int64_t>>& parents) const {
    snapshots.clear();
    parents.clear();
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& db = engine_->db_;
    return engine_->ViewCall(
        [&] {
#ifdef STRATA_NO_HISTORY
            return db.Fail(ENOTSUP);
#else
            // Legacy volumes may have a prefix of markers written before graph support.
            Row        edge;
            const Data prefix(Table::PARENTS);
            const bool linked = db.Read(prefix, edge, 1, prefix);
            if (db.error_ || (linked && (edge.Key().size() != 9 || Field(edge.Key(), 1) <= 0))) {
                return db.Fail(EIO);
            }
            const auto first = linked ? Field(edge.Key(), 1) : 0;
            db.Scan(Data(Table::SNAPSHOT), [&](const Row& row) {
                auto item = DecodeSnapshot(db, row);
                if (db.error_) {
                    return false;
                }
                if (first && item.version_ >= first) {
                    if (!db.Read(Data(Table::PARENTS, item.version_), edge) ||
                        edge.Value().size() == 32 || !ValidParents(item.version_, edge)) {
                        db.Fail(EIO);
                        return false;
                    }
                    parents.emplace_back(edge.Int(), edge.Int(1));
                } else {
                    parents.emplace_back(0, 0);
                }
                snapshots.push_back(std::move(item));
                return true;
            });
            if (db.error_ || static_cast<Number>(snapshots.size()) != engine_->snapshot_count_) {
                snapshots.clear();
                parents.clear();
                return db.Fail(EIO);
            }
            std::reverse(snapshots.begin(), snapshots.end());
            std::reverse(parents.begin(), parents.end());
            return 0;
#endif
        },
        true);
}

/**
 * @brief Restore the entire workspace while retaining newer snapshots for forward rollback.
 * @param version Exact workspace snapshot identifier.
 * @return Zero on success, or -1 with errno set. Cannot run inside a batch.
 */
int Volume::Rollback(std::int64_t version) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    auto& db     = engine.db_;
    return engine.ViewCall([&] {
#ifdef STRATA_NO_HISTORY
        return db.Fail(ENOTSUP);
#endif
        Row marker;
        if (engine.batch_) {
            return db.Fail(EBUSY);
        }
        if (version <= 0 || !db.Read(Data(Table::SNAPSHOT, version), marker)) {
            return db.Fail(ENOENT);
        }

        /*
         * The selector and change count commit together. Reads can use this
         * boundary immediately, even after a crash or another checkout.
         */
        engine.Change([&] {
            if (engine.branched_) {
                const auto active = ActiveBranch(engine);
                Branch     branch;
                if (!active.empty() && ReadBranch(engine, active, branch) &&
                    branch.head_ != version) {
                    db.Put(Data(Table::ACTIVE), Data(""));
                }
            }
            engine.baseline_    = version;
            engine.differences_ = 0;
            engine.selected_.store(true, std::memory_order_release);
        });
        if (!db.error_) {
            engine.oldest_view_ = std::min(engine.oldest_view_, version);
        }
        return 0;
    });
}

/**
 * @brief List snapshots containing this path, followed by any imported read-only history.
 * @param path Absolute path within the volume.
 * @param versions Receives newest states first. Pass snapshot_ to historical read calls.
 * @return Zero on success, or -1 with errno set.
 */
int Volume::History(const std::string& path, std::vector<Version>& versions) const {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    auto& db     = engine.db_;
    return engine.ViewCall([&] {
#ifdef STRATA_NO_HISTORY
        return db.Fail(ENOTSUP);
#endif
        auto name = Clean(db, path);
        versions.clear();
        if (engine.legacy_) {
            db.Scan(Data(Table::REVISION, name), [&](const Row& row) {
                auto info = DecodeVersion(db, row.Value());
                if (info.version_ > engine.legacy_) {
                    return false;
                }
                info.snapshot_ = info.version_;
                versions.push_back(std::move(info));
                return true;
            });
        }

        /*
         * Unchanged files can be visible at multiple snapshots with one physical mapping.
         */
        db.Scan(Data(Table::SNAPSHOT), [&](const Row& row) {
            auto id   = Field(row.Key(), 1);
            auto info = Find(engine, name, id);
            if (info.mode_) {
                info.snapshot_ = id;
                versions.push_back(std::move(info));
            }
            return !db.error_;
        });
        std::reverse(versions.begin(), versions.end());
        return versions.empty() ? db.Fail(ENOENT) : 0;
    });
}

/**
 * @brief Enumerate retained views of one file identity across path changes.
 * @param path Absolute live path or the last known name of a deleted file.
 * @param versions Receives newest-first historical names and metadata.
 * @return Zero on success, or minus one with errno set.
 */
int Volume::FileHistory(const std::string& path, std::vector<FileVersion>& versions) const {
    return FileHistory(path, 0, versions);
}

/**
 * @brief Resolve an identity once under the same lock used to walk the snapshot catalog.
 * @param path Name inside the selected snapshot, or the current name for zero.
 * @param version Retained snapshot identifier, or zero for the live or last known file.
 * @param versions Receives newest-first retained locations of this file only.
 * @return Zero on success or minus one with errno on failure.
 */
int Volume::FileHistory(
    const std::string&        path,
    std::int64_t              version,
    std::vector<FileVersion>& versions) const {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    auto& db     = engine.db_;
    return engine.ViewCall(
        [&] {
#ifdef STRATA_NO_HISTORY
            return db.Fail(ENOTSUP);
#endif
            versions.clear();
            if (version < 0) {
                return db.Fail(EINVAL);
            }
            auto name     = Clean(db, path);
            auto selected = version ? SnapshotEntry(engine, name, version)
                                    : Find(engine, name, engine.Boundary());
            if (db.error_) {
                return -1;
            }
            if (IsDirectory(selected)) {
                return db.Fail(EISDIR);
            }
            if (!version && !selected.mode_) {
                /*
                 * Resolve a deleted name to its most recent retained regular identity.
                 */
                db.Scan(Data(Table::REVISION, name), [&](const Row& row) {
                    auto info = DecodeVersion(db, row.Value());
                    if (info.mode_ && !IsDirectory(info)) {
                        selected = std::move(info);
                    }
                    return !db.error_;
                });
            }
            if (!selected.identity_) {
                return db.Fail(ENOENT);
            }

            /*
             * Only visit aliases of this identity. Recreating the same basename must
             * never join two unrelated files into one history.
             */
            std::set<std::string> aliases;
            db.Scan(Data(Table::IDENTITY, selected.identity_), [&](const Row& row) {
                if (row.Key().size() < 19) {
                    db.Fail(EIO);
                    return false;
                }
                auto alias = row.Key().substr(9, row.Key().size() - 18);
                if (!alias.starts_with('/')) {
                    return true;
                }
                auto it       = aliases.emplace(alias).first;
                auto revision = Field(row.Key(), row.Key().size() - 8);
                if (revision <= engine.legacy_) {
                    auto info = Find(engine, *it, revision);
                    if (info.identity_ != selected.identity_ || info.version_ != revision) {
                        db.Fail(EIO);
                        return false;
                    }
                    info.snapshot_ = revision;
                    versions.push_back({
                        *it, std::move(info), {revision, 0, {}, {}}
                    });
                }
                return !db.error_;
            });
            db.Scan(Data(Table::SNAPSHOT), [&](const Row& row) {
                auto id = Field(row.Key(), 1);
                for (const auto& alias : aliases) {
                    auto info = Find(engine, alias, id);
                    if (info.mode_ && info.identity_ == selected.identity_) {
                        info.snapshot_ = id;
                        versions.push_back({alias, std::move(info), DecodeSnapshot(db, row)});
                        break;
                    }
                }
                return !db.error_;
            });
            std::sort(
                versions.begin(), versions.end(), [](const FileVersion& a, const FileVersion& b) {
                    return a.info_.snapshot_ > b.info_.snapshot_;
                });
            return versions.empty() ? db.Fail(ENOENT) : 0;
        },
        version != 0);
}

/**
 * @brief Read an exact retained revision without changing the live head.
 * @param path Absolute path.
 * @param version Workspace snapshot identifier or exact legacy revision.
 * @param info Receives the historical metadata.
 * @return Zero on success or minus one with errno.
 */
int Volume::StatVersion(const std::string& path, std::int64_t version, Version& info) const {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    return engine_->ViewCall(
        [&] {
#ifdef STRATA_NO_HISTORY
            return engine_->db_.Fail(ENOTSUP);
#endif
            info = SnapshotEntry(*engine_, Clean(engine_->db_, path), version);
            return 0;
        },
        true);
}

/**
 * @brief Resolve and copy an entire immutable file in one volume operation.
 * @param path Absolute path inside the chosen snapshot.
 * @param version Retained snapshot or exact legacy revision.
 * @param bytes Caller-owned destination, empty on any error.
 * @param limit Maximum accepted logical length in bytes.
 * @return Zero on success or minus one with errno set.
 */
int Volume::ReadFileVersion(
    const std::string&          path,
    std::int64_t                version,
    std::vector<unsigned char>& bytes,
    std::size_t                 limit) const {
    bytes.clear();
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto&      engine = *engine_;
    const auto result = engine.ViewCall(
        [&] {
#ifdef STRATA_NO_HISTORY
            return engine.db_.Fail(ENOTSUP);
#endif
            const auto name = Clean(engine.db_, path);
            const auto info = SnapshotEntry(engine, name, version);
            if (engine.db_.error_) {
                return -1;
            }
            if (IsDirectory(info)) {
                return engine.db_.Fail(EISDIR);
            }
            if (static_cast<std::uint64_t>(info.size_) > std::min(limit, bytes.max_size())) {
                return engine.db_.Fail(EFBIG);
            }

            /*
             * Retention cannot change between the lookup and the last page.
             * Validate the length even for an empty file.
             */
            bytes.resize(static_cast<std::size_t>(info.size_));
            if (CopyHistorical(engine, name, info, bytes.data(), bytes.size(), 0) != info.size_) {
                return engine.db_.Fail(EIO);
            }
            return 0;
        },
        true);
    if (result < 0) {
        bytes.clear();
        return -1;
    }
    return 0;
}

/**
 * @brief Read a sparse historical range without materializing a whole file or switching versions.
 * @param path Absolute path.
 * @param version Workspace snapshot identifier or exact legacy revision.
 * @param buffer Destination for count bytes or null for an empty request.
 * @param count Requested number of bytes.
 * @param offset Nonnegative file offset.
 * @return Transferred bytes or minus one with errno.
 */
std::int64_t Volume::PreadVersion(
    const std::string& path,
    std::int64_t       version,
    void*              buffer,
    std::size_t        count,
    std::int64_t       offset) const {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    return engine.ViewCall(
        [&]() -> Number {
#ifdef STRATA_NO_HISTORY
            return engine.db_.Fail(ENOTSUP);
#endif
            if (offset < 0) {
                return engine.db_.Fail(EINVAL);
            }
            if (count && !buffer) {
                return engine.db_.Fail(EFAULT);
            }
            auto name = Clean(engine.db_, path);
            auto info = SnapshotEntry(engine, name, version);
            if (!info.mode_) {
                return engine.db_.Fail(ENOENT);
            }
            if (IsDirectory(info)) {
                return engine.db_.Fail(EISDIR);
            }
            return CopyHistorical(engine, name, info, buffer, count, offset);
        },
        true);
}

/**
 * @brief Enumerate direct children visible at a directory revision.
 * @param path Directory path.
 * @param version Workspace snapshot identifier or exact legacy revision.
 * @param names Output basenames in byte order.
 * @return Zero on success or minus one with errno.
 */
int Volume::ReaddirVersion(
    const std::string&        path,
    std::int64_t              version,
    std::vector<std::string>& names) const {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    return engine_->ViewCall(
        [&] {
#ifdef STRATA_NO_HISTORY
            return engine_->db_.Fail(ENOTSUP);
#endif
            auto name = Clean(engine_->db_, path);
            auto info = SnapshotEntry(*engine_, name, version);
            if (!info.mode_) {
                return engine_->db_.Fail(ENOENT);
            }
            if (!IsDirectory(info)) {
                return engine_->db_.Fail(ENOTDIR);
            }
            names.clear();
            /*
             * Revision keys sort by path, then by increasing revision. Keep
             * the last visible direct child in each group. Descendants need
             * neither a predecessor lookup nor a temporary path allocation.
             */
            const Data  prefix(Table::REVISION, name == "/" ? name : name + "/");
            const auto  range = View(prefix).substr(0, View(prefix).size() - 1);
            std::string previous;
            bool        visible = false;
            engine_->db_.Scan(range, [&](const Row& row) {
                const auto key = row.Key();
                if (key.size() < range.size() + 9 || key[key.size() - 9]) {
                    engine_->db_.Fail(EIO);
                    return false;
                }
                const auto child = key.substr(range.size(), key.size() - range.size() - 9);
                if (child.empty() || child.find('/') != child.npos ||
                    Field(key, key.size() - 8) > version) {
                    return true;
                }
                if (previous != child) {
                    if (visible) {
                        names.emplace_back(previous);
                    }
                    previous = child;
                }
                visible = DecodeVersion(engine_->db_, row.Value()).mode_ != 0;
                return !engine_->db_.error_;
            });
            if (visible && !engine_->db_.error_) {
                names.emplace_back(previous);
            }
            return 0;
        },
        true);
}

/**
 * @brief Group retained file revisions by a single logical block number.
 * @param path Absolute regular file path.
 * @param slot Zero-based block number.
 * @param blocks Allocated states newest first. Shared states have the same birth revision.
 * @return Zero on success or minus one with errno.
 */
int Volume::BlockHistory(const std::string& path, std::int64_t slot, std::vector<Block>& blocks)
    const {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& db = engine_->db_;
    return engine_->ViewCall([&] {
#ifdef STRATA_NO_HISTORY
        return db.Fail(ENOTSUP);
#endif
        if (slot < 0) {
            return db.Fail(EINVAL);
        }
        auto name = Clean(db, path);
        blocks.clear();
        std::vector<Version> versions;
        if (History(name, versions) < 0) {
            return -1;
        }
        for (const auto& revision : versions) {
            Row link;
            if (db.Read(Data(Table::LINK, name, revision.version_, slot), link)) {
                Row segment;
                if (!db.Need(Data(Table::SEGMENT, link.Int()), segment, 16)) {
                    return -1;
                }
                blocks.push_back({slot, segment.Int(1), revision.snapshot_});
            }
        }
        if (blocks.empty()) {
            return db.Fail(ENOENT);
        }
        return 0;
    });
}

}
