/**
 * @file comparison.h
 * @brief Classify changes between two retained snapshots away from the UI thread.
 */

#ifndef APP_POCKET_FOLDER_BIZ_HISTORY_COMPARISON_H
#define APP_POCKET_FOLDER_BIZ_HISTORY_COMPARISON_H

#include "change-type.h"
#include "../storage/mount.h"

#include <array>
#include <functional>
#include <future>
#include <vector>

namespace XOS::PocketFolder {

/**
 * @brief Immutable after publication by the disk on the UI thread.
 */
struct Comparison {
    /**
     * @brief Sorted absolute paths and corresponding endpoint metadata.
     */
    std::vector<std::string> paths_;
    std::vector<ChangeType>  types_;

    /**
     * @brief Precomputed unfiltered totals indexed by ChangeKind.
     */
    std::array<std::size_t, 3> counts_{};
};

/**
 * @brief Per-disk comparison with a pinned borrowed mount or a dedicated workspace.
 */
class ComparisonTask final {
public:

    using Completion = std::function<void(Status, Comparison)>;

    /**
     * @brief Start one comparison. The caller keeps any mounted session alive until completion.
     * @param volume Open parent catalog.
     * @param mounted Borrowed service for this exact workspace, if mounted.
     * @param name Workspace to open otherwise.
     * @param from Earlier or baseline version.
     * @param to Target version.
     * @param owner Lifetime of the requesting dialog.
     * @param done Called on polling only while the requesting dialog exists.
     * @return Admission status.
     */
    [[nodiscard]] Status Start(
        Volume&             volume,
        Mount*              mounted,
        const std::string&  name,
        std::int64_t        from,
        std::int64_t        to,
        std::weak_ptr<void> owner,
        Completion          done);

    /**
     * @brief Test the lifetime of the worker's lease.
     * @return True until the result has been collected.
     */
    [[nodiscard]] bool Active() const noexcept {
        return work_.valid();
    }

    /**
     * @brief Publish a completed result exactly once without waiting.
     */
    void Poll();

    /**
     * @brief Drain a pending read without delivering a callback during shutdown.
     */
    void Drain();

private:

    /**
     * @brief Weak modal identity, UI-thread receiver and single outstanding comparison.
     */
    std::weak_ptr<void>                        owner_;
    Completion                                 done_;
    std::future<std::pair<Status, Comparison>> work_;
};

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_BIZ_HISTORY_COMPARISON_H
