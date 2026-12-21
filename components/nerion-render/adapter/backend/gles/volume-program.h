/**
 * @file volume-program.h
 * @brief GLES camera and sampling locations shared by all grids with one classification.
 */
#ifndef NXR_RENDER_GLES_VOLUME_PROGRAM_H
#define NXR_RENDER_GLES_VOLUME_PROGRAM_H

#include "gl.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Link once per volume mode. The context owner releases the program at teardown.
 */
struct GlesVolumeProgram {
    /**
     * @brief GL name, zero until first use.
     */
    GLuint name_{};

    /**
     * @brief Forward transform, near-plane reconstruction and ray derivative.
     */
    GLint projection_{-1}, inverse_{-1}, direction_{-1};

    /**
     * @brief Pixel scale and transfer range, texel offset and threshold, box extent and ramp width,
     * step count and optional crossing refinement.
     */
    GLint raster_{-1}, shift_{-1}, span_{-1}, intervals_{-1};
};

}  // namespace XOS::Nerion::Detail
#endif
