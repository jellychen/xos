/**
 * @file lex-options.h
 * @brief Provides allocation-free lexical configuration independent of preprocessing.
 */

#ifndef GLSL_LEX_OPTIONS_H
#define GLSL_LEX_OPTIONS_H

#include <cstdint>
#include "../common/glsl-target.h"
#include "lex-profile.h"
#include "lex-extension-set.h"

namespace GLSL {

/**
 * @brief Configures lexical recognition for raw or preprocessed source bytes.
 */
struct LexOptions {
    /**
     * @brief Initial language family, updated by a recognized #version directive.
     */
    LexProfile profile_ = LexProfile::GLSL;

    /**
     * @brief Initial version, updated by #version; zero selects desktop 110 or ESSL 100.
     */
    std::uint16_t version_ = 460;

    /**
     * @brief Return whitespace, comments and standalone line continuations when true.
     */
    bool emit_trivia_ = false;

    /**
     * @brief Return eligible # lines as single tokens and apply #version and #extension metadata.
     */
    bool allow_directives_ = true;

    /**
     * @brief Remove original backslash/newline pairs in versions that support continuations.
     */
    bool splice_lines_ = true;

    /**
     * @brief Matches pinned glslang keyword acceptance and scanner limits, including legacy quirks.
     * False selects the reviewed core-specification policy. Extension activation is separate.
     */
    bool glslang_compatible_ = true;

    /**
     * @brief Distinguishes vertex-only lexical availability from other shader stages.
     */
    bool vertex_stage_ = true;

    /**
     * @brief Client environment for target-dependent keywords such as separate texture types.
     */
    GLSLTarget target_ = GLSL_TARGET_SOURCE;

    /**
     * @brief Fixed extension state applied initially and updated by retained extension directives.
     */
    LexExtensionSet extensions_;
};
}
#endif
