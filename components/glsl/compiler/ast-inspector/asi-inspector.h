/**
 * @file asi-inspector.h
 * @brief Exports a borrowed IR graph to a self-contained HTML inspector.
 */

#ifndef GLSL_ASTI_INSPECTOR_H
#define GLSL_ASTI_INSPECTOR_H

#include <filesystem>
#include <string_view>
#include <system_error>

namespace GLSL {

class IrNode;

/**
 * @brief Writes an offline, interactive Canvas inspector and creates missing parent directories.
 * @param output Destination HTML file. An existing file at this path is replaced.
 * @param root Borrowed AST root; null exports an empty inspector.
 * @param source UTF-8 source indexed by the node spans, typically
 * Compiler::GetPreprocessedSource(). An empty view leaves source navigation unavailable.
 * @param source_name Optional display name shown in the source pane.
 * @return Empty error code on success, or a filesystem or stream error. On a write failure the
 * destination may contain incomplete output. Allocation failures propagate as exceptions.
 */
[[nodiscard]] std::error_code WriteAstInspector(
    const std::filesystem::path& output,
    const IrNode*                root,
    std::string_view             source      = {},
    std::string_view             source_name = {});

}  // namespace GLSL

#endif
