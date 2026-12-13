/**
 * @file pp-token.h
 * @brief Stores one preprocessing token, its spelling, location and numeric payload.
 */

#ifndef TSCC_PP_TOKEN_H
#define TSCC_PP_TOKEN_H

#include "pp-common-types.h"

namespace XOS::TSCC::PP {

/**
 * @brief Stores one preprocessing token, its spelling, location and numeric payload.
 */
class TPpToken {
public:

    /**
     * @brief Creates an empty preprocessing token by clearing all shared metadata.
     */
    TPpToken() {
        Clear();
    }

    /**
     * @brief Resets token metadata, numeric storage and spelling to an empty state.
     */
    void Clear() {
        leading_non_horizontal_ = false;
        space_                  = false;
        i64val_                 = 0;
        loc_.Init();
        name_[0]        = 0;
        fully_expanded_ = false;
    }

    /**
     * @brief Compares token spacing, spelling and numeric representation; source locations are
     * ignored.
     *
     * @param right Token compared by spelling, spacing and stored numeric representation.
     * @return True if both operands have equal spelling, spacing and numeric representation; false
     * otherwise.
     */
    bool operator==(const TPpToken& right) const {
        return space_ == right.space_ && ival_ == right.ival_ && dval_ == right.dval_ &&
               i64val_ == right.i64val_ && strncmp(name_, right.name_, MaxTokenLength) == 0;
    }

    /**
     * @brief Compares token spacing, spelling and numeric representation; source locations are
     * ignored.
     *
     * @param right Token compared by spelling, spacing and stored numeric representation.
     * @return True if both operands differ in spelling, spacing or numeric representation; false
     * otherwise.
     */
    bool operator!=(const TPpToken& right) const {
        return !operator==(right);
    }

    /**
     * @brief Source location associated with the token or physical source strings.
     */
    TSourceLoc loc_;

    /**
     * @brief Whether whitespace or a removed comment preceded this token.
     */
    bool space_;

    /**
     * @brief Whether vertical whitespace precedes a directive marker on its physical line.
     */
    bool leading_non_horizontal_;

    /**
     * @brief Whether this token must be protected from another round of macro expansion.
     */
    bool fully_expanded_;

    union {
        /**
         * @brief Integer token payload; interpret only for matching integer token kinds.
         */
        int ival_;

        /**
         * @brief Floating-point token payload; interpret only for matching floating-point token
         * kinds.
         */
        double dval_;

        /**
         * @brief Integer token payload storage; interpret only for matching token kinds.
         */
        long long i64val_;
    };

    /**
     * @brief NUL-terminated token spelling buffer; holds at most MaxTokenLength characters plus its
     * terminator.
     */
    char name_[MaxTokenLength + 1];
};

}  // namespace XOS::TSCC::PP

#endif
