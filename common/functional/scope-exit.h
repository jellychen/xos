/**
 * @file scope-exit.h
 * @brief Runs a cleanup action when control leaves a scope.
 */

#ifndef COMMON_FUNCTIONAL_SCOPE_EXIT_H
#define COMMON_FUNCTIONAL_SCOPE_EXIT_H

#include <functional>
#include <type_traits>
#include <utility>

namespace XOS::Common {

/**
 * @brief Owns a non-throwing cleanup action until destruction or Release().
 * @tparam Cleanup Move-constructible, non-throwing callable invoked as an lvalue.
 * @details Moving the guard transfers cleanup responsibility. Captured references must
 *          remain valid until cleanup or release.
 */
template <class Cleanup>
    requires(
        std::is_nothrow_move_constructible_v<Cleanup> && std::is_nothrow_destructible_v<Cleanup> &&
        std::is_nothrow_invocable_v<Cleanup&>)
class [[nodiscard]] ScopeExit final {
public:

    /**
     * @brief Arm a guard with the supplied cleanup.
     * @param cleanup Action to own and run at scope exit.
     */
    explicit constexpr ScopeExit(Cleanup cleanup) noexcept : cleanup_(std::move(cleanup)) {
    }

    /**
     * @brief Transfer responsibility from another guard.
     * @param other Guard to disarm.
     */
    constexpr ScopeExit(ScopeExit&& other) noexcept
        : cleanup_(std::move(other.cleanup_)), active_(std::exchange(other.active_, false)) {
    }

    /**
     * @brief Run the cleanup if it remains armed.
     */
    constexpr ~ScopeExit() noexcept {
        if (active_) {
            std::invoke(cleanup_);
        }
    }

    /**
     * @brief Disarm cleanup after responsibility has been transferred or fulfilled.
     */
    constexpr void Release() noexcept {
        active_ = false;
    }

private:

    /**
     * @brief Callable stored directly without an allocation.
     */
    [[no_unique_address]] Cleanup cleanup_;

    /**
     * @brief Whether this guard still owns the cleanup action.
     */
    bool active_ = true;
};

}  // namespace XOS::Common

#endif  // COMMON_FUNCTIONAL_SCOPE_EXIT_H
