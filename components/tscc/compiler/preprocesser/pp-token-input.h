/**
 * @file pp-token-input.h
 * @brief Replays a recorded token stream with pasting and expansion state.
 */

#ifndef TSCC_PP_TOKEN_INPUT_H
#define TSCC_PP_TOKEN_INPUT_H

#include "pp-input.h"
#include "pp-macro-symbol.h"

namespace XOS::TSCC::PP {

/**
 * @brief Replays a recorded token stream with pasting and expansion state.
 */
class TPPContext::TTokenInput : public TInput {
public:

    /**
     * @brief Binds a replay stream with inherited pasting and expansion flags.
     *
     * @param pp Non-null borrowed preprocessing context that owns the surrounding input stack.
     * @param t Non-null borrowed replay stream; must outlive the corresponding input.
     * @param prepasting Whether the final token inherits a paste from its enclosing replacement
     * stream.
     * @param expanded Whether tokens in the replayed stream have already undergone macro expansion.
     */
    TTokenInput(TPPContext* pp, TokenStream* t, bool prepasting, bool expanded)
        : TInput(pp), tokens_(t), last_token_pastes_(prepasting), pre_expanded_(expanded) {
    }

    /**
     * @brief Replays a token stream and restores macro expansion and pasting metadata.
     *
     * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the
     * active operation determines which token fields are updated.
     * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
     * exhausted.
     */
    virtual int Scan(TPpToken* ppToken) override {
        int        token         = tokens_->GetToken(pp_->parse_context_, ppToken);
        const bool inhibited     = ppToken->fully_expanded_;
        ppToken->fully_expanded_ = ppToken->fully_expanded_ || pre_expanded_;
        if (tokens_->AtEnd() && token == PP_ATOM_IDENTIFIER) {
            int          macroAtom = pp_->atom_strings_.GetAtom(ppToken->name_);
            MacroSymbol* macro     = macroAtom == 0 ? nullptr : pp_->LookupMacroDef(macroAtom);
            if (macro && macro->function_like_ && !macro->busy_) {
                ppToken->fully_expanded_ = inhibited;
            }
        }
        return token;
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
     * @brief Checks whether the active input is positioned before token pasting.
     *
     * @return True if the next replacement token participates in a paste; false for inputs without
     * pasting.
     */
    virtual bool PeekPasting() override {
        return tokens_->PeekTokenizedPasting(last_token_pastes_);
    }

    /**
     * @brief Checks whether the next token can continue a non-spaced pasted token.
     *
     * @param a Atom or character code to compare with the next recorded token.
     * @return True if atom is an identifier followed without whitespace by a token that can
     * continue a paste.
     */
    bool PeekContinuedPasting(int a) override {
        return tokens_->PeekContinuedPasting(a);
    }

protected:

    /**
     * @brief Borrowed replacement token stream being replayed by this input.
     */
    TokenStream* tokens_;

    /**
     * @brief Whether the final token must participate in a paste inherited from its caller.
     */
    bool last_token_pastes_;

    /**
     * @brief Whether tokens were already prescanned before this replay input was created.
     */
    bool pre_expanded_;
};

}  // namespace XOS::TSCC::PP

#endif
