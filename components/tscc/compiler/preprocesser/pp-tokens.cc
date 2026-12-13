/**
 * @file pp-tokens.cc
 * @brief Token stream serialization and macro-argument input substitution.
 */

#include "pp-strings.h"

#include <cassert>
#include <cctype>
#include <cstdlib>
#include <cstring>

#include "pp-internal.h"
#include "pp-tokens.h"

namespace XOS::TSCC::PP {

/**
 * @brief Appends a token and its spelling to a recorded replacement stream.
 *
 * @param atom Interned token or spelling identifier in the current atom table.
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 */
void TPPContext::TokenStream::PutToken(int atom, TPpToken* ppToken) {
    TokenStream::Token streamToken(atom, *ppToken);
    stream_.push_back(streamToken);
}

/**
 * @brief Reads a recorded token and applies preprocessing context checks.
 *
 * @param parseContext Borrowed host context providing diagnostics and language settings.
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::TokenStream::GetToken(TParseContextBase& parseContext, TPpToken* ppToken) {
    if (AtEnd()) {
        return EndOfInput;
    }

    int atom = stream_[current_pos_++].Get(*ppToken);
    if (!preserve_locations_ || parseContext.glslang_compatibility_) {
        ppToken->loc_ = parseContext.GetCurrentLoc();
    }

    if (atom == '#') {
        if (PeekToken('#')) {
            parseContext.RequireProfile(ppToken->loc_, ~E_ES_PROFILE, Text::kTokenPasting);
            parseContext.ProfileRequires(
                ppToken->loc_, ~E_ES_PROFILE, 130, nullptr, Text::kTokenPasting);
            current_pos_++;
            atom = PP_ATOM_PASTE;
        }
    }

    return atom;
}

/**
 * @brief Checks for a following paste operator or an inherited end-of-stream paste.
 *
 * @param lastTokenPastes Whether the final stream token inherits a paste from its enclosing stream.
 * @return True if a paste operator follows, including a paste inherited at the end of this stream.
 */
bool TPPContext::TokenStream::PeekTokenizedPasting(bool lastTokenPastes) {
    size_t savePos = current_pos_;

    while (PeekToken(' ')) {
        ++current_pos_;
    }

    if (PeekToken(PP_ATOM_PASTE)) {
        current_pos_ = savePos;
        return true;
    }

    if (!lastTokenPastes) {
        return false;
    }

    savePos         = current_pos_;
    bool moreTokens = false;
    do {
        if (AtEnd()) {
            break;
        }

        if (!PeekToken(' ')) {
            moreTokens = true;
            break;
        }
        ++current_pos_;
    } while (true);
    current_pos_ = savePos;

    return !moreTokens;
}

/**
 * @brief Checks whether the next non-space tokens form an unprocessed paste operator.
 *
 * @return True if the next non-space recorded tokens form an unprocessed paste operator.
 */
bool TPPContext::TokenStream::PeekUntokenizedPasting() {
    size_t savePos = current_pos_;

    while (PeekToken(' ')) {
        ++current_pos_;
    }

    bool pasting = false;
    if (PeekToken('#')) {
        ++current_pos_;
        if (PeekToken('#')) {
            pasting = true;
        }
    }

    current_pos_ = savePos;

    return pasting;
}

/**
 * @brief Pushes a replayable token stream with the requested pasting and expansion state.
 *
 * @param ts Borrowed token stream; must remain valid until the pushed input is removed.
 * @param prepasting Whether the final token inherits a paste from its enclosing replacement stream.
 * @param expanded Whether tokens in the replayed stream have already undergone macro expansion.
 */
void TPPContext::PushTokenStreamInput(TokenStream& ts, bool prepasting, bool expanded) {
    PushInput(new TTokenInput(this, &ts, prepasting, expanded));
    ts.Reset();
}

/**
 * @brief Replays the saved token once, then reports end of input.
 *
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 * @return Next token code, newline at a directive boundary, or EndOfInput when the input is
 * exhausted.
 */
int TPPContext::TUngotTokenInput::Scan(TPpToken* ppToken) {
    if (done_) {
        return EndOfInput;
    }

    int ret  = token_;
    *ppToken = lval_;
    done_    = true;

    return ret;
}

/**
 * @brief Pushes a single token back onto the preprocessing input stack.
 *
 * @param token Current token code; punctuation uses its character code and other tokens use PP_ATOM
 * values.
 * @param ppToken Token storage used while scanning. Pointer arguments must be non-null; the active
 * operation determines which token fields are updated.
 */
void TPPContext::UngetToken(int token, TPpToken* ppToken) {
    PushInput(new TUngotTokenInput(this, token, ppToken));
}

}
