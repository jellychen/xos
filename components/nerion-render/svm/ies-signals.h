/**
 * @file ies-signals.h
 * @brief CPU evaluation of the photometric sampling instruction.
 */

#ifndef NXR_NERION_RENDER_SVM_IES_SIGNALS_H
#define NXR_NERION_RENDER_SVM_IES_SIGNALS_H

namespace XOS::Nerion {

class Texture;

namespace Detail {

/**
 * @brief Interpolate a measured profile packed by the signal compiler.
 * @param table Immutable coefficient table with binary16 residuals.
 * @param azimuth Horizontal angle clipped to the measured domain, in radians.
 * @param polar Vertical angle clipped to the measured domain, in radians.
 * @return Nonnegative intensity before restoring the physical scale.
 */
[[nodiscard]] float ReadPhotometry(const Texture& table, float azimuth, float polar) noexcept;

}  // namespace Detail
}  // namespace XOS::Nerion

#endif
