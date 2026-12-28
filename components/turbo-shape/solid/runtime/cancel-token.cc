/**
 * @file cancel-token.cc
 * @brief Preserves counted stops, fuel and ordered poll composition.
 * @details C++20 adaptation of SolidCore kernel::CancelToken. See solid/NOTICE.
 */

#include "cancel-token.h"

#include <algorithm>
#include <atomic>

namespace XOS::TS::Solid {

/**
 * @brief Shared signal storage. The mode and stop threshold freeze before publication.
 */
struct CancelToken::Signal {
    /**
     * @brief Shared poll count and explicit flag need no data-publication ordering.
     */
    std::atomic<std::uint64_t> made_{0};
    std::atomic<bool>          stopped_{false};

    /**
     * @brief Inclusive stop poll, counting enabled, and fuel classification.
     */
    std::uint64_t from_    = 0;
    bool          counted_ = false, fuel_ = false;

    /**
     * @brief Increments only a counted token, saturating the value used for comparison.
     * @return True when the signal requires a stop at this poll.
     */
    [[nodiscard]] bool Poll() noexcept {
        if (counted_) {
            const auto previous = made_.fetch_add(1, std::memory_order_relaxed);
            if (previous == UINT64_MAX || previous + 1 >= from_) {
                return true;
            }
        }
        return stopped_.load(std::memory_order_relaxed);
    }
};

/**
 * @brief Creates a plain shared flag without a secondary list.
 */
CancelToken::CancelToken() : first_(std::make_shared<Signal>()) {
}

/**
 * @brief Creates an inclusive poll threshold.
 * @param first First poll which should stop, zero also stops immediately.
 * @return A counted signal with no polls recorded.
 */
CancelToken CancelToken::AfterPolls(std::uint64_t first) {
    CancelToken token;
    token.first_->from_    = first;
    token.first_->counted_ = true;
    return token;
}

/**
 * @brief Converts the allowance into a saturating first unsuccessful poll.
 * @param limit Number of polls to admit.
 * @return Counted fuel token.
 */
CancelToken CancelToken::WithFuel(std::uint64_t limit) {
    auto token          = AfterPolls(limit == UINT64_MAX ? limit : limit + 1);
    token.first_->fuel_ = true;
    return token;
}

/**
 * @brief Flattens a composition in left-to-right order without recursive polling.
 * @param other Subsequent signals.
 * @return A shared view of all component flags and counters.
 */
CancelToken CancelToken::Either(const CancelToken& other) const {
    auto chain = std::make_shared<Chain>();
    chain->reserve((rest_ ? rest_->size() : 0) + 1 + (other.rest_ ? other.rest_->size() : 0));
    if (rest_) {
        chain->insert(chain->end(), rest_->begin(), rest_->end());
    }
    chain->push_back(other.first_);
    if (other.rest_) {
        chain->insert(chain->end(), other.rest_->begin(), other.rest_->end());
    }
    CancelToken joined(*this);
    joined.rest_ = std::move(chain);
    return joined;
}

/**
 * @brief Signals all holders of the first component.
 */
void CancelToken::Cancel() const noexcept {
    first_->stopped_.store(true, std::memory_order_relaxed);
}

/**
 * @brief Rearms the first component between jobs.
 */
void CancelToken::Reset() const noexcept {
    first_->stopped_.store(false, std::memory_order_relaxed);
    if (first_->counted_) {
        first_->made_.store(0, std::memory_order_relaxed);
    }
}

/**
 * @brief Counts every occurrence so that an earlier stop never hides later polls.
 * @return Combined stop decision.
 */
bool CancelToken::IsCancelled() const noexcept {
    bool stopped = first_->Poll();
    if (rest_) {
        for (const auto& signal : *rest_) {
            stopped |= signal->Poll();
        }
    }
    return stopped;
}

/**
 * @brief Reads explicit flags without polling counters.
 * @return True for any requested stop.
 */
bool CancelToken::IsExplicitlyCancelled() const noexcept {
    return first_->stopped_.load(std::memory_order_relaxed) ||
           (rest_ && std::any_of(rest_->begin(), rest_->end(), [](const auto& signal) {
                return signal->stopped_.load(std::memory_order_relaxed);
            }));
}

/**
 * @brief Determines whether worker scheduling could affect a poll count.
 * @return True if any signal counts.
 */
bool CancelToken::CountsPolls() const noexcept {
    return first_->counted_ ||
           (rest_ && std::any_of(rest_->begin(), rest_->end(), [](const auto& signal) {
                return signal->counted_;
            }));
}

/**
 * @brief Reads only the first counter as a composed token shares its left side.
 * @return Observed count if enabled.
 */
std::optional<std::uint64_t> CancelToken::Polls() const noexcept {
    if (!first_->counted_) {
        return {};
    }
    return first_->made_.load(std::memory_order_relaxed);
}

/**
 * @brief Finds the first exhausted budget without advancing any counts.
 * @return Spent polls and limit or no exhausted signal.
 */
std::optional<std::pair<std::uint64_t, std::uint64_t>> CancelToken::OutOfFuel() const noexcept {
    const auto* current = first_.get();
    for (std::size_t i = 0;; ++i) {
        if (current->fuel_) {
            const auto made = current->made_.load(std::memory_order_relaxed);
            if (made >= current->from_) {
                return std::pair{made, current->from_ - 1};
            }
        }
        if (!rest_ || i == rest_->size()) {
            return {};
        }
        current = (*rest_)[i].get();
    }
}

}
