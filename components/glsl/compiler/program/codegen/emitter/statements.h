/**
 * @file statements.h
 * @brief Preserves declaration order, scoped control flow and entry point return semantics.
 */

#ifndef XOS_GLSL_EMITTER_STATEMENTS_H
#define XOS_GLSL_EMITTER_STATEMENTS_H

#include "source.h"

namespace XOS::Glsl::Detail::Source {

/**
 * @brief Emits a complete prototype or definition and restores function state.
 * @param writer Current translation.
 * @param declaration Program declaration.
 * @throws Codegen::Diagnostic For a missing body.
 */
void WriteFunction(Writer& writer, const Declaration& declaration);

}

#endif
