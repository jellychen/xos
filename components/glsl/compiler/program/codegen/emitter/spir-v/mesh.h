/**
 * @file mesh.h
 * @brief Resolves mesh interface arrays and per-primitive built-in decorations.
 */

#ifndef XOS_GLSL_EMITTER_SPIR_V_MESH_H
#define XOS_GLSL_EMITTER_SPIR_V_MESH_H

#include "module.h"

namespace XOS::Glsl::Detail {

/**
 * @brief Identifies a per-vertex or per-primitive mesh block.
 * @param name Resolved symbol spelling.
 * @return True for both the NV and EXT mesh interfaces.
 */
bool IsMeshBlock(std::string_view name) noexcept;

/**
 * @brief Collects implicit array bounds before any mesh interface type is emitted.
 * @param module Translation state.
 * @param node Current source occurrence.
 * @param depth Current syntax nesting.
 * @throws Codegen::Diagnostic For an unsupported dynamic unsized array or excessive nesting.
 */
void InspectMesh(Module& module, const IrNode& node, unsigned depth);

/**
 * @brief Encodes supported mesh members in their original AST order.
 * @param module Translation state with resolved extents.
 * @param symbol Mesh output symbol.
 * @return Pointer to the block array.
 * @throws Codegen::Diagnostic For unsupported field types or unresolved dimensions.
 */
Word MeshBlock(Module& module, const IrSymbol& symbol);

}

#endif
