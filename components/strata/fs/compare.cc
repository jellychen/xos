/**
 * @file compare.cc
 * @brief Compare retained views and clone immutable file mappings without a namespace walk.
 */

#include "volume.h"

#include "branch-moves.h"
#include "history.h"
#include "links.h"

#include <algorithm>

namespace XOS::Strata {

using namespace Detail;

/**
 * @brief Compare only paths recorded between two immutable workspace boundaries.
 * @param from First retained workspace version.
 * @param to Second retained workspace version.
 * @param paths Receives sorted differing paths, excluding transient edits with equal endpoints.
 * @return Zero on success or minus one with errno. The selected workspace is unchanged.
 */
int Volume::Diff(std::int64_t from, std::int64_t to, std::vector<std::string>& paths) const {
    paths.clear();
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    return engine.ViewCall([&] { return ComparePaths(engine, from, to, paths); }, true);
}

/**
 * @brief Sample changed paths with bounded marker and content comparison work.
 * @param from First retained version.
 * @param to Second retained version.
 * @param paths Receives sorted proven differences from the examined markers.
 * @param more True if inspection stopped early. Use Diff for the complete set.
 * @return Zero on success or minus one with errno on failure.
 */
int Volume::PreviewDiff(
    std::int64_t              from,
    std::int64_t              to,
    std::vector<std::string>& paths,
    bool&                     more) const {
    paths.clear();
    more = false;
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    return engine_->ViewCall(
        [&] { return ComparePaths(*engine_, from, to, paths, nullptr, false, false, &more); },
        true);
}

/**
 * @brief Compare retained path states and reuse the same lookups for move tracking.
 * @param engine Locked reader.
 * @param from First retained revision.
 * @param to Second retained revision.
 * @param paths Receives visible differences only.
 * @param moves Optional collector for rebinding, including byte-identical replacements.
 * @param incoming True for the incoming branch.
 * @param firstOnly Stop at the first difference for a publication equality test.
 * @param truncated Optional preview flag. A null pointer requests unrestricted comparison.
 * @return Zero on success or minus one for a missing snapshot or failed comparison.
 */
int Detail::ComparePaths(
    Engine&                   engine,
    Number                    from,
    Number                    to,
    std::vector<std::string>& paths,
    MergeMoves*               moves,
    bool                      incoming,
    bool                      firstOnly,
    bool*                     truncated) {
    auto& db = engine.db_;
#ifdef STRATA_NO_HISTORY
    return db.Fail(ENOTSUP);
#endif
    const auto low  = std::min(from, to);
    const auto high = std::max(from, to);
    Row        row;
    if (low <= 0 || !db.Read(Data(Table::SNAPSHOT, low), row) ||
        !db.Read(Data(Table::SNAPSHOT, high), row)) {
        return db.Fail(ENOENT);
    }
    if (low == high) {
        return 0;
    }

    /*
     * A change marker belongs to the snapshot preceding its mutation. Only the
     * first marker for a path in this interval can reference a revision at or
     * before low. This avoids a second namespace-sized set of candidate names.
     */
    /*
     * Limit interactive previews by work, including paths which reverted to their
     * original contents. Publication, merge and full diff never take this cutoff.
     */
    unsigned   markers = 0;
    Number     bytes   = 1 << 20;
    const Data prefix(Table::CHANGE);
    bool       found = db.Read(Data(Table::CHANGE, low), row, 1, prefix);
    while (found) {
        const auto key   = row.Key();
        const auto owner = Field(key, 1);
        if (key.size() < 11 || key[9] != '/' || key.back() || owner < low ||
            (row.Value().size() != 8 && row.Value().size() != 16) || row.Int() < 0 ||
            row.Int() > owner) {
            db.Fail(EIO);
            break;
        }
        if (owner >= high) {
            break;
        }
        if (truncated && ++markers > 32) {
            *truncated = true;
            break;
        }
        if (row.Int() <= low) {
            std::string name(key.substr(9, key.size() - 10));
            const auto  left  = Find(engine, name, low);
            const auto  right = Find(engine, name, high);
            if (moves && left.identity_ != right.identity_) {
                moves->Record(name, left, right, low, incoming);
            }
            /*
             * A file or listing can be byte-identical after deletion and recreation.
             * Public diffs and publication must see that replacement. A two-sided
             * merge already handles it in the binding pass above. Feeding it to
             * content reconciliation a second time can revive a removed parent.
             */
            bool differs = left.mode_ != right.mode_ || left.size_ != right.size_ ||
                           left.key_ != right.key_ || (!moves && Rebound(left, right));
            if (!differs && left.mode_ && !IsDirectory(left) && left.size_ &&
                left.version_ != right.version_) {
                if (truncated) {
                    if (left.size_ > bytes) {
                        *truncated = true;
                        break;
                    }
                    bytes -= left.size_;
                }
                differs = !SameContent(engine, name, left, right);
            }
            if (differs) {
                paths.push_back(std::move(name));
                if (firstOnly) {
                    break;
                }
            }
        }
        found = db.Read(key, row, 2, prefix);
    }
    if (db.error_) {
        paths.clear();
        return -1;
    }
    std::sort(paths.begin(), paths.end());
    return 0;
}

/**
 * @brief Share the source's segment references with a new identity in one transaction.
 * @param source Existing absolute file path at the requested boundary.
 * @param destination Vacant absolute path in the live workspace.
 * @param version Workspace snapshot identifier or zero for the current file.
 * @return Zero on success or minus one with errno. Protected files require a distinct key.
 */
int Volume::CloneFile(
    const std::string& source,
    const std::string& destination,
    std::int64_t       version) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    auto& db     = engine.db_;
    return engine.Run([&] {
        const auto name   = Clean(db, source);
        const auto target = Clean(db, destination);
        if (version < 0) {
            return db.Fail(EINVAL);
        }
        auto info = version ? SnapshotEntry(engine, name, version) : Get(engine, name);
        if (db.error_) {
            return -1;
        }
        if (IsDirectory(info) || !info.key_.empty()) {
            return db.Fail(IsDirectory(info) ? EISDIR : ENOTSUP);
        }
        Directory(engine, Parent(target));
        if (Find(engine, target).mode_) {
            return db.Fail(EEXIST);
        }
        engine.Change([&] {
            /*
             * Allocate a fresh identity. The first write to either alias must
             * preserve the other file, even if the source snapshot later expires.
             */
            info.identity_ = 0;
            info.source_   = info.version_;
            Publish(engine, target, info, name);
            Touch(engine, target);
        });
        return 0;
    });
}

}
