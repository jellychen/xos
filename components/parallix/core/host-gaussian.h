/**
 * @file host-gaussian.h
 * @brief Share host inverse Gaussian evaluation across the interpreter and native JITs.
 */

#ifndef PARALLIX_CORE_HOST_GAUSSIAN_H
#define PARALLIX_CORE_HOST_GAUSSIAN_H

namespace XOS::Parallix::Detail {

/**
 * @brief Compute a binary64 inverse error function without losing small tail probabilities.
 * @param x Argument in [-1,1] for erf or [0,2] for erfc.
 * @param complement Select erfc instead of erf.
 * @return A signed quantile, infinity at a boundary or a quiet NaN outside the domain.
 */
[[nodiscard]] double HostInverseError64(double x, bool complement) noexcept;

/**
 * @brief Invert erf or erfc in binary64 and round the final estimate to binary32.
 * @param x Probability in [-1,1] for erf or [0,2] for erfc.
 * @param complement Select the complementary error function.
 * @return Binary32 estimate, signed infinity at an endpoint or NaN outside the domain.
 */
[[nodiscard]] float HostInverseError(float x, bool complement) noexcept;

}  // namespace XOS::Parallix::Detail

#endif
