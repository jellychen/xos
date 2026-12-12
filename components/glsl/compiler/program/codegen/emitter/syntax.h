/**
 * @file syntax.h
 * @brief Prints typed values and expressions with explicit grouping and target-specific operations.
 */

#ifndef XOS_GLSL_EMITTER_SYNTAX_H
#define XOS_GLSL_EMITTER_SYNTAX_H

#include "source.h"

namespace XOS::Glsl::Detail::Source {

/**
 * @brief Spells a scalar, vector, matrix or combined sampler type.
 * @param writer Current translation.
 * @param type Resolved value type.
 * @param node Location for unsupported features.
 * @throws Codegen::Diagnostic For unavailable types.
 */
void WriteType(Writer& writer, const IrType& type, const IrNode& node);

/**
 * @brief Prints a typed expression from its semantic nodes only.
 * @param writer Current translation.
 * @param node Expression tree.
 * @throws Codegen::Diagnostic For an unsupported expression.
 */
void Expression(Writer& writer, const IrNode& node);

}

#endif
