/**
 * @file pp-preprocess-define.h
 * @brief Describes one externally supplied object-like macro and its override policy.
 */

#ifndef TSCC_PP_PREPROCESS_DEFINE_H
#define TSCC_PP_PREPROCESS_DEFINE_H

#include <stdbool.h>

/**
 * @brief Initializes a C or C++ macro definition with source overrides enabled.
 * @param name Borrowed NUL-terminated macro identifier.
 * @param replacement Borrowed replacement text; null selects the integer 1.
 */
#define TSCC_PREPROCESS_DEFINE_INIT(name, replacement) {name, replacement, true}

/**
 * @brief Configures one borrowed host macro; the name and replacement must outlive the request.
 *
 * C++ aggregate initialization defaults to allowing source overrides. C callers should use
 * TSCC_PREPROCESS_DEFINE_INIT or explicitly initialize allow_override_ to true for that default.
 */
typedef struct TSCCPreprocessDefine {
    /**
     * @brief Non-null macro identifier; duplicate or predefined builtin names are rejected.
     */
    const char* name_;

    /**
     * @brief NUL-terminated replacement text; null means 1 and an empty string means an empty
     * macro. Newlines, unterminated comments or strings and unquoted backslashes are rejected.
     */
    const char* value_;

    /**
     * @brief Whether source may replace or undefine this macro. False rejects every active
     * #define or #undef of this name, including identical redefinitions, without modifying it.
     */
#ifdef __cplusplus
    bool allow_override_ = true;
#else
    bool allow_override_;
#endif
} TSCCPreprocessDefine;

#endif
