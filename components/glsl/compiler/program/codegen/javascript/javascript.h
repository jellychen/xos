/**
 * @file javascript.h
 * @brief Emits an ECMAScript 5 function that evaluates one GLSL shader invocation.
 */

#ifndef GLSL_CODEGEN_JAVASCRIPT_H
#define GLSL_CODEGEN_JAVASCRIPT_H

#include "../codegen.h"

namespace GLSL {

/**
 * @brief Translates typed shader nodes into an ES5 function expression.
 *
 * Evaluating the text yields a function taking a dictionary of named shader inputs and an
 * optional dictionary of host built-ins. Each call evaluates main with fresh shader storage
 * and returns an object with outputs and discarded properties.
 */
class JavaScriptCodegen final : public Codegen {
public:

    /**
     * @brief Emits portable ES5 without module loading or typed-array requirements.
     * @param program Parsed GLSL or GLSL ES program.
     * @param source Destination JavaScript source.
     * @param diagnostic Optional error and originating AST location.
     * @return True when all executable nodes and types have a supported translation.
     */
    [[nodiscard]] bool Generate(
        const Program& program,
        std::string&   source,
        Diagnostic*    diagnostic = nullptr) const override;
};

}

#endif
