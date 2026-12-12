/**
 * @file opt-pass.h
 * @brief Defines the contract of an in-place AST optimization pass.
 */

#ifndef GLSL_OPT_PASS_H
#define GLSL_OPT_PASS_H

namespace GLSL {

class IrArena;
class IrNode;

/**
 * @brief Rewrites an arena-owned AST and optionally replaces its root.
 *
 * Each invocation borrows the root and arena. Replacement nodes must be allocated in the
 * supplied arena and detached before they become the root. Passes never reclaim individual
 * nodes. Borrowed trees and all their metadata must remain valid until the pass returns.
 */
class OptPass {
public:

    /**
     * @brief Releases any state owned by the concrete pass.
     */
    virtual ~OptPass() = default;

    /**
     * @brief Runs one transformation on a detached root.
     * @param root Mutable AST root.
     * @param arena Pool whose lifetime covers both the original tree and replacements.
     * @return Detached root to pass on, or null when the whole tree is removed.
     */
    [[nodiscard]] virtual IrNode* Run(IrNode& root, IrArena& arena) const = 0;
};

}

#endif
