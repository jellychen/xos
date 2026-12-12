/**
 * @file program-semantic-checker.h
 * @brief Validates typed shader trees and checks interfaces between graphics stages.
 */

#ifndef GLSL_PROGRAM_SEMANTIC_CHECKER_H
#define GLSL_PROGRAM_SEMANTIC_CHECKER_H

#include "program-diagnostic.h"
#include <cstddef>
#include <optional>

namespace GLSL {

class Program;

/**
 * @brief Read-only shader validation with scratch storage owned by each invocation.
 */
class ProgramSemanticChecker final {
public:

    /**
     * @brief Examines expression types, writable operands and function declarations and calls.
     * @param program Valid translation unit and its source metadata.
     * @return First semantic error, or an empty optional when the checked rules pass.
     */
    [[nodiscard]] static std::optional<ProgramDiagnostic> CheckSemantics(const Program& program);

    /**
     * @brief Also checks entry points, call graphs and adjacent graphics stage interfaces.
     * @param programs Borrowed array of complete stage programs, in any order.
     * @param count Number of programs, with one translation unit per stage.
     * @return First validation or link error, or an empty optional when the checked rules pass.
     */
    [[nodiscard]] static std::optional<ProgramDiagnostic> CheckLink(
        const Program* programs,
        std::size_t    count);
};

}

#endif
