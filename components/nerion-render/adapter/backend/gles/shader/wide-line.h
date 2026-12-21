/**
 * @file wide-line.h
 * @brief Assembles GLSL ES 3.0 source for native wide-line instances.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_WIDE_LINE_H
#define NXR_RENDER_ADAPTER_GLES_WIDE_LINE_H

#include "wide-line-cap-shading.h"
#include "wide-line-kernel.h"

#include <string>

namespace XOS::Nerion::Detail {

/**
 * @brief Add GLES version and uniform definitions to one shared line stage.
 * @param stage Selected vertex or fragment shader body.
 * @param quad Whether the stage will draw independent solid quads.
 * @return Complete source owned by the caller.
 */
inline std::string GlesWideLineSource(const char* stage, bool quad) {
    std::string source = "#version 300 es\n";
    if (quad) {
        source.append("#define NXR_RENDER_WIDE_LINE_QUAD\n");
    }
    source.append(kGlesWideLineControls);
    if (stage == kGlesWideLineFragment) {
        source.append("#define float2 vec2\n")
            .append(kGlesWideLineCapShading)
            .append("#undef float2\n");
    }
    return source + stage;
}

}  // namespace XOS::Nerion::Detail
#endif
