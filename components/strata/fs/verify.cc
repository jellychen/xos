/**
 * @file verify.cc
 * @brief Bounded-memory consistency checks for the content arena and its physical indexes.
 */

#include "volume.h"

#include "dev.doctor.h"
#include "links.h"
#include "pages.h"

namespace XOS::Strata {

using namespace Detail;

namespace {

/**
 * @brief Yield at row boundaries on the private reader, keeping the normal verifier synchronous.
 * @param db Exclusive reader or ordinary locked verification session.
 * @return False after the first error or accepted stop.
 */
bool Continue(Database& db) {
    if (db.inspection_) {
        ++db.inspection_->report_->records_;
        if (!db.inspection_->Step()) {
            db.Fail(ECANCELED);
        }
    }
    return !db.error_;
}

/**
 * @brief Count physical records without materializing a second copy of the indexes.
 * @param db Locked metadata reader.
 * @param table Single index to enumerate.
 * @return Number of rows observed. The caller must also inspect the sticky error.
 */
Number CountRows(Database& db, Table table) {
    Number count = 0;
    db.Scan(Data(table), [&](const Row&) {
        ++count;
        return Continue(db);
    });
    return count;
}

/**
 * @brief Check segment, leaf and payload targets, including links pending reclamation.
 * @param db Locked metadata reader.
 */
void VerifyLinks(Database& db) {
    Row target;
    db.Scan(Data(Table::LINK), [&](const Row& edge) {
        if (edge.Value().size() != 8 || edge.Int() <= 0 ||
            !db.Need(Data(Table::SEGMENT, edge.Int()), target, 16) || target.Int() <= 0) {
            db.Fail(EIO);
        }
        return Continue(db);
    });
    db.Scan(Data(Table::LAYOUT), [&](const Row& edge) {
        if (edge.Key().size() != 17 || edge.Value().size() != 8 || edge.Int() <= 0 ||
            !db.Need(Data(Table::SEGMENT, Field(edge.Key(), 1)), target, 16) ||
            !db.Need(Data(Table::LEAF, edge.Int()), target, 8 * (kFanout + 2)) ||
            target.Int() <= 0) {
            db.Fail(EIO);
        }
        return Continue(db);
    });
    db.Scan(Data(Table::LEAF), [&](const Row& leaf) {
        if (leaf.Value().size() != 8 * (kFanout + 2) || leaf.Int() <= 0) {
            db.Fail(EIO);
            return false;
        }
        for (Number i = 0; i < kFanout; ++i) {
            const auto id = leaf.Int(i + 2);
            if (id && (id < 0 || !db.Need(Data(Table::PAYLOAD, id), target, 40))) {
                db.Fail(EIO);
                return false;
            }
        }
        return Continue(db);
    });
}

}

/**
 * @brief Walk the arena once in offset order and validate every reachable ordinary payload.
 * @return Zero for verified storage, minus one with errno for failure or unsupported encryption.
 */
int Volume::VerifyStorage() const {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    auto& db     = engine.db_;
    return engine.ViewCall([&] {
        if (engine.batch_) {
            return db.Fail(EBUSY);
        }
        auto* inspection = db.inspection_;
        auto* report     = inspection ? inspection->report_ : nullptr;
        if (!inspection) {
            engine.FlushMetadata();
        }
        Number holes = 0, payloads = 0;
        bool   protectedData = false;
        Row    index, entry;
        for (Number offset = 0; offset < engine.tail_ && !db.error_;) {
            /*
             * Each step must consume a nonempty extent at the exact previous end.
             * Cross-check the reverse mapping before reading any untrusted lengths.
             */
            if (inspection && !inspection->Step()) {
                return db.Fail(ECANCELED);
            }
            const bool occupied = db.Read(Data(Table::OFFSET, offset), index);
            if (report) {
                report->offset_  = offset;
                report->payload_ = occupied ? index.Int() : 0;
            }
            Number size = 0;
            if (occupied) {
                if (index.Value().size() != 8 || index.Int() <= 0 ||
                    !db.Need(Data(Table::PAYLOAD, index.Int()), entry, 40) || entry.Int() <= 0 ||
                    entry.Int(1) != offset) {
                    return db.Fail(EIO);
                }
                size = entry.Int(4);
                ++payloads;
            } else {
                if (!db.Need(Data(Table::FREE, offset), index, 8)) {
                    return -1;
                }
                size = index.Int();
                ++holes;
            }
            if (size <= 0 || size > engine.tail_ - offset) {
                return db.Fail(EIO);
            }
            if (!occupied) {
                if (!db.Need(Data(Table::FIT, size, offset), entry, 0)) {
                    return -1;
                }
                if (report) {
                    ++report->holes_;
                    report->reusable_bytes_ += size;
                }
            } else if (!entry.Int(2)) {
                /*
                 * The physical index does not own the per-file key. Refuse
                 * a full success result even if the remaining extents pass.
                 */
                protectedData = true;
                if (report) {
                    ++report->protected_payloads_;
                }
            } else {
                const auto id = index.Int();
                if (entry.Int(2) > 0 &&
                    !db.Need(
                        Data(Table::HASH, entry.Int(3), SpanIndex::Length(entry.Int(2)), id),
                        index,
                        0)) {
                    return -1;
                }
                if (!VerifyPayload(engine, id, entry)) {
                    return db.Fail(EIO);
                }
                if (report) {
                    ++report->payloads_;
                    report->verified_bytes_ += size;
                }
            }
            offset += size;
            if (report) {
                report->completed_bytes_ = offset;
                report->offset_ = report->payload_ = 0;
            }
        }
        /*
         * Any overlapping record skipped by the exact walk would increase
         * an index cardinality. Account for unreferenced extra entries too.
         */
        if (holes != CountRows(db, Table::FREE) || holes != CountRows(db, Table::FIT) ||
            payloads != CountRows(db, Table::OFFSET) || payloads != CountRows(db, Table::PAYLOAD)) {
            return db.Fail(EIO);
        }
        VerifyLinks(db);
        if (db.error_) {
            return -1;
        }
        return protectedData ? db.Fail(ENOTSUP) : 0;
    });
}

}
