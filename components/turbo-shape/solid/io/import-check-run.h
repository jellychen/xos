/**
 * @file import-check-run.h
 * @brief Exposes a shared, cancellable check of an imported solid snapshot.
 * @details C++20 adaptation of SolidCraft STEP imports. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_IMPORT_CHECK_RUN_H
#define TS_SOLID_IO_IMPORT_CHECK_RUN_H

#include "import-issue.h"

#include <future>
#include <memory>
#include <utility>
#include <vector>

namespace XOS::TS::Solid {

struct Geometry;

/**
 * @brief Shares one ordered set of diagnostics across readers.
 * @details The last handle requests cancellation. An empty handle represents a completed check with
 * no work.
 */
class ImportCheckRun {
public:

    /**
     * @brief Immutable diagnostics in the original body order.
     */
    using Result = std::shared_ptr<const std::vector<ImportIssue>>;

    /**
     * @brief Single invocation owned by the application queue.
     */
    using Task = std::packaged_task<Result()>;

    /**
     * @brief Captures immutable body handles and the current work controls.
     * @param geometry Imported document. No references to its vectors are kept.
     * @return Run and task to schedule exactly once. The task is invalid when no work is needed.
     */
    [[nodiscard]] static std::pair<ImportCheckRun, Task> Prepare(const Geometry& geometry);

    /**
     * @brief Checks an imported document with the selected execution backend.
     * @param geometry Imported document.
     * @return Shared run. Serial builds complete the task before returning.
     */
    [[nodiscard]] static ImportCheckRun Start(const Geometry& geometry);

    /**
     * @brief Polls without waiting for validation.
     * @return Null while pending, otherwise the shared findings or an empty list after
     * cancellation.
     */
    [[nodiscard]] Result Issues() const;

    /**
     * @brief Waits until all jobs finish or the queue drops the task.
     * @return Shared findings, or null if stopped. Partial findings are never published.
     */
    [[nodiscard]] Result Wait() const;

    /**
     * @brief Tests whether the task still owes a result.
     * @return True even after a stop request until the task settles.
     */
    [[nodiscard]] bool IsRunning() const;

    /**
     * @brief Requests a cooperative stop for all readers of this run.
     */
    void Cancel() const noexcept;

    /**
     * @brief Tests whether cancellation has completed.
     * @return True only when a stopped result has been published.
     */
    [[nodiscard]] bool Stopped() const;

    /**
     * @brief Compares run identity independently of the current findings.
     * @param other Another handle.
     * @return True for copies of a run or two empty handles.
     */
    [[nodiscard]] bool operator==(const ImportCheckRun& other) const noexcept = default;

private:

    struct Handle;

    /**
     * @brief Shared by clients only, so a queued task cannot prolong its own subscription.
     */
    std::shared_ptr<Handle> handle_;
};

}

#endif
