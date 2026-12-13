/**
 * @file pp-ungot-token-input.h
 * @brief Replays a single token that was pushed back by the preprocessor.
 */

#ifndef TSCC_PP_UNGOT_TOKEN_INPUT_H
#define TSCC_PP_UNGOT_TOKEN_INPUT_H

#include "pp-input.h"

namespace XOS::TSCC::PP {

/**
 * @brief Replays a single token that was pushed back by the preprocessor.
 */
class TPPContext::TUngotTokenInput : public TInput {
public:

    /**
     * @brief Copies one token and its kind for a single replay.
     *
     * @param pp Non-null borrowed preprocessing context that owns the surrounding input stack.
     * @param t Token kind saved for the next scan call.
     * @param p Non-null borrowed token copied into this replay input; the original may be released
     * after construction.
     */
    TUngotTokenInput(TPPContext* pp, int t, TPpToken* p) : TInput(pp), token_(t), lval_(*p) {
    }

    /**
     * @brief Replays the saved token once, then reports end of input.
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

protected:

    /**
     * @brief Preprocessing token kind handled by this record.
     */
    int token_;

    /**
     * @brief Saved token value and spelling returned by a single-token replay input.
     */
    TPpToken lval_;
};

}  // namespace XOS::TSCC::PP

#endif
