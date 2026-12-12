/**
 * @file function.h
 * @brief Lowers function definitions, initializers and structured control flow.
 */

#ifndef XOS_GLSL_EMITTER_SPIR_V_FUNCTION_H
#define XOS_GLSL_EMITTER_SPIR_V_FUNCTION_H

#include "module.h"

namespace XOS::Glsl::Detail {

/**
 * @brief Emits a function with parameters copied into writable local storage.
 * @param module Translation state.
 * @param declaration Definition with a body.
 * @throws Codegen::Diagnostic For unsupported parameter passing.
 */
void Function(Module& module, const Declaration& declaration);

}

#endif
