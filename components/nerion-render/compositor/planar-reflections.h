/**
 * @file planar-reflections.h
 * @brief Plan reflected-camera draws before their visible mirror surfaces.
 */

#ifndef NXR_RENDER_COMPOSITOR_PLANAR_REFLECTIONS_H
#define NXR_RENDER_COMPOSITOR_PLANAR_REFLECTIONS_H

#include "../scene/clip-scale.h"

namespace XOS::Nerion {

class Camera;
class Scene;

namespace Detail {

struct DrawPass;
struct Frame;

/**
 * @brief Prepare visible planar captures and bind them to the original mesh draws.
 * @param frame Current submission holding raster resources and the main scene draws.
 * @param scene Scene graph evaluated by both the source camera and each reflected camera.
 * @param camera Source camera owning the matrices and layer mask.
 * @param draw Main SceneView draw pass that consumes the reflected color.
 * @param aspect Ratio of the source View's logical width and height.
 * @param viewport Source View's clip scale and offset within its local target.
 */
void AppendPlanarReflections(
    Frame&          frame,
    const Scene&    scene,
    const Camera&   camera,
    const DrawPass& draw,
    float           aspect,
    ClipScale       viewport);

}  // namespace Detail
}  // namespace XOS::Nerion
#endif
