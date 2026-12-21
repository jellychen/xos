/**
 * @file post-graph.h
 * @brief Author independent postprocess color transforms with material graph nodes.
 */

#ifndef NXR_RENDER_POSTPROCESS_POST_GRAPH_H
#define NXR_RENDER_POSTPROCESS_POST_GRAPH_H

#include "../shader/shader-graph.h"
#include "color-lut.h"

namespace XOS::Nerion {

/**
 * @brief Evaluate a material expression over a color lattice once per authored grade.
 * @details The image input is straight linear RGB. Opacity bypasses the graph.
 * Share the immutable result across views and trace jobs, including after edits.
 */
class PostGraph final {
public:

    /**
     * @brief Editable node pool, independent of every scene material.
     */
    ShaderGraph nodes_;

    /**
     * @brief Obtain the current pixel as a reusable color output.
     * @return Source link for expressions in nodes_.
     */
    [[nodiscard]] ShaderLink Image() const {
        return {image_, "color"};
    }

    /**
     * @brief Bake a pointwise transform for the GPU color pass or ray preview.
     * @param output Final color or scalar socket in this graph.
     * @param size Samples per RGB axis, from 2 through 256.
     * @param white Upper bound on each linear input channel. Larger inputs clamp.
     * @return An immutable linear color lookup, independent of the node pool.
     * @throws std::invalid_argument For an invalid grid or nonfinite sample.
     * @throws std::domain_error For spatial, surface or view-dependent inputs.
     * @throws std::out_of_range For a stale node or a link to a different graph.
     */
    [[nodiscard]] std::shared_ptr<const ColorLut>
    Compile(const ShaderLink& output, unsigned size = 33, float white = 1.f) const;

private:

    /**
     * @brief A typed RGB output replaced by the incoming pixel during compilation.
     */
    ShaderNodeId image_ = nodes_.Add(NodeKind::COLOR);
};

}  // namespace XOS::Nerion

#endif
