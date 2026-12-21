/**
 * @file compiled-graph.h
 * @brief Share a frozen graph independently of its authoring pool.
 */

#ifndef NXR_NERION_RENDER_SVM_COMPILED_GRAPH_H
#define NXR_NERION_RENDER_SVM_COMPILED_GRAPH_H

#include "../shader/shader-node.h"

#include <memory>
#include <string>
#include <vector>
#include <utility>

namespace XOS::Nerion {
class MeshMaterial;
}

namespace XOS::Nerion::Detail {

struct GroupTree;

/**
 * @brief Retain topologically ordered nodes with dense upstream indices for backend submission.
 */
struct CompiledGraph final {
    /**
     * @brief Nodes in dependency order with the material output last.
     */
    std::vector<ShaderNode> nodes_;

    /**
     * @brief Exact names for non-default color reads, shared by path and raster programs.
     */
    std::vector<std::string> color_layers_;

    /**
     * @brief Exact names used by tangent reads. An empty name needs no binding.
     */
    std::vector<std::string> uv_layers_;

    /**
     * @brief Domain and exact name of each shared Attribute binding.
     */
    std::vector<std::pair<std::string, std::string>> attributes_;

    /**
     * @brief Frozen source hierarchy for inspection and independent graph export.
     * @details Only grouped programs allocate it. Device execution uses the flat nodes.
     */
    std::shared_ptr<const GroupTree> source_;

    /**
     * @brief Internal producer and socket selected by a preview after group expansion.
     */
    ShaderLink terminal_;

    /**
     * @brief Legacy Squeeze participates in forward shading but has no path export.
     */
    bool has_squeeze_{};

    /**
     * @brief Path placement and camera uniforms after group expansion.
     */
    unsigned object_fields_{};

    /**
     * @brief Separate raster demand keeps path-only matrices out of instanced draw keys.
     */
    unsigned forward_object_fields_{};

    /**
     * @brief Alternate material when forward evaluation differs from path export.
     */
    std::shared_ptr<const MeshMaterial> forward_;
};

}

#endif
