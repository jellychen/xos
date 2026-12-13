/**
 * @file pp-macro-input.h
 * @brief Replays a macro replacement list and substitutes its argument streams.
 */

#ifndef TSCC_PP_MACRO_INPUT_H
#define TSCC_PP_MACRO_INPUT_H

#include "pp-input.h"
#include "pp-macro-symbol.h"

namespace XOS::TSCC::PP {

/**
 * @brief Replays a macro replacement list and substitutes its argument streams.
 */
class TPPContext::TMacroInput : public TInput {
public:

    /**
     * @brief Initializes macro replay state before its definition and argument streams are
     * attached.
     *
     * @param pp Non-null borrowed preprocessing context that owns the surrounding input stack.
     */
    TMacroInput(TPPContext* pp) : TInput(pp), prepaste_(false), postpaste_(false) {
    }

    /**
     * @brief Releases owned raw and prescanned macro-argument token streams. The scan path resets
     * the macro busy flag when replay finishes.
     */
    virtual ~TMacroInput() {
        for (size_t i = 0; i < args_.size(); ++i) {
            delete args_[i];
        }
        for (size_t i = 0; i < expanded_args_.size(); ++i) {
            delete expanded_args_[i];
        }
    }

    /**
     * @brief Reads a macro replacement token and substitutes parameter streams as required.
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

    /**
     * @brief Checks whether the active input is positioned before token pasting.
     *
     * @return True if the next replacement token participates in a paste; false for inputs without
     * pasting.
     */
    bool PeekPasting() override {
        return prepaste_;
    }

    /**
     * @brief Checks whether the next token can continue a non-spaced pasted token.
     *
     * @param a Atom or character code to compare with the next recorded token.
     * @return True if atom is an identifier followed without whitespace by a token that can
     * continue a paste.
     */
    bool PeekContinuedPasting(int a) override {
        return mac_->body_.PeekContinuedPasting(a);
    }

    /**
     * @brief Checks whether the current macro replacement list has been exhausted.
     *
     * @return True if the active macro body has no remaining replacement tokens; false for
     * non-macro inputs.
     */
    bool EndOfReplacementList() override {
        return mac_->body_.AtEnd();
    }

    /**
     * @brief Checks whether the active input is a macro expansion source.
     *
     * @return True for a macro-replacement input; false for other input kinds.
     */
    bool IsMacroInput() override {
        return true;
    }

    /**
     * @brief Borrowed macro definition whose replacement stream is currently being replayed.
     */
    MacroSymbol* mac_;

    /**
     * @brief Owned raw argument token streams, deleted when this macro input is destroyed.
     */
    TVector<TokenStream*> args_;

    /**
     * @brief Owned prescanned macro-argument token streams; entries may be null if expansion
     * failed.
     */
    TVector<TokenStream*> expanded_args_;

protected:

    /**
     * @brief Whether the next replacement token must be a paste operator.
     */
    bool prepaste_;

    /**
     * @brief Whether the previous replacement token was a paste operator.
     */
    bool postpaste_;
};

}  // namespace XOS::TSCC::PP

#endif
