/**
 * @file group-tree.h
 * @brief Retain the connected hierarchy of a group publication without mutable owners.
 */

#ifndef NXR_RENDER_SVM_GROUP_TREE_H
#define NXR_RENDER_SVM_GROUP_TREE_H

#include "../shader/shader-node.h"

#include <set>
#include <unordered_map>

namespace XOS::Nerion::Detail {

/**
 * @brief A pruned snapshot of one invocation. All links use indices in this scope.
 */
struct GroupTree {
    /**
     * @brief Active operators ordered with producers before consumers.
     */
    std::vector<ShaderNode> nodes_;

    /**
     * @brief Referenced input placeholders and selected result links.
     */
    std::map<std::string, ShaderLink, std::less<>> inputs_, outputs_;

    /**
     * @brief External result domains needed to reconstruct typed group interfaces.
     */
    std::map<std::string, std::string, std::less<>> domains_;

    /**
     * @brief Nested immutable definitions indexed by local instance position.
     */
    std::unordered_map<std::size_t, std::shared_ptr<const GroupTree>> children_;

    /**
     * @brief Local edit counter at capture. Unchanged definitions need no operator scan.
     */
    std::uint64_t revision_{};

    /**
     * @brief Stable identity of the defining editor, independent of its storage address.
     */
    ShaderNodeId owner_{};

    /**
     * @brief Input links that require numeric conversion at the interface boundary.
     */
    std::set<std::string, std::less<>> conversions_;
};

}  // namespace XOS::Nerion::Detail

#endif
