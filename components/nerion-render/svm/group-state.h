/**
 * @file group-state.h
 * @brief Editable interfaces and instance-local identities for reusable shader graphs.
 */

#ifndef NXR_RENDER_SVM_GROUP_STATE_H
#define NXR_RENDER_SVM_GROUP_STATE_H

#include "../shader/shader-node.h"

#include <unordered_map>

namespace XOS::Nerion {

class ShaderGraph;

namespace Detail {

struct GroupTree;

/**
 * @brief Optional state owned exclusively by one graph editor.
 */
struct GroupState {
    /**
     * @brief Local parameter placeholders and named output producers.
     */
    std::map<std::string, ShaderLink, std::less<>> inputs_, outputs_;

    /**
     * @brief Authoring-only ownership edges. Recursive definitions are rejected on assignment.
     */
    std::unordered_map<ShaderNodeId, std::shared_ptr<const ShaderGraph>> instances_;

    /**
     * @brief Stable identities for the latest publication, keyed by instance path and producer.
     */
    using Identities = std::map<std::pair<ShaderNodeId, ShaderNodeId>, ShaderNodeId>;
    Identities identities_;

    /**
     * @brief Independent active dependencies for surface and world caches.
     */
    std::shared_ptr<const GroupTree> surface_, world_;

    /**
     * @brief Material-clock revisions for top-level instances affected by definition edits.
     */
    std::unordered_map<ShaderNodeId, std::uint64_t> epochs_;
};

}  // namespace Detail
}  // namespace XOS::Nerion

#endif
