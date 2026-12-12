/**
 * @file toon.h
 * @brief Adapt the common Toon ramp to the D3D12 forward property binding.
 */

#ifndef NXR_ADAPTER_D3D12_SHADER_TOON_H
#define NXR_ADAPTER_D3D12_SHADER_TOON_H

#include "../../../toon-shading.h"

#include <string>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Enable the Toon diffuse variant and reuse the authored property sampler for its ramp.
 * @param source Shader text containing the native forward surface declarations.
 */
inline void AppendToon(std::string& source) {
    source.append(
        "#define NXR_TOON 1\n"
        "#define NXR_SAMPLE(map, uv) propertyMap.Sample(propertySampler, uv)\n");
    source.append(toonShading).append("\n#undef NXR_SAMPLE\n");
}

}  // namespace XOS::Nerion::Detail::D3D
#endif
