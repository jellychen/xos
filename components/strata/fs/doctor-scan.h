/**
 * @file doctor-scan.h
 * @brief Private offline LOG reader used only by the asynchronous Doctor.
 */

#ifndef STRATA_FS_DOCTOR_SCAN_H
#define STRATA_FS_DOCTOR_SCAN_H

#include "dev.doctor.h"
#include "database/database.h"

namespace XOS::Strata::Detail {

/**
 * @brief Bind a single worker's cancellation and progress to every storage layer.
 */
class DoctorScan {
public:

    /**
     * @brief Bind the private reader to its owning job.
     * @param owner Doctor that joins the calling worker.
     */
    explicit DoctorScan(Dev::Doctor& owner);

    /**
     * @brief Hold one existing host exclusively until the last read or repair finishes.
     * @return Zero on success or a positive errno.
     */
    [[nodiscard]] int Execute();

private:

    /**
     * @brief Stable job and result references, used only by the worker.
     */
    Dev::Doctor&       owner_;
    Dev::DoctorReport& report_;
    Inspection         inspection_;

    /**
     * @brief Poll every unit but amortize application notifications across multiple reads.
     */
    unsigned ticks_    = 0;
    Number   notified_ = 0;

    /**
     * @brief Refresh recovery counters before an event or the final return.
     */
    void Update() noexcept;

    /**
     * @brief Publish checked recovery counters and poll the cancellation flag.
     * @param force Send a notification even on an empty phase.
     * @return True to continue the current operation.
     */
    bool Progress(bool force = false);

    /**
     * @brief Reset byte progress at a phase boundary.
     * @param phase Upcoming work.
     * @param bytes Size of the current content stream or output file.
     * @return True to continue.
     */
    bool Phase(Dev::DoctorPhase phase, Number bytes = 0);

    /**
     * @brief Visit a key prefix and poll between rows, preserving the first error.
     * @param db Private reader.
     * @param table Index to scan.
     * @param visit Validate one borrowed row, returning false on malformed data.
     * @return True for a complete, valid pass.
     */
    template <typename Visitor>
    bool Walk(Database& db, Table table, const Visitor& visit) {
        db.Scan(Data(table), [&](const Row& row) {
            if (!Progress()) {
                db.Fail(ECANCELED);
                return false;
            }
            ++report_.records_;
            if (!visit(row)) {
                db.Fail(EIO);
            }
            return !db.error_;
        });
        return !db.error_;
    }

    /**
     * @brief Validate the outer directory and visit its children serially.
     * @return Zero or a positive errno.
     */
    int Directory();

    /**
     * @brief Check exclusive physical block ownership and free markers.
     * @param catalog Locked directory for this private reader.
     * @return Zero or a positive errno.
     */
    int Blocks(WorkspaceCatalog& catalog);

    /**
     * @brief Open one engine without a scheduler or live application session.
     * @param stream Optional child adapter under the directory's physical lock.
     * @return Zero or a positive errno.
     */
    int Workspace(sqlite3_file* stream);

    /**
     * @brief Check retained revisions, indexes and branch heads before payload verification.
     * @param engine Private recovered view.
     * @return Zero or a positive errno.
     */
    int MetadataRows(Engine& engine);

    /**
     * @brief Check pending discards and ownership of every referenced allocation.
     * @param engine Private recovered view.
     * @return Zero or a positive errno.
     */
    int Garbage(Engine& engine);

    /**
     * @brief Recount inbound references in bounded batches of object ids.
     * @param db Offline reader.
     * @param table Segment, leaf or payload namespace.
     * @return Zero or a positive errno.
     */
    int References(Database& db, Table table);

    /**
     * @brief Extract a retained file without traversing unrelated payloads.
     * @param volume Recovered private workspace.
     * @return Zero or a positive errno.
     */
    int Export(Volume& volume);
};

}

#endif
