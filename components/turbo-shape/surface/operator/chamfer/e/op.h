/**
 * @file op.h
 * @brief Op for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_E_OP_H
#define TS_SURFACE_OPERATOR_CHAMFER_E_OP_H

#include "base/containers/noncopyable.h"
#include "base/containers/sparse-mask.h"
#include "surface/mesh.h"

#include <optional>
#include <span>

namespace XOS::TS::Surface::Chamfer::E {

/**
 * @brief Measurement used to convert the requested bevel amount to rail travel.
 */
enum class BevelMeasure {
    /**
     * @brief Perpendicular distance from the original edge along each face.
     */
    OFFSET,
    /**
     * @brief Span between the two parallel rails.
     */
    WIDTH,
    /**
     * @brief Distance from the original edge to the chord between the two rails.
     */
    DEPTH,
    /**
     * @brief Percentage of the incident edge length in the range (0, 100).
     */
    PERCENT,
    /**
     * @brief Distance along the adjacent edge, independent of its angle.
     */
    ABSOLUTE
};

/**
 * @brief Bevel options for chamfer editing.
 */
struct BevelOptions {
    /**
     * @brief Horizontal extent.
     */
    float width_ = 0.0f;

    /**
     * @brief Number of segments entries.
     */
    size_t segments_count_ = 1;

    /**
     * @brief Flag controlling clamp overlap.
     */
    bool clamp_overlap_ = true;

    /**
     * @brief Object world.
     */
    glm::mat4 object_world_ = glm::mat4(1.0f);

    /**
     * @brief Width convention in transformed coordinates.
     */
    BevelMeasure measure_ = BevelMeasure::OFFSET;

    /**
     * @brief Empty preserves the original quadratic construction. The superellipse slider
     * ranges from zero to one, with a straight chord at .25 and a circular arc at .5.
     */
    std::optional<float> profile_;

    /**
     * @brief Optional sampled profile from (0,1) to (1,0), one sample per section endpoint.
     * Borrowed through Bevel only. Coordinates must be monotone and inside the unit square.
     */
    std::span<const glm::vec2> custom_profile_;

    /**
     * @brief Optional unsigned material slot for the newly constructed strip and corner caps.
     */
    std::optional<unsigned> material_;

    /**
     * @brief Mark the two outer rails as UV seams or sharp features.
     */
    bool mark_seam_  = false;
    bool mark_sharp_ = false;

    /** @brief Blend orthogonal three-edge corners while keeping quadratic strips fixed. */
    bool smooth_junctions_ = false;

    /**
     * @brief Starts a superellipse bevel without changing the legacy aggregate defaults.
     * @param amount Desired measure in model units, or percent in percentage mode.
     * @param segments Number of profile segments in [1,128].
     * @param profile Shape parameter in [0,1].
     * @return Options using equal-chord sampling with a circular default.
     */
    [[nodiscard]] static BevelOptions Blender(float amount, size_t segments, float profile = .5f) {
        BevelOptions result;
        result.width_          = amount;
        result.segments_count_ = segments;
        result.profile_        = profile;
        return result;
    }
};

/**
 * @brief Applies chamfer editing operations to the active mesh.
 */
class OP final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the chamfer editing operation from the supplied parameters.
     * @param mesh Surface mesh borrowed for the operation.
     */
    explicit OP(const Mesh* mesh);

    /**
     * @brief Tests whether the operation is selected.
     * @param edge Edge to process.
     * @return True when the input is selected.
     */
    bool IsSelected(const Edge* edge) const;

    /**
     * @brief Checks for selected edges.
     * @return True if selected edges is available.
     */
    bool HasSelectedEdges() const;

    /**
     * @brief Adds the selected edge.
     * @param edge Edge to process.
     */
    void AddSelectedEdge(const Edge* edge);

    /**
     * @brief Discards the current contents.
     */
    void Clear();

    /**
     * @brief Creates a bevel along the selected geometry.
     * @param options Settings for this operation.
     * @return Shared ownership of the resulting mesh.
     */
    std::shared_ptr<Mesh> Bevel(const BevelOptions* options) const;

private:

    /**
     * @brief Surface mesh used by the current operation.
     */
    const Mesh* mesh_ = nullptr;

    /**
     * @brief Selected edges in storage order.
     */
    std::vector<Edge> selected_edges_;

    /**
     * @brief Selected edges mask.
     */
    XOS::TS::Base::SparseMask selected_edges_mask_;
};

/**
 * @brief Applies the bevel edges operation to the current selection.
 * @param mesh Surface mesh borrowed for the operation.
 * @param selectedEdges Edges selected for the edit.
 * @param options Settings for this operation.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh>
BevelEdges(const Mesh* mesh, std::span<const Edge> selectedEdges, const BevelOptions* options);

}

#endif
