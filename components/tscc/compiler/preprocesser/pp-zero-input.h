/**
 * @file pp-zero-input.h
 * @brief Emits integer zero for an undefined identifier in a conditional expression.
 */

#ifndef TSCC_PP_ZERO_INPUT_H
#define TSCC_PP_ZERO_INPUT_H

#include "pp-input.h"

namespace XOS::TSCC::PP {

/**
 * @brief Emits integer zero for an undefined identifier in a conditional expression.
 */
class TPPContext::TZeroInput : public TInput {
public:

    /**
     * @brief Creates an input that emits one integer-zero token.
     *
     * @param pp Non-null borrowed preprocessing context that owns the surrounding input stack.
     */
    TZeroInput(TPPContext* pp) : TInput(pp) {
    }

    /**
     * @brief Emits one integer-zero token, then reports end of input.
     *
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    virtual int Scan(TPpToken* ppToken) override;

    /**
     * @brief Rejects character access to this token-only input with a debug assertion.
     *
     * @return EndOfInput in builds with assertions disabled; debug builds assert because character
     * access is unsupported.
     */
    virtual int Getch() override {
        assert(0);
        return EndOfInput;
    }

    /**
     * @brief Rejects character access to this token-only input with a debug assertion.
     */
    virtual void Ungetch() override {
        assert(0);
    }
};

}  // namespace XOS::TSCC::PP

#endif
