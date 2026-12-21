/**
 * @file output-pass.h
 * @brief Transfer the composited frame to its presentation or readback target.
 */

#ifndef NXR_RENDER_ADAPTER_OUTPUT_PASS_H
#define NXR_RENDER_ADAPTER_OUTPUT_PASS_H

#include "../../postprocess/output-transform.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Output conversion from a composed intermediate into display-encoded color.
 */
struct OutputPass {
    /**
     * @brief Index of the source color target.
     */
    unsigned source_;

    /**
     * @brief Destination for display color, either the native output or an effect input.
     */
    unsigned target_;

    /**
     * @brief Requested tone-mapping and color-space settings.
     */
    OutputTransform transform_;

    /**
     * @brief Decode a display-resolved View before any linear operation reads it.
     */
    bool decode_srgb_{};
};

}  // namespace XOS::Nerion::Detail
#endif
