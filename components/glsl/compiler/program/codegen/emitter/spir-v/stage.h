/**
 * @file stage.h
 * @brief Derives entry point models and execution modes from shader stage layouts.
 */

#ifndef XOS_GLSL_EMITTER_SPIR_V_STAGE_H
#define XOS_GLSL_EMITTER_SPIR_V_STAGE_H

#include "types.h"

namespace XOS::Glsl::Detail {

/**
 * @brief Selects the execution model and required capabilities.
 * @param module Translation state.
 * @param words Output immediately after the header.
 * @return Execution model number.
 * @throws Codegen::Diagnostic If the frontend has no stage.
 */
Word Model(const Module& module, Words& words);

/**
 * @brief Encodes primitive topologies, tessellation and workgroup dimensions.
 * @param module Translation state with a known main ID.
 * @throws Codegen::Diagnostic For missing or unknown stage layouts.
 */
void Modes(Module& module);

}

#endif
