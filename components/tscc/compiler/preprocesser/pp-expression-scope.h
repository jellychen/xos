/**
 * @file pp-expression-scope.h
 * @brief Restores preprocessing-number lexing policy after a directive finishes.
 */

#ifndef TSCC_PP_EXPRESSION_SCOPE_H
#define TSCC_PP_EXPRESSION_SCOPE_H

namespace XOS::TSCC::PP {

/**
 * @brief Enables complete preprocessing-number scanning for expressions and replacement lists.
 */
class ExpressionScope {
public:

    /**
     * @brief Enables the supplied policy while preserving its previous value.
     * @param enabled Borrowed policy flag that must outlive this guard.
     * @param active Whether this directive uses complete preprocessing-number spellings.
     */
    explicit ExpressionScope(bool& enabled, bool active = true)
        : enabled_(enabled), previous_(enabled) {
        enabled_ = active;
    }

    /**
     * @brief Restores the policy value even when directive processing exits early.
     */
    ~ExpressionScope() {
        enabled_ = previous_;
    }

private:

    /**
     * @brief Borrowed policy flag updated for the lifetime of this scope.
     */
    bool& enabled_;

    /**
     * @brief Policy value restored when this guard leaves scope.
     */
    bool previous_;
};

}

#endif
