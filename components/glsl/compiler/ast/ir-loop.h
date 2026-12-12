/**
 * @file ir-loop.h
 * @brief Loop children use BODY, optional CONDITION and optional TERMINAL; absent condition means
 * true.
 */

#ifndef GLSL_IR_LOOP_H
#define GLSL_IR_LOOP_H

#include "ir-node.h"

namespace GLSL {

/**
 * @brief Loop children use BODY, optional CONDITION and optional TERMINAL; absent condition means
 * true.
 *
 * @par GLSL examples
 * @code{.glsl}
 * for (int i = 0; i < count; ++i) { sum += samples[i]; }
 * while (remaining > 0) { --remaining; }
 * do { ++attempts; } while (attempts < limit);
 * @endcode
 * The for-loop uses i < count as CONDITION and ++i as TERMINAL, with its initializer preceding it
 * in the enclosing FOR_STATEMENT aggregate. first_ chooses a test before BODY for for and while,
 * or a test after BODY for do-while.
 */
class IrLoop final : public IrNode {
public:

    /**
     * @brief Concrete family tag used by IrNode::As.
     */
    static constexpr IrNodeKind KIND = IrNodeKind::LOOP;

    /**
     * @brief Initializes a detached loop.
     * @param test_first True for a pre-test loop, false for do-while.
     */
    explicit IrLoop(bool test_first = true) noexcept : IrNode(KIND), first_(test_first) {
    }

    /**
     * @brief Sets the don't-unroll hint and clears peel and partial-unroll hints.
     */
    void SetDontUnroll() noexcept {
        dont_unroll_   = true;
        peel_count_    = 0;
        partial_count_ = 0;
    }

    /**
     * @brief Sets the peel-count hint and clears the don't-unroll hint.
     * @param count Number of iterations to peel.
     */
    void SetPeelCount(unsigned int count) noexcept {
        peel_count_  = count;
        dont_unroll_ = false;
    }

    /**
     * @brief Sets the partial-unroll hint and clears the don't-unroll hint.
     * @param count Partial-unroll factor.
     */
    void SetPartialCount(unsigned int count) noexcept {
        partial_count_ = count;
        dont_unroll_   = false;
    }

    /**
     * @brief True for while/for tests, false for do-while; for initialization is a preceding
     * sequence node.
     */
    bool first_ = true;

    /**
     * @brief Requests loop unrolling.
     */
    bool unroll_ = false;

    /**
     * @brief Requests retention of the loop.
     */
    bool dont_unroll_ = false;

    /**
     * @brief Loop dependency hint; 0xFFFFFFFF is the upstream infinite-dependency sentinel.
     */
    unsigned int dependency_ = 0;

    /**
     * @brief Minimum iteration count.
     */
    unsigned int min_iterations_ = 0;

    /**
     * @brief Maximum iteration count; 0xFFFFFFFF is the upstream unbounded sentinel.
     */
    unsigned int max_iterations_ = 0xFFFFFFFF;

    /**
     * @brief Guaranteed iteration-count multiple.
     */
    unsigned int iteration_multiple_ = 1;

    /**
     * @brief Requested number of peeled iterations.
     */
    unsigned int peel_count_ = 0;

    /**
     * @brief Requested partial-unroll factor.
     */
    unsigned int partial_count_ = 0;
};

}  // namespace GLSL

#endif
