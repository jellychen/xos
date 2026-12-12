/**
 * @file operations.h
 * @brief Selects scalar, vector and matrix instructions from resolved GLSL operators.
 */

#ifndef XOS_GLSL_EMITTER_SPIR_V_OPERATIONS_H
#define XOS_GLSL_EMITTER_SPIR_V_OPERATIONS_H

#include "types.h"

namespace XOS::Glsl::Detail {

/**
 * @brief Expands a scalar when a GLSL overload allows broadcast.
 * @param module Translation state.
 * @param scalar Scalar result ID.
 * @param type Target vector type ID.
 * @param width Number of components.
 * @return Scalar or constructed vector ID.
 */
Word Broadcast(Module& module, Word scalar, Word type, Word width);

/**
 * @brief Converts a scalar component to a constructor domain.
 * @param module Translation state.
 * @param value Source value ID.
 * @param from Source domain.
 * @param to Target domain.
 * @param node Source expression.
 * @return Converted scalar ID.
 */
Word Convert(Module& module, Word value, Basic from, Basic to, const IrNode& node);

/**
 * @brief Lowers arithmetic and comparisons after evaluating both operands.
 * @param module Translation state.
 * @param node Typed binary operation.
 * @param left Left result ID.
 * @param right Right result ID.
 * @return Computed result ID.
 * @throws Codegen::Diagnostic For unsupported matrix operations.
 */
Word Arithmetic(Module& module, const IrBinary& node, Word left, Word right);

/**
 * @brief Emits a resolved builtin using core operations or GLSL.std.450.
 * @param module Translation state.
 * @param node Call with its resolved overload.
 * @param args Evaluated arguments in source order.
 * @return Call result ID.
 * @throws Codegen::Diagnostic For unimplemented overloads.
 */
Word Builtin(Module& module, const IrAggregate& node, Words& args);

}

#endif
