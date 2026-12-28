/**
 * @file cancel-token.h
 * @brief Shared kernel stop signals and deterministic work budgets.
 * @details C++20 adaptation of SolidCore kernel::CancelToken. See solid/NOTICE.
 */

#ifndef TS_SOLID_RUNTIME_CANCEL_TOKEN_H
#define TS_SOLID_RUNTIME_CANCEL_TOKEN_H

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief Copyable stop signal. Copies share the flag and any poll count.
 * @details Polling a composition counts each occurrence in its original order.
 * Cancel and Reset affect only its first signal. Reset between jobs.
 */
class CancelToken {
public:

    /**
     * @brief Creates an independent flag without a polling budget.
     */
    CancelToken();

    /**
     * @brief Keeps either handle usable when passing a token to a worker.
     * @param other Signal and ordered additional signals to share.
     */
    CancelToken(const CancelToken& other) noexcept = default;

    /**
     * @brief Shares the supplied token's state without polling.
     * @param other Source of the shared signals.
     * @return This handle.
     */
    CancelToken& operator=(const CancelToken& other) noexcept = default;

    /**
     * @brief Requests cancellation starting with the specified poll.
     * @param first One-based poll number. Zero also stops on the first poll.
     * @return Fresh counted signal.
     */
    [[nodiscard]] static CancelToken AfterPolls(std::uint64_t first);

    /**
     * @brief Assigns a work allowance measured in polls.
     * @param limit Successful polls before exhaustion.
     * @return Fresh fuel signal.
     */
    [[nodiscard]] static CancelToken WithFuel(std::uint64_t limit);

    /**
     * @brief Joins stop conditions without deduplicating repeated signals.
     * @param other Signals appended after this token's signals.
     * @return A handle whose first signal remains shared with this token.
     */
    [[nodiscard]] CancelToken Either(const CancelToken& other) const;

    /**
     * @brief Requests an immediate stop on the first signal and its copies.
     */
    void Cancel() const noexcept;

    /**
     * @brief Clears only the first flag and resets its shared counter.
     */
    void Reset() const noexcept;

    /**
     * @brief Polls every signal even when a previous one already requested a stop.
     * @return True on explicit cancellation, a poll stop or fuel exhaustion.
     */
    [[nodiscard]] bool IsCancelled() const noexcept;

    /**
     * @brief Reads the stop flags without spending work.
     * @return True when any signal has been explicitly cancelled.
     */
    [[nodiscard]] bool IsExplicitlyCancelled() const noexcept;

    /**
     * @brief Selects deterministic single-threaded polling for counted operations.
     * @return True when any signal measures polls.
     */
    [[nodiscard]] bool CountsPolls() const noexcept;

    /**
     * @brief Reads the first signal's counter without advancing it.
     * @return Count since construction or reset, empty for an uncounted first signal.
     */
    [[nodiscard]] std::optional<std::uint64_t> Polls() const noexcept;

    /**
     * @brief Reads the earliest exhausted fuel budget in composition order.
     * @return Spent polls and limit, empty while no fuel signal has expired.
     */
    [[nodiscard]] std::optional<std::pair<std::uint64_t, std::uint64_t>> OutOfFuel() const noexcept;

private:

    /**
     * @brief One shared flag and optional count in a single allocation.
     */
    struct Signal;

    /**
     * @brief The first signal accepts writes. The remaining order is immutable.
     */
    using Chain = std::vector<std::shared_ptr<Signal>>;
    std::shared_ptr<Signal>      first_;
    std::shared_ptr<const Chain> rest_;
};

}

#endif
