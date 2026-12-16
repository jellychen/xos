/**
 * @file discard.cc
 * @brief Transactional retirement of unreachable segment links after truncation.
 */

#include "links.h"

namespace XOS::Strata::Detail {

/**
 * @brief Keep links under the old revision until a bounded GC pass can visit them.
 * @param engine Locked writer.
 * @param path Original path before retirement.
 * @param version Detached revision that owns the remaining links.
 */
void QueueBlocks(Engine& engine, View path, Number version) {
    if (engine.options_.gc_interval_ms_ && engine.StartWorker() < 0) {
        return;
    }
    engine.db_.Put(Data(Table::DISCARD, path, version), {});
}

/**
 * @brief Probe the ordered discard prefix, including work left by previous processes.
 * @param engine Attached volume under its lock.
 * @return True if GC has at least one marker to inspect.
 */
bool HasDiscarded(Engine& engine) {
    Row  row;
    Data prefix(Table::DISCARD);
    return engine.db_.Read(prefix, row, 1) && row.Key().starts_with(View(prefix));
}

/**
 * @brief Remove retired links and their marker in the same transaction as reference updates.
 * @param engine Locked writer.
 * @param limit Maximum number of segments or empty markers to process.
 */
void CollectDiscarded(Engine& engine, Number limit) {
    auto& db = engine.db_;
    /*
     * A single configured segment can contain millions of pages. Retire
     * at most 64 leaf groups per background slice. Explicit Reclaim still
     * requests all remaining links with the unlimited sentinel.
     */
    Number leaves = limit == kMax ? kMax : 64;
    db.Scan(Data(Table::DISCARD), [&](const Row& marker) {
        auto key = marker.Key();
        if (key.size() < 11 || key[1] != '/' || key[key.size() - 9] != 0 ||
            !marker.Value().empty()) {
            db.Fail(EIO);
            return false;
        }
        const auto path    = key.substr(1, key.size() - 10);
        const auto version = Field(key, key.size() - 8);
        Row        live;
        if (path.find('\0') != View::npos || version <= 0 || version > engine.seq_ ||
            db.Read(Data(Table::REVISION, path, version), live)) {
            db.Fail(EIO);
            return false;
        }

        /*
         * The remaining links form the resume cursor. Probe one extra slot to
         * distinguish an exactly exhausted budget from a completed revision.
         */
        const auto before   = limit;
        bool       complete = true;
        db.Scan(Data(Table::LINK, path, version), [&](const Row& slot) {
            if (!limit) {
                complete = false;
                return false;
            }
            /*
             * Only a detached segment whose final owner is this discard
             * marker may be emptied in parts. Shared maps remain immutable.
             * After a crash the surviving layout keys are the resume cursor.
             */
            if (leaves != kMax) {
                Row segment;
                if (!db.Need(Data(Table::SEGMENT, slot.Int()), segment, 16)) {
                    return false;
                }
                if (segment.Int() == 1) {
                    db.Scan(Data(Table::LAYOUT, slot.Int()), [&](const Row& edge) {
                        if (!leaves) {
                            complete = false;
                            return false;
                        }
                        Link(engine, edge.Key(), Table::LEAF, 0);
                        --leaves;
                        return !db.error_;
                    });
                    if (!complete || db.error_) {
                        return false;
                    }
                }
            }
            Link(engine, slot.Key(), Table::SEGMENT, 0);
            --limit;
            return !db.error_;
        });
        if (complete && !db.error_) {
            db.Erase(key);
            if (limit == before) {
                --limit;
            }
        }
        return leaves && limit > 0 && !db.error_;
    });
}

}
