/**
 * @file pp-depth-guard.h
 * @brief Balances macro expansion depth when control leaves a recursive expansion.
 */

#ifndef TSCC_PP_DEPTH_GUARD_H
#define TSCC_PP_DEPTH_GUARD_H

namespace XOS::TSCC::PP {

/**
 * @brief Balances macro expansion depth when control leaves a recursive expansion.
 */
struct DepthGuard {
    /**
     * @brief Borrowed expansion-depth counter, incremented on construction and decremented on
     * destruction.
     */
    int& depth_;

    /**
     * @brief Increments the shared recursion counter and arranges to decrement it on scope exit.
     *
     * @param d_ Shared expansion-depth counter; incremented on entry and decremented on
     * destruction.
     */
    explicit DepthGuard(int& d_) : depth_(d_) {
        ++depth_;
    }

    /**
     * @brief Decrements the shared macro expansion counter when this scope exits.
     */
    ~DepthGuard() {
        --depth_;
    }
};

}  // namespace XOS::TSCC::PP

#endif
