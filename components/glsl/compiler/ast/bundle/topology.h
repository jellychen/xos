/**
 * @file topology.h
 * @brief Restores physical AST edges and validates their semantic graph.
 */

#ifndef GLSL_AST_BUNDLE_TOPOLOGY_H
#define GLSL_AST_BUNDLE_TOPOLOGY_H

#include <cstddef>
#include <memory_resource>
#include <vector>

namespace GLSL {

class IrNode;
enum class IrChildRole;

/**
 * @brief Bulk topology construction for detached nodes in an unpublished load arena.
 */
class AstBundleTopology final {
public:

    /**
     * @brief Validates edge shape, ownership and order before appending in constant time.
     * @param parent Semantic parent.
     * @param child Detached node or occurrence entry.
     * @param role Incoming edge role.
     * @return True on successful attachment.
     */
    static bool Append(IrNode& parent, IrNode& child, IrChildRole role) noexcept;

    /**
     * @brief Checks the entire graph for cycles and rebuilds shared-descendant flags.
     * @param nodes All semantic nodes, including those reached through metadata.
     * @param resource Temporary storage.
     * @return True when all syntax edges form a directed acyclic graph.
     */
    static bool Finish(const std::pmr::vector<IrNode*>& nodes, std::pmr::memory_resource* resource);
};

}

#endif
