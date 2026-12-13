/**
 * @file pp-marker-input.h
 * @brief Emits a private boundary marker while prescanning a macro argument.
 */

#ifndef TSCC_PP_MARKER_INPUT_H
#define TSCC_PP_MARKER_INPUT_H

#include "pp-input.h"

namespace XOS::TSCC::PP {

/**
 * @brief Emits a private boundary marker while prescanning a macro argument.
 */
class TPPContext::TMarkerInput : public TInput {
public:

    /**
     * @brief Creates a single-use marker delimiting a prescanned argument.
     *
     * @param pp Non-null borrowed preprocessing context that owns the surrounding input stack.
     */
    TMarkerInput(TPPContext* pp) : TInput(pp) {
    }

    /**
     * @brief Emits one prescan boundary marker, then reports end of input.
     *
     * @param token Non-null token storage read and updated with spelling, payload, spacing and
     * source location as scanning proceeds.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    virtual int Scan(TPpToken* token) override {
        if (done_) {
            return EndOfInput;
        }
        done_ = true;

        return marker_;
    }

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

    /**
     * @brief Private end-of-argument sentinel; never emitted as a shader token.
     */
    static const int marker_ = -3;
};

}  // namespace XOS::TSCC::PP

#endif
