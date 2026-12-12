/**
 * @file declarations.h
 * @brief Converts stage qualifiers and global declarations to the requested language version.
 */

#ifndef XOS_GLSL_EMITTER_GLSL_DECLARATIONS_H
#define XOS_GLSL_EMITTER_GLSL_DECLARATIONS_H

#include "../source.h"

namespace XOS::Glsl::Detail::Source {

/**
 * @brief Collects standalone execution layouts and records compute launch dimensions.
 * @param writer Current translation.
 * @throws Codegen::Diagnostic For unsupported stage qualifiers.
 */
void NativeLayout(Writer& writer);

/**
 * @brief Writes layouts, profile conversions and GLSL stage variables.
 * @param writer Current translation.
 * @throws Codegen::Diagnostic For unsupported declarations.
 */
void GlslDeclarations(Writer& writer);

}

#endif
