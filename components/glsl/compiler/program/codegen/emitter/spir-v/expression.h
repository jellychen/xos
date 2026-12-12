/**
 * @file expression.h
 * @brief Evaluates typed AST expressions in source order with explicit value and address semantics.
 */

#ifndef XOS_GLSL_EMITTER_SPIR_V_EXPRESSION_H
#define XOS_GLSL_EMITTER_SPIR_V_EXPRESSION_H

#include "module.h"

namespace XOS::Glsl::Detail {

/**
 * @brief Starts a fresh block and records its label for nested phi predecessors.
 * @param module Translation state.
 * @param label Allocated label ID.
 */
void Label(Module& module, Word label);

/**
 * @brief Evaluates an expression without consulting source text.
 * @param module Translation state.
 * @param node Semantic expression.
 * @return Result ID, or zero for a statement-only builtin.
 * @throws Codegen::Diagnostic For unsupported expressions.
 */
Word Expression(Module& module, const IrNode& node);

}

#endif
