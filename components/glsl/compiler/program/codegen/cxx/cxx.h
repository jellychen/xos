/**
 * @file cxx.h
 * @brief Declares the C++17 source backend.
 */

#ifndef GLSL_CODEGEN_CXX_H
#define GLSL_CODEGEN_CXX_H

#include "../codegen.h"

namespace GLSL {

/**
 * @brief Emits a C++17 shader with typed input and output records and a Run function.
 */
class CxxCodegen final : public Codegen {
public:

    /**
     * @brief Generates an independent C++17 translation unit.
     * @param program Parsed shader program.
     * @param source Destination C++ source.
     * @param diagnostic Optional diagnostic with AST coordinates.
     * @return True when the shader has a supported C++ translation.
     */
    [[nodiscard]] bool Generate(
        const Program& program,
        std::string&   source,
        Diagnostic*    diagnostic = nullptr) const override;
};

}

#endif
