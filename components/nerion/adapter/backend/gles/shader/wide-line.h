/**
 * @file wide-line.h
 * @brief Assembles GLSL ES 3.0 source for native wide-line instances.
 */

#ifndef NXR_ADAPTER_GLES_WIDE_LINE_H
#define NXR_ADAPTER_GLES_WIDE_LINE_H

#include "../../../glsl-wide-line.h"
#include "../../../wide-line-cap-shading.h"

#include <string>

namespace XOS::Nerion::Detail {

/**
 * @brief Add GLES version and uniform definitions to one shared line stage.
 * @param stage Selected vertex or fragment shader body.
 * @return Complete source owned by the caller.
 */
inline std::string GlesWideLineSource(const char* stage) {
    std::string source = std::string{"#version 300 es\n"} + glslWideLineControls;
    if (stage == glslWideLineFragment) {
        source.append("#define float2 vec2\n").append(kWideLineCapShading).append("#undef float2\n");
    }
    return source + stage;
}

}  // namespace XOS::Nerion::Detail
#endif
