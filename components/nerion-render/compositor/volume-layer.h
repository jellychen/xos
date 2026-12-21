/**
 * @file volume-layer.h
 * @brief Retain a resolved scalar layer without holding the grid or its authoring scene.
 */

#ifndef NXR_RENDER_COMPOSITOR_VOLUME_LAYER_H
#define NXR_RENDER_COMPOSITOR_VOLUME_LAYER_H

#include "../adapter/frame.h"
#include "../adapter/scene-raster-uniforms.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Cache a complete camera layer only if no subsequent operation needs its hit depth.
 * @details Call Prepare after raster policy selection and Finish after submission. A camera
 * change invalidates the layer immediately, without allocating a replacement for moving views.
 */
class VolumeLayer final {
public:

    /**
     * @brief Replace a repeated isolated projection with a device-local color transfer.
     * @param frame Complete plan before submission.
     */
    void Prepare(Frame& frame);

    /**
     * @brief Publish only accepted writes. An abandoned recording never provides input pixels.
     * @param submitted Whether the queue accepted the frame.
     */
    void Finish(bool submitted) noexcept;

private:

    /**
     * @brief Weak identity of the immutable scalar settings and placement matrices.
     */
    std::weak_ptr<const VolumeDraw> source_;

    /**
     * @brief Camera, jitter, fog, clipping and background determine the resolved texels.
     */
    Matrix              clip_{1};
    SceneRasterUniforms raster_{};
    Color               background_{};

    /**
     * @brief Raster policy and single-sample GPU identity retained across submissions.
     */
    PixelSize                        size_{};
    unsigned                         samples_{};
    bool                             hdr_{};
    bool                             mirrored_{};
    bool                             display_{};
    std::shared_ptr<const std::byte> image_;

    /**
     * @brief Distinguish a recorded copy from an accepted write.
     */
    bool pending_{};
    bool valid_{};
};

}  // namespace XOS::Nerion::Detail
#endif
