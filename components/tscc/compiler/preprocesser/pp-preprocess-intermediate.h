/**
 * @file pp-preprocess-intermediate.h
 * @brief Supplies the minimal source-language hooks required by the preprocessor.
 */

#ifndef TSCC_PP_PREPROCESS_INTERMEDIATE_H
#define TSCC_PP_PREPROCESS_INTERMEDIATE_H

#include <cstddef>

namespace XOS::TSCC::PP {

/**
 * @brief Source language identifiers retained for preprocessing hooks.
 */
enum {
    /**
     * @brief GLSL or GLSL ES source language.
     */
    E_SH_SOURCE_GLSL,

    /**
     * @brief Retained upstream HLSL identifier; standalone requests never select it.
     */
    E_SH_SOURCE_HLSL
};

/**
 * @brief Supplies the minimal source-language hooks required by the preprocessor.
 */
struct PreprocessIntermediate {
    /**
     * @brief Returns the fixed GLSL source-language identifier used by this host.
     *
     * @return E_SH_SOURCE_GLSL, the fixed source language of this standalone host.
     */
    int GetSource() const {
        return E_SH_SOURCE_GLSL;
    }

    /**
     * @brief Accepts include metadata without constructing compiler intermediate representation.
     *
     * @param header_name Borrowed logical include filename; ignored by this standalone hook.
     * @param header_text Borrowed include bytes; ignored and never retained.
     * @param header_length Readable include byte count; ignored by this standalone hook.
     */
    void AddIncludeText(const char* header_name, const char* header_text, size_t header_length) {
    }
};

}  // namespace XOS::TSCC::PP

#endif
