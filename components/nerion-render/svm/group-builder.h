/**
 * @file group-builder.h
 * @brief Validate group dependencies and inline each active instance into ordinary SVM nodes.
 */

#ifndef NXR_RENDER_SVM_GROUP_BUILDER_H
#define NXR_RENDER_SVM_GROUP_BUILDER_H

#include "group-state.h"
#include "group-tree.h"
#include "compiled-graph.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Short-lived group expansion state. The expanded program retains no graph editor.
 */
class GroupBuilder final {
public:

    /**
     * @brief Test one invocation and its active nested dependencies.
     * @param graph Editor containing the instance.
     * @param instance Handle of the local call node.
     * @param tree Previously captured hierarchy.
     * @return True if every contributing definition is still current.
     */
    static bool Current(const ShaderGraph& graph, ShaderNodeId instance, const GroupTree& tree);

    /**
     * @brief Expand the specified root into a flat topological program.
     * @param graph Editor containing group instances.
     * @param root Material, world or preview endpoint.
     * @param program Empty destination program.
     * @throws std::invalid_argument For missing interfaces or incompatible connections.
     */
    void Build(const ShaderGraph& graph, const ShaderLink& root, CompiledGraph& program);

private:

    /**
     * @brief Named outputs in the source editor or the destination program.
     */
    using Links = std::map<std::string, ShaderLink, std::less<>>;

    /**
     * @brief Trace required outputs backwards across an instance boundary.
     * @param graph Local definition.
     * @param roots Externally selected outputs.
     * @param publish Mark contributing root nodes for incremental surface updates.
     * @return Immutable local source graph with inactive inputs removed.
     * @throws std::invalid_argument For missing definitions or invalid sockets.
     */
    std::shared_ptr<GroupTree> Capture(const ShaderGraph& graph, const Links& roots, bool publish);

    /**
     * @brief Substitute group inputs and translate local edges to global dense indices.
     * @param tree Local connected definition.
     * @param call Parent instance with translated input edges or null for the root.
     * @param output Global program under construction.
     * @return Resolved links for this instance's selected outputs.
     * @throws std::invalid_argument For an invalid or disconnected parameter.
     */
    Links Expand(const GroupTree& tree, const ShaderNode* call, CompiledGraph& output);

    /**
     * @brief Root editor data and remapped instance identities for this publication.
     */
    GroupState*            state_{};
    GroupState::Identities live_;
};

}  // namespace XOS::Nerion::Detail

#endif
