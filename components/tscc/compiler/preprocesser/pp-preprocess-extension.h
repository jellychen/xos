/**
 * @file pp-preprocess-extension.h
 * @brief Public C record for an extension directive owned by a preprocessing result.
 */

#ifndef TSCC_PP_PREPROCESS_EXTENSION_H
#define TSCC_PP_PREPROCESS_EXTENSION_H

#include <stdint.h>

/**
 * @brief Owns the strings and position of one active extension directive.
 */
typedef struct TSCCPreprocessExtension {
    /**
     * @brief Owned extension name; released with tscc_preprocess_result_destroy.
     */
    char* name_;

    /**
     * @brief Owned requested behavior; released with tscc_preprocess_result_destroy.
     */
    char* behavior_;

    /**
     * @brief Owned logical filename or source number; released with the result.
     */
    char* source_;

    /**
     * @brief Logical line at which this directive occurred.
     */
    int64_t line_;
} TSCCPreprocessExtension;

#endif
