/**
 * @file program-diagnostic.h
 * @brief Reports an owned diagnostic from shader semantic or link validation.
 */

#ifndef GLSL_PROGRAM_DIAGNOSTIC_H
#define GLSL_PROGRAM_DIAGNOSTIC_H

#include "../ast/ir-shader-stage.h"
#include "../ast/ir-source-span.h"
#include <string>

namespace GLSL {

/**
 * @brief First validation failure, with a message and location that outlive the program view.
 */
struct ProgramDiagnostic {
    /**
     * @brief Identifies the failed check independently of the diagnostic text.
     */
    enum class Code {
        INVALID_PROGRAM,
        UNKNOWN_SYMBOL,
        UNRESOLVED_CALL,
        CONFLICTING_FUNCTION_DECLARATION,
        DUPLICATE_FUNCTION_DEFINITION,
        TYPE_MISMATCH,
        NOT_WRITABLE,
        INVALID_ENTRY_POINT,
        MISSING_FUNCTION_DEFINITION,
        RECURSIVE_CALL,
        INVALID_STAGE_SET,
        MISSING_STAGE_OUTPUT,
        INTERFACE_MISMATCH,
    };

    /**
     * @brief Failed validation rule.
     */
    Code code_ = Code::INVALID_PROGRAM;

    /**
     * @brief Human-readable explanation, including the relevant name when available.
     */
    std::string message_;

    /**
     * @brief Logical filename or the supplied source name, if available.
     */
    std::string file_;

    /**
     * @brief Shader stage associated with the failure, or EShLangCount when unavailable.
     */
    IrShaderStage stage_ = IrShaderStage::EShLangCount;

    /**
     * @brief Logical source-string number after #line remapping.
     */
    int source_index_ = 0;

    /**
     * @brief Logical line after #line remapping, or zero for a file-level diagnostic.
     */
    int line_ = 0;

    /**
     * @brief Column reported by the parser, or zero for a file-level diagnostic.
     */
    int column_ = 0;

    /**
     * @brief Byte range in the preprocessed text addressed by the AST.
     */
    IrSourceSpan span_;
};

}

#endif
