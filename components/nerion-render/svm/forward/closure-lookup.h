/**
 * @file closure-lookup.h
 * @brief Full-resolution GGX coefficients and independent film-space ranks.
 */

#ifndef NXR_RENDER_SVM_FORWARD_CLOSURE_LOOKUP_H
#define NXR_RENDER_SVM_FORWARD_CLOSURE_LOOKUP_H

#include "../../scene/texture.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Read RGB for GGX integration and alpha for discrete BSDF selection.
 * @return Process-lifetime linear texture shared by every layered material.
 */
[[nodiscard]] const std::shared_ptr<const Texture>& ClosureLookup();

}

#endif
