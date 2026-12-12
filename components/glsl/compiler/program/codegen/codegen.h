/**
 * @file codegen.h
 * @brief Declares the interface shared by AST code generation backends.
 */

#ifndef GLSL_CODEGEN_H
#define GLSL_CODEGEN_H

#include "../../ast/ir-source-span.h"
#include <string>

namespace GLSL {

class Program;

/**
 * @brief Translates a compiled GLSL program to source code for one target language.
 */
class Codegen {
public:

    /**
     * @brief Describes the first node that the selected backend cannot translate.
     */
    struct Diagnostic {
        /**
         * @brief Human-readable failure reason.
         */
        std::string message_;

        /**
         * @brief Logical source filename supplied by the AST or compiled program.
         */
        std::string file_;

        /**
         * @brief Logical source-string index, including remapping by a #line directive.
         */
        int source_index_ = 0;

        /**
         * @brief Logical line, or zero for an error affecting the entire shader.
         */
        int line_ = 0;

        /**
         * @brief Column in the parser's source coordinates.
         */
        int column_ = 0;

        /**
         * @brief Byte range in the preprocessed source.
         */
        IrSourceSpan span_;
    };

    /**
     * @brief Destroys the concrete backend through the shared interface.
     */
    virtual ~Codegen() = default;

    /**
     * @brief Generates source from the typed AST in a compiled program.
     * @param program Borrowed compiled shader valid throughout the call.
     * @param source Destination to replace on success.
     * @param diagnostic Optional owned failure detail, cleared on success.
     * @return True on success. A failed translation preserves the previous source.
     */
    [[nodiscard]] virtual bool Generate(
        const Program& program,
        std::string&   source,
        Diagnostic*    diagnostic = nullptr) const = 0;
};

}

#endif
