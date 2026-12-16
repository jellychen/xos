/**
 * @file doctor-scan.cc
 * @brief Validate private LOG views, including historical payloads and deferred ownership.
 */

#include "doctor-scan.h"

#include "branches.h"
#include "container.h"
#include "history.h"
#include "links.h"
#include "metadata/format.h"
#include "workspace-file.h"
#include "../platform/storage.h"

#include <algorithm>
#include <chrono>
#include <set>

namespace XOS::Strata::Detail {

using Dev::DoctorPhase;

/**
 * @brief Install an optional probe only on this worker's private databases.
 * @param owner Joining Doctor.
 */
DoctorScan::DoctorScan(Dev::Doctor& owner) : owner_(owner), report_(owner.report_) {
    inspection_.repair_  = owner.mode_ == Dev::DoctorMode::RECOVER;
    inspection_.full_    = owner.file_.empty();
    inspection_.context_ = this;
    inspection_.report_  = &report_;
    inspection_.step_ = [](void* context) { return static_cast<DoctorScan*>(context)->Progress(); };
}

/**
 * @brief Copy storage counters only at event delivery and completion.
 */
void DoctorScan::Update() noexcept {
    report_.pages_            = inspection_.pages_;
    report_.damaged_roots_    = inspection_.damaged_;
    report_.repaired_roots_   = inspection_.repaired_;
    report_.wal_transactions_ = inspection_.transactions_;
}

/**
 * @brief Poll cancellation on every page or record while reducing callback overhead.
 * @param force Notify immediately at phase boundaries.
 * @return False when the current pass must stop.
 */
bool DoctorScan::Progress(bool force) {
    if (owner_.cancelled_.load(std::memory_order_acquire)) {
        return false;
    }
    if (force || ++ticks_ >= 256 || report_.completed_bytes_ - notified_ >= (1 << 20)) {
        Update();
        notified_ = report_.completed_bytes_;
        ticks_    = 0;
        return owner_.Notify(Dev::DoctorEvent::PROGRESS);
    }
    return true;
}

/**
 * @brief Start a new progress interval without discarding cumulative counters.
 * @param phase Operation about to begin.
 * @param bytes Known byte count or zero when progress is record based.
 * @return True if work may proceed.
 */
bool DoctorScan::Phase(DoctorPhase phase, Number bytes) {
    report_.phase_           = phase;
    report_.completed_bytes_ = 0;
    report_.total_bytes_     = bytes;
    return Progress(true);
}

/**
 * @brief Check for an ordinary existing input. Native open also forbids creation.
 * @return Zero on completion or the worker's first positive errno.
 */
int DoctorScan::Execute() {
    if (!Phase(DoctorPhase::OPEN)) {
        return ECANCELED;
    }
    std::error_code error;
    const auto      type = std::filesystem::status(owner_.path_, error);
    if (error) {
        return error.default_error_condition().value();
    }
    if (!std::filesystem::is_regular_file(type)) {
        return EINVAL;
    }
    const int result = owner_.directory_ ? Directory() : Workspace(nullptr);

    /*
     * A repair may have reached a barrier just before a later failure. Report
     * the completed repair even when there is no subsequent progress event.
     */
    Update();
    return result;
}

/**
 * @brief Open each workspace under the same exclusive host lock without starting GC.
 * @return Zero or the first integrity, cancellation or native I/O error.
 */
int DoctorScan::Directory() {
#ifdef STRATA_NO_METADATA
    return ENOTSUP;
#else
    WorkspaceCatalog catalog;
    auto&            db = catalog.db_;
    db.inspection_      = &inspection_;
    if (const int error = catalog.Open(owner_.path_, 0, Options::min_metadata_bytes_, 0)) {
        return error;
    }

    /*
     * Never allocate a new stream or enroll it in the scheduler. The catalog
     * outlives the stack adapter, which outlives every read by its private engine.
     */
    const auto child = [&](const std::string& name, Number id) -> int {
        report_.workspace_ = name;
        if (!Phase(DoctorPhase::OPEN)) {
            return ECANCELED;
        }
        Row length;
        if (!db.Need(Data(Table::WORKSPACE_LENGTH, id), length, 8) ||
            length.Int() < 2 * Metadata::kSector || length.Int() > kCapacity) {
            return db.error_ ? db.error_ : EIO;
        }
        WorkspaceFile stream(catalog, id, length.Int());
        return Workspace(&stream.base_);
    };
    if (!owner_.file_.empty()) {
        Number id = 0;
        if (const int error = catalog.Find(owner_.workspace_, id)) {
            return error;
        }
        return child(owner_.workspace_, id);
    }
    if (!Phase(DoctorPhase::METADATA)) {
        return ECANCELED;
    }

    /*
     * Resolve names before opening any child in repair mode. A physical
     * alias or a free/live overlap must never be accepted as a repair target.
     */
    std::set<Number> ids;
    Walk(db, Table::WORKSPACE, [&](const Row& row) {
        const auto key = row.Key();
        if (key.size() < 3 || key.back() || row.Value().size() != 8) {
            return false;
        }
        Number id = 0;
        return !catalog.Find(std::string(key.substr(1, key.size() - 2)), id) && id == row.Int() &&
               ids.insert(id).second;
    });
    std::size_t lengths = 0, roots = 0;
    Walk(db, Table::WORKSPACE_LENGTH, [&](const Row& row) {
        ++lengths;
        return row.Key().size() == 9 && ids.contains(Field(row.Key(), 1)) &&
               row.Value().size() == 8 && row.Int() >= 2 * Metadata::kSector &&
               row.Int() <= kCapacity;
    });
    Walk(db, Table::WORKSPACE_ROOT, [&](const Row& row) {
        ++roots;
        return row.Key().size() == 17 && ids.contains(Field(row.Key(), 1)) &&
               (Field(row.Key(), 9) == 0 || Field(row.Key(), 9) == 1) &&
               row.Value().size() == Metadata::kSector;
    });
    if (db.error_ || lengths != ids.size() || roots != (catalog.joint_ ? 2 * lengths : 0)) {
        return db.error_ ? db.error_ : EIO;
    }
    if (const auto error = Blocks(catalog)) {
        return error;
    }
    if (inspection_.repair_) {
        if (!Phase(DoctorPhase::REPAIR)) {
            return ECANCELED;
        }
        if (const auto error = db.CommitRecovery()) {
            return error;
        }
    }
    int result = 0;
    db.Scan(Data(Table::WORKSPACE), [&](const Row& row) {
        result = child(std::string(row.Key().substr(1, row.Key().size() - 2)), row.Int());
        return !result;
    });
    return result ? result : db.error_;
#endif
}

/**
 * @brief Require one and only one owner or free marker for each physical extent.
 * @param catalog Locked workspace directory.
 * @return Zero or a positive errno.
 */
int DoctorScan::Blocks(WorkspaceCatalog& catalog) {
    if (!Phase(DoctorPhase::GARBAGE)) {
        return ECANCELED;
    }
    auto& db = catalog.db_;

    /*
     * Limit scratch to eight MiB even for a petabyte host. Each pass checks
     * one 64 TiB range. Inspect empty catalogs once to reject dangling rows.
     */
    constexpr Number kRange = 1LL << 26;
    for (Number base = 0; base <= catalog.blocks_ && !db.error_; base += kRange) {
        const auto        count = std::min(kRange, catalog.blocks_ - base);
        std::vector<bool> seen(count);
        Number            owned = 0;
        const auto        claim = [&](Number block, bool free) {
            if (block <= 0 || block > catalog.blocks_) {
                return false;
            }
            if (block <= base || block > base + count) {
                return true;
            }
            const auto index = block - 1 - base;
            if (seen[index]) {
                return false;
            }
            seen[index] = true;
            ++owned;
            report_.free_blocks_ += free;
            return true;
        };
        Row length;
        Walk(db, Table::WORKSPACE_BLOCK, [&](const Row& row) {
            const auto index = Field(row.Key(), 9);
            return row.Key().size() == 17 && row.Value().size() == 8 && index >= 0 &&
                   db.Need(Data(Table::WORKSPACE_LENGTH, Field(row.Key(), 1)), length, 8) &&
                   index <= (length.Int() - 1) / catalog.extent_ && claim(row.Int(), false);
        });
        Walk(db, Table::WORKSPACE_FREE, [&](const Row& row) {
            return row.Key().size() == 9 && row.Value().empty() && claim(Field(row.Key(), 1), true);
        });
        if (owned != count) {
            db.Fail(EIO);
        }
        if (base + count == catalog.blocks_) {
            break;
        }
    }
    return db.error_;
}

/**
 * @brief Validate an independent workspace without applying ordinary open-time maintenance.
 * @param stream Catalog adapter or null for a standalone file.
 * @return Zero or a positive errno.
 */
int DoctorScan::Workspace(sqlite3_file* stream) {
    Volume volume;
    if (!volume.engine_) {
        return ENOMEM;
    }
    auto&   engine = *volume.engine_;
    Options options;
    options.metadata_backend_      = MetadataBackend::LOG;
    options.metadata_memory_bytes_ = Options::min_metadata_bytes_;
    options.gc_interval_ms_        = 0;
    options.mapped_read_bytes_     = 0;
    engine.db_.inspection_         = &inspection_;
    engine.Init(owner_.path_, options, stream);
    int result = engine.db_.error_;
    if (!result && !engine.db_.IsOpen()) {
        result = EIO;
    }
    if (!result && !owner_.file_.empty()) {
        result = Export(volume);
    } else if (!result) {
        result = MetadataRows(engine);
        if (!result) {
            if (!Phase(DoctorPhase::CONTENT, engine.tail_)) {
                result = ECANCELED;
            } else if (volume.VerifyStorage() < 0) {
                result = errno;
            } else if (!Progress(true)) {
                result = ECANCELED;
            }
        }
        if (!result || (result == ENOTSUP && report_.protected_payloads_)) {
            engine.db_.error_ = 0;
            const auto error  = Garbage(engine);
            if (error) {
                result = error;
            }
        }
    }
    if (!result && inspection_.repair_) {
        result = Phase(DoctorPhase::REPAIR) ? engine.db_.CommitRecovery() : ECANCELED;
    }

    /*
     * Avoid the normal destructor's writeback path on every exit, including
     * a cancellation after opening a recoverable, unsealed WAL.
     */
    engine.db_.Close();
    if (!result) {
        ++report_.workspaces_;
    }
    return result;
}

/**
 * @brief Validate the version graph without materializing a checkout or rebuilding its indexes.
 * @param engine Private recovered workspace.
 * @return Zero or a positive errno.
 */
int DoctorScan::MetadataRows(Engine& engine) {
    if (!Phase(DoctorPhase::METADATA)) {
        return ECANCELED;
    }
    auto&  db = engine.db_;
    Row    target;
    Number snapshots = 0, newest = 0;

    /*
     * Before branching, retention may discard an initial prefix of parent
     * records. Older formats may have no edges at all. Within the recorded
     * suffix a retained marker must have its own graph node.
     */
    const Data parents(Table::PARENTS);
    const auto first = db.Read(parents, target, 1, parents) ? Field(target.Key(), 1) : 0;
    Walk(db, Table::SNAPSHOT, [&](const Row& row) {
        const auto marker = DecodeSnapshot(db, row);
        if (marker.version_ <= newest || marker.version_ > engine.seq_ ||
            (first && marker.version_ >= first &&
             (!db.Read(Data(Table::PARENTS, marker.version_), target) ||
              (target.Value().size() != 16 && target.Value().size() != 24)))) {
            return false;
        }
        newest = marker.version_;
        ++report_.snapshots_;
        ++snapshots;
        return true;
    });
    if (snapshots != engine.snapshot_count_ || newest != engine.snapshot_) {
        db.Fail(EIO);
    }
    Walk(db, Table::BRANCH, [&](const Row& row) {
        const auto key = row.Key();
        Branch     branch;
        if (!engine.branched_ || key.size() < 3 || key.back() ||
            !ReadBranch(engine, key.substr(1, key.size() - 2), branch)) {
            return false;
        }
        const auto owner = branch.generation_;
        return !owner ||
               (branch.name_ != "main" && db.Need(Data(Table::PARENTS, owner), target, 32) &&
                target.Int(3) == owner);
    });
    Walk(db, Table::PARENTS, [&](const Row& row) {
        /*
         * Published nodes can be newer than the latest visible snapshot.
         * They have two parents, reuse the source tree and never consume
         * a public version slot. A pruned commit may retain both links.
         */
        const auto child = Field(row.Key(), 1);
        const bool layer = row.Value().size() == 32;
        if (row.Key().size() != 9 || !ValidParents(child, row) ||
            child > (layer ? engine.seq_ : engine.snapshot_) ||
            (!engine.layers_ && row.Value().size() != 16)) {
            return false;
        }
        Number newestLayer = 0;
        for (const auto parent : {row.Int(), row.Int(1)}) {
            if (parent && parent >= first) {
                if (!db.Read(Data(Table::PARENTS, parent), target) ||
                    !ValidParents(parent, target)) {
                    return false;
                }
                if (layer && parent == row.Int(1) && target.Value().size() == 32) {
                    return false;
                }
                newestLayer = std::max(newestLayer, target.Int(2));
            }
        }
        if (layer) {
            const auto owner = row.Int(3);
            return (owner == child ||
                    (db.Need(Data(Table::PARENTS, owner), target, 32) && target.Int(3) == owner)) &&
                   !db.Read(Data(Table::SNAPSHOT, child), target) &&
                   db.Need(Data(Table::PUBLICATION, row.Int(3), row.Int(1)), target, 8) &&
                   target.Int() == child;
        }
        return row.Int(2) == newestLayer &&
               (engine.branched_ || db.Read(Data(Table::SNAPSHOT, child), target));
    });
    Walk(db, Table::PUBLICATION, [&](const Row& row) {
        const auto key = row.Key();
        return engine.layers_ && key.size() == 17 && row.Value().size() == 8 &&
               db.Need(Data(Table::PARENTS, row.Int()), target, 32) &&
               target.Int(3) == Field(key, 1) && target.Int(1) == Field(key, 9);
    });
    Walk(db, Table::REVISION, [&](const Row& row) {
        const auto key = row.Key();
        if (key.size() < 11 || key[key.size() - 9] || (key[1] != '/' && key[1] != '@')) {
            return false;
        }
        const auto path = key.substr(1, key.size() - 10);
        const auto info = DecodeVersion(db, row.Value());
        ++report_.revisions_;
        if (path.find('\0') != path.npos || info.version_ != Field(key, key.size() - 8) ||
            info.version_ > engine.seq_ || info.identity_ < 0 ||
            (info.mode_ && !IsDirectory(info) && (info.mode_ & 0170000) != kRegular)) {
            return false;
        }
        return !info.identity_ ||
               db.Need(Data(Table::IDENTITY, info.identity_, path, info.version_), target, 0);
    });
    Walk(db, Table::IDENTITY, [&](const Row& row) {
        const auto key = row.Key();
        return key.size() >= 19 && !key[key.size() - 9] && row.Value().empty() &&
               Field(key, 1) > 0 &&
               db.Read(
                   Data(
                       Table::REVISION, key.substr(9, key.size() - 18), Field(key, key.size() - 8)),
                   target) &&
               DecodeVersion(db, target.Value()).identity_ == Field(key, 1);
    });
    Walk(db, Table::CHANGE, [&](const Row& row) {
        const auto key    = row.Key();
        const auto marker = Field(key, 1);
        if (key.size() < 11 || key[9] != '/' || key.back() || marker <= 0 ||
            marker > engine.snapshot_ || (row.Value().size() != 8 && row.Value().size() != 16) ||
            row.Int() < 0 || row.Int() > marker) {
            return false;
        }
        return !row.Int() ||
               db.Read(Data(Table::REVISION, key.substr(9, key.size() - 10), row.Int()), target);
    });
    Number names = 0, children = 0, files = 0, bytes = 0;
    Walk(db, Table::NAME, [&](const Row& row) {
        const auto key = row.Key();
        if (key.size() < 4 || key[1] != '/' || key.back() || !row.Value().empty()) {
            return false;
        }
        const std::string path(key.substr(1, key.size() - 2));
        ++names;
        if (Clean(db, path) != path ||
            !db.Need(
                Data(Table::CHILD, Parent(path), View(path).substr(path.rfind('/') + 1)),
                target,
                0)) {
            return false;
        }
        const auto head = Find(engine, path);
        if (!head.mode_) {
            return false;
        }
        if (!IsDirectory(head)) {
            if (head.size_ > engine.bytes_ - bytes) {
                return false;
            }
            ++files;
            ++report_.files_;
            bytes += head.size_;
        }
        return true;
    });
    Walk(db, Table::CHILD, [&](const Row&) {
        ++children;
        return true;
    });
    if (names != children || files != engine.files_ || bytes != engine.bytes_ ||
        !IsDirectory(Find(engine, "/"))) {
        db.Fail(EIO);
    }
    return db.error_;
}

/**
 * @brief Prove that discard markers no longer own live inodes and all remaining links have owners.
 * @param engine Private workspace after the physical arena walk.
 * @return Zero or a positive errno.
 */
int DoctorScan::Garbage(Engine& engine) {
    if (!Phase(DoctorPhase::GARBAGE)) {
        return ECANCELED;
    }
    auto& db = engine.db_;
    Row   target;
    Walk(db, Table::DISCARD, [&](const Row& marker) {
        const auto key = marker.Key();
        if (key.size() < 11 || key[1] != '/' || key[key.size() - 9] || !marker.Value().empty()) {
            return false;
        }
        const auto path    = key.substr(1, key.size() - 10);
        const auto version = Field(key, key.size() - 8);
        ++report_.discards_;
        return path.find('\0') == path.npos && version > 0 && version <= engine.seq_ &&
               !db.Read(Data(Table::REVISION, path, version), target);
    });
    Walk(db, Table::LINK, [&](const Row& row) {
        const auto key = row.Key();
        if (key.size() < 19 || key[key.size() - 17] || Field(key, key.size() - 8) < 0) {
            return false;
        }
        const auto path    = key.substr(1, key.size() - 18);
        const auto version = Field(key, key.size() - 16);
        if (db.Read(Data(Table::REVISION, path, version), target)) {
            const auto info = DecodeVersion(db, target.Value());
            return info.identity_ > 0 && info.size_ > 0 &&
                   Field(key, key.size() - 8) <= (info.size_ - 1) / engine.options_.block_size_;
        }
        return db.Need(Data(Table::DISCARD, path, version), target, 0);
    });
    Walk(db, Table::BASE, [&](const Row& row) {
        const auto key = row.Key();
        const auto id  = Field(key, 1);
        if (row.Value().size() != 8 || row.Int() <= 0 || row.Int() >= id ||
            !db.Need(Data(Table::PAYLOAD, id), target, 40)) {
            return false;
        }
        const auto tag = target.Int(2);
        return tag < 0 ? key.size() == 9
                       : key.size() == 17 && Field(key, 9) >= 0 &&
                             Field(key, 9) < tag / SpanIndex::unit_;
    });
    Walk(db, Table::HASH, [&](const Row& row) {
        const auto key = row.Key();
        return key.size() == 25 && row.Value().empty() &&
               db.Need(Data(Table::PAYLOAD, Field(key, 17)), target, 40) && target.Int(2) > 0 &&
               target.Int(3) == Field(key, 1) && SpanIndex::Length(target.Int(2)) == Field(key, 9);
    });
    for (auto table : {Table::SEGMENT, Table::LEAF, Table::PAYLOAD}) {
        if (const int error = References(db, table)) {
            return error;
        }
    }
    return db.error_;
}

/**
 * @brief Recount physical incoming edges, including retained versions and deferred GC.
 * @param db Exclusive reader whose outgoing edge targets have already been checked.
 * @param table Object namespace to reconcile.
 * @return Zero or a positive errno.
 */
int DoctorScan::References(Database& db, Table table) {
    /*
     * A sorted batch avoids a hash node per object. Every pass consumes at
     * most eight MiB even when the id counter is sparse after long GC runs.
     */
    constexpr std::size_t kLimit = 1 << 19;
    const auto width = table == Table::LEAF ? 8 * (kFanout + 2) : table == Table::SEGMENT ? 16 : 40;
    const Data prefix(table);
    Row        row;
    std::vector<std::pair<Number, Number>> batch;
    bool                                   found = db.Read(prefix, row, 1, prefix);
    while (found && !db.error_) {
        batch.clear();
        do {
            if (!Progress()) {
                return ECANCELED;
            }
            const auto id = Field(row.Key(), 1);
            if (row.Key().size() != 9 || id <= 0 ||
                row.Value().size() != static_cast<std::size_t>(width) || row.Int() <= 0 ||
                (!batch.empty() && id <= batch.back().first)) {
                return EIO;
            }
            ++report_.records_;
            batch.emplace_back(id, row.Int());

            /*
             * A preceding edge scan moved the shared cursor. Seek from
             * the first saved key before advancing sequentially again.
             */
            found = db.Read(row.Key(), row, batch.size() == 1 ? 2 : 3, prefix);
        } while (found && batch.size() < kLimit);

        const auto consume = [&](Number id) {
            if (id < batch.front().first || id > batch.back().first) {
                return true;
            }
            auto it = std::ranges::lower_bound(batch, id, {}, &std::pair<Number, Number>::first);
            return it != batch.end() && it->first == id && --it->second >= 0;
        };
        if (table == Table::PAYLOAD) {
            Walk(db, Table::LEAF, [&](const Row& leaf) {
                for (Number i = 0; i < kFanout; ++i) {
                    if (leaf.Int(i + 2) && !consume(leaf.Int(i + 2))) {
                        return false;
                    }
                }
                return true;
            });
            Walk(db, Table::BASE, [&](const Row& edge) { return consume(edge.Int()); });
        } else {
            Walk(db, table == Table::SEGMENT ? Table::LINK : Table::LAYOUT, [&](const Row& edge) {
                return consume(edge.Int());
            });
        }
        if (std::ranges::any_of(batch, [](const auto& entry) { return entry.second != 0; })) {
            db.Fail(EIO);
        }
    }
    return db.error_;
}

/**
 * @brief Publish a complete, verified live or historical copy without overwriting a path.
 * @param volume Private view of the source.
 * @return Zero or a positive errno. A failed or cancelled copy is never published.
 */
int DoctorScan::Export(Volume& volume) {
    /*
     * A zero selector means the recovered live view, including a detached
     * checkout. Resolve it without opening a mutable descriptor or projecting.
     */
    auto&      engine = *volume.engine_;
    auto&      db     = engine.db_;
    const auto name   = Clean(db, owner_.file_);
    const auto info   = owner_.snapshot_ ? SnapshotEntry(engine, name, owner_.snapshot_)
                                         : Get(engine, name, engine.Boundary());
    if (db.error_) {
        return db.error_;
    }
    if (IsDirectory(info)) {
        return EISDIR;
    }
    if ((info.mode_ & 0170000) != kRegular || info.identity_ <= 0 || info.version_ > engine.seq_) {
        return EIO;
    }
    if (!info.key_.empty()) {
        return ENOTSUP;
    }
    if (!Phase(DoctorPhase::EXPORT, info.size_)) {
        return ECANCELED;
    }

    /*
     * A sibling staging file prevents even a killed worker from exposing
     * a partial file at the requested path. Creation and publication both
     * exclude existing destinations, including concurrent writers.
     */
    std::error_code existing;
    if (std::filesystem::exists(owner_.destination_, existing)) {
        return EEXIST;
    }
    if (existing) {
        return existing.default_error_condition().value();
    }
    const auto token = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto staging =
        owner_.destination_.parent_path() / (".strata-doctor-" + std::to_string(token) + ".part");
    auto* output = Platform::OpenCopy(staging);
    if (!output) {
        return errno;
    }
    int error = 0;

    /*
     * A small page configuration must also yield regularly. Bound each
     * request by both a byte budget and a number of page decodes.
     */
    Bytes buffer(std::min<Number>({info.size_, 1 << 20, 64 * engine.options_.page_size_}));
    while (report_.completed_bytes_ < info.size_) {
        if (!Progress()) {
            error = ECANCELED;
            break;
        }
        const auto offset = report_.completed_bytes_;
        const auto length = std::min<Number>(buffer.size(), info.size_ - offset);
        const auto read   = CopyHistorical(engine, name, info, buffer.data(), length, offset);
        if (read != length) {
            error = db.error_ ? db.error_ : EIO;
            break;
        }
        const auto count = static_cast<std::size_t>(read);
        if (std::fwrite(buffer.data(), 1, count, output) != count) {
            error = errno ? errno : EIO;
            break;
        }
        report_.completed_bytes_ += read;
    }
    if (!error && !Progress(true)) {
        error = ECANCELED;
    }
    if (!error) {
        error = Platform::SyncCopy(output);
    }
    if (std::fclose(output) && !error) {
        error = errno ? errno : EIO;
    }
    if (!error && !Progress()) {
        error = ECANCELED;
    }
    std::error_code status;
    if (!error) {
        std::filesystem::create_hard_link(staging, owner_.destination_, status);
        error = status.default_error_condition().value();
    }
    std::filesystem::remove(staging, status);
    return error ? error : status.default_error_condition().value();
}

}
