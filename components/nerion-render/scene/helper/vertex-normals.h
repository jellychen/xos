/**
 * @file vertex-normals.h
 * @brief Display base vertex normals as world-space segments.
 */

#ifndef NXR_RENDER_SCENE_HELPER_VERTEX_NORMALS_H
#define NXR_RENDER_SCENE_HELPER_VERTEX_NORMALS_H

#include "../../renderable/line.h"
#include "../mesh.h"

namespace XOS::Nerion {

/**
 * @brief Display base vertex normals as world-space segments.
 * @details Attach to a Scene with CreateChild<VertexNormalsHelper>().
 */
class VertexNormalsHelper final : public Line {
public:

    /**
     * @brief Observe the current geometry of a shared mesh.
     * @param mesh Weakly observed source.
     * @param size Positive line length.
     * @param color Linear tint.
     */
    explicit VertexNormalsHelper(
        const std::shared_ptr<const Mesh>& mesh,
        float                              size  = 1,
        Color                              color = {1, 0, 0});

    /**
     * @brief Rebuild after changing the transform or replacing a vertex attribute.
     */
    void Update();

private:

    /**
     * @brief Observed mesh and the fixed display length in world units.
     */
    std::weak_ptr<const Mesh> mesh_;
    float                     size_;
};

}  // namespace XOS::Nerion
#endif
