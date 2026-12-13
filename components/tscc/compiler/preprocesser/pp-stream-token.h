/**
 * @file pp-stream-token.h
 * @brief Stores the spelling, numeric payload and spacing of one recorded token.
 */

#ifndef TSCC_PP_STREAM_TOKEN_H
#define TSCC_PP_STREAM_TOKEN_H

#include "pp-strings.h"

#include "pp-token-stream.h"

namespace XOS::TSCC::PP {

/**
 * @brief Stores the spelling, numeric payload and spacing of one recorded token.
 */
class TPPContext::TokenStream::Token {
public:

    /**
     * @brief Copies one token into a replayable stream record.
     *
     * @param atom Interned token or spelling identifier in the current atom table.
     * @param ppToken Borrowed token whose spelling, numeric payload and spacing are copied.
     */
    Token(int atom, const TPpToken& ppToken)
        : atom_(atom),
          space_(ppToken.space_),
          i64val_(ppToken.i64val_),
          name_(ppToken.name_),
          fully_expanded_(ppToken.fully_expanded_),
          loc_(ppToken.loc_) {
    }

    /**
     * @brief Restores this recorded token into the supplied output token.
     *
     * @param ppToken Output token; its metadata is cleared before restoring spelling, payload and
     * spacing and original source location.
     * @return The recorded token atom identifier.
     */
    int Get(TPpToken& ppToken) {
        ppToken.Clear();
        ppToken.loc_            = loc_;
        ppToken.fully_expanded_ = fully_expanded_;
        ppToken.space_          = space_;
        ppToken.i64val_         = i64val_;
        snprintf(ppToken.name_, sizeof(ppToken.name_), Text::kStringFormat, name_.c_str());
        return atom_;
    }

    /**
     * @brief Checks whether the recorded token has a particular atom identifier.
     *
     * @param a Atom or character code to compare with the next recorded token.
     * @return True if the stored atom equals a.
     */
    bool IsAtom(int a) const {
        return atom_ == a;
    }

    /**
     * @brief Returns the recorded atom identifier.
     *
     * @return Stored atom identifier.
     */
    int GetAtom() const {
        return atom_;
    }

    /**
     * @brief Checks whether the token immediately follows its predecessor without whitespace.
     *
     * @return True if no whitespace preceded the recorded token.
     */
    bool NonSpaced() const {
        return !space_;
    }

protected:

    /**
     * @brief Retains an inaccessible default constructor for stream-token records.
     */
    Token() {
    }

    /**
     * @brief Interned token kind stored in this recorded token.
     */
    int atom_;

    /**
     * @brief Whether whitespace or a removed comment preceded this token.
     */
    bool space_;

    /**
     * @brief Integer token payload storage; interpret only for matching token kinds.
     */
    long long i64val_;

    /**
     * @brief Pool-backed copy of the recorded token spelling.
     */
    TString name_;

    /**
     * @brief Whether this spelling was observed while its macro was disabled; preserved through
     * argument replay.
     */
    bool fully_expanded_;

    /**
     * @brief Original token location, used by argument streams that preserve source provenance.
     */
    TSourceLoc loc_;
};

}  // namespace XOS::TSCC::PP

#endif
