/**
 * @file pp-preprocess-options.h
 * @brief Configures fallback language selection and supported extension names.
 */

#ifndef GLSL_PP_PREPROCESS_OPTIONS_H
#define GLSL_PP_PREPROCESS_OPTIONS_H

#include <stdbool.h>
#include <stddef.h>
#include "../common/glsl-target.h"
#include "pp-preprocess-define.h"

/**
 * @brief Configures fallback language selection and supported extension names.
 */
typedef struct GLSLPreprocessOptions {
    /**
     * @brief Selects the ES profile when no version directive is present. The fallback version is
     * 100 for ES and 110 for desktop unless default_version_ overrides it.
     */
    bool gles_;

    /**
     * @brief Fallback language version. Zero selects the mode default; an explicit version
     * directive takes priority.
     */
    int default_version_;

    /**
     * @brief Borrowed array of supported extension names. May be null only when extension_count_ is
     * zero; names must be valid GL_-prefixed identifiers and remain valid for the call.
     */
    const char* const* extensions_;

    /**
     * @brief Number of supported extension names. Must not exceed the number of entries in
     * extensions_.
     */
    size_t extension_count_;

    /**
     * @brief Defer language-version and extension-support validation to the downstream compiler.
     * Directive syntax is still checked.
     */
    bool preprocess_only_;

    /**
     * @brief Use Mesa glcpp host rules: preserve extension directives, accept preprocessing numbers
     * and macro-generated defined, and expand location built-ins before pasting.
     */
    bool mesa_compatibility_;

    /**
     * @brief Match pinned glslang preprocessing validation and built-in extension capabilities.
     * Default false preserves strict project policies; this does not enable deferred validation.
     */
    bool glslang_compatibility_;

    /**
     * @brief Shader stage for compatibility checks: vertex=0, fragment=1, geometry=2,
     * tessellation control/evaluation=3/4, compute=5, ray stages=6..11, mesh/task=12/13.
     */
    int stage_;

    /**
     * @brief Leave backslash-newline sequences unspliced, including inside comments. Overrides all
     * continuation policies.
     */
    bool disable_line_continuations_;

    /**
     * @brief Splice backslash-newline in line comments even in older language versions, as required
     * by WebGL source processing.
     */
    bool allow_comment_continuations_;

    /**
     * @brief Reject macro-generated defined operators for hosts such as the WebGL validator.
     */
    bool reject_macro_defined_;

    /**
     * @brief Borrowed set of external object-like macro definitions, or null when define_count_ is
     * zero. Names must be unique; definitions are installed before user source without changing
     * its line or source-string numbers. Each allow_override_ controls source replacement.
     */
    const GLSLPreprocessDefine* defines_;

    /**
     * @brief Number of entries available in defines_; zero installs no external definitions.
     */
    size_t define_count_;

    /**
     * @brief True rejects active #include directives. False, the zero-initialized default, permits
     * includes after the source enables the required GLSL inclusion extension.
     */
    bool disable_includes_;

    /**
     * @brief Borrowed include search directories, in priority order; null if count is zero.
     */
    const char* const* include_directories_;

    /**
     * @brief Number of entries in include_directories_.
     */
    size_t include_directory_count_;

    /**
     * @brief Borrowed root source path used to resolve quoted relative includes; null uses cwd.
     */
    const char* source_name_;

    /**
     * @brief Maximum active include depth; zero selects 64. Guarded reinclusion is permitted.
     */
    size_t max_include_depth_;

    /**
     * @brief Re-escape decoded string tokens for a consumer that lexes the emitted source.
     * Default false preserves historical preprocessing text, including reference-compatible bytes.
     */
    bool escape_output_strings_;

    /**
     * @brief Separates pragma operands and retained directive lines for a downstream parser.
     */
    bool separate_pragma_tokens_;

    /**
     * @brief Selects target-dependent predefines and SPIR-V language checks.
     */
    GLSLTarget target_;
} GLSLPreprocessOptions;

#endif
