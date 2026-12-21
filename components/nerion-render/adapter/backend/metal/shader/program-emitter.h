/**
 * @file program-emitter.h
 * @brief Translate a frozen scalar program into Metal material functions.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_METAL_SHADER_PROGRAM_EMITTER_H
#define NXR_RENDER_ADAPTER_BACKEND_METAL_SHADER_PROGRAM_EMITTER_H

#include "../../../../svm/program.h"

#include <string>

namespace XOS::Nerion::Detail {

/**
 * @brief Generate the local definitions of a forward fragment channel.
 * @param program Validated program for a single output.
 * @return Compiler-controlled source with scalar literals supplied as uniforms.
 * @throws std::domain_error If the program uses an unsupported stage instruction.
 */
[[nodiscard]] std::string EmitMetalProgram(const ShaderProgram& program);

/**
 * @brief Generate switch cases covering the same operations as specialized Metal fragments.
 * @return Case labels and assignments for the shared fragment interpreter.
 * @throws std::domain_error When a new instruction has no Metal expression.
 */
[[nodiscard]] std::string EmitMetalCases();

}  // namespace XOS::Nerion::Detail

#endif
