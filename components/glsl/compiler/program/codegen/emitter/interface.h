/**
 * @file interface.h
 * @brief Resolves stage inputs, outputs, resources and implicit system variables.
 */

#ifndef XOS_GLSL_EMITTER_INTERFACE_H
#define XOS_GLSL_EMITTER_INTERFACE_H

#include "source.h"

namespace XOS::Glsl::Detail::Source {

/**
 * @brief Preserves desktop and ES interface names or selects native record fields.
 * @param writer Current translation.
 * @param symbol Resolved symbol.
 * @throws Codegen::Diagnostic For an unavailable system value.
 */
void WriteName(Writer& writer, const IrSymbol& symbol);

/**
 * @brief Writes the entry parameters required by HLSL or Metal.
 * @param writer Current translation.
 */
void Parameters(Writer& writer);

/**
 * @brief Emits stage declarations before function definitions.
 * @param writer Current translation.
 * @throws Codegen::Diagnostic For a storage class without a target representation.
 */
void Interfaces(Writer& writer);

}

#endif
