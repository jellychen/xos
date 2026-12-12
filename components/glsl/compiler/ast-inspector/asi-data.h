/**
 * @file asi-data.h
 * @brief Shares the inspector JSON format between the HTML exporter and WebAssembly frontend.
 */
#ifndef GLSL_ASI_DATA_H
#define GLSL_ASI_DATA_H

#include <iosfwd>
#include <string_view>

namespace GLSL {

class IrNode;

/**
 * @brief Streams the source and indexed AST graph as script-safe JSON.
 * @param out Destination stream, configured with a locale-independent numeric format.
 * @param root Borrowed semantic root, or null for an empty graph.
 * @param source Physical source backing the node spans.
 * @param name Display name of the source.
 */
void WriteAstInspectorData(
    std::ostream&    out,
    const IrNode*    root,
    std::string_view source,
    std::string_view name);

}  // namespace GLSL

#endif
