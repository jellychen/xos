/**
 * @file spectrum.h
 * @brief Scene-linear colors for thermal emitters and individual wavelengths.
 */

#ifndef NXR_RENDER_BACKEND_NATIVE_SPECTRUM_H
#define NXR_RENDER_BACKEND_NATIVE_SPECTRUM_H

#include <glm/vec3.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate a thermal emitter in the default linear Rec.709 working space.
 * @param kelvin Absolute temperature.
 * @param forward Use filtered lookup values for rasterization.
 * @return Nonnegative RGB radiance with headroom above one.
 */
[[nodiscard]] glm::vec3 BlackbodyColor(float kelvin, bool forward) noexcept;

/**
 * @brief Evaluate the unclipped spectral color of a thermal volume source.
 * @param kelvin Temperature before endpoint handling.
 * @return Signed linear RGB excluding the fourth-power intensity.
 */
[[nodiscard]] glm::vec3 VolumeBlackbodyColor(float kelvin) noexcept;

/**
 * @brief Convert a wavelength to its scene color.
 * @param nanometers Wavelength of monochromatic light.
 * @param forward Use filtered lookup values for rasterization.
 * @return Nonnegative linear RGB.
 */
[[nodiscard]] glm::vec3 WavelengthColor(float nanometers, bool forward) noexcept;

}  // namespace XOS::Nerion::Detail

#endif
