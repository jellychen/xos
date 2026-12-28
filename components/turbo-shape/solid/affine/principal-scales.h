/**
 * @file principal-scales.h
 * @brief Factors a spatial linear map into two frames and three scales.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#ifndef TS_SOLID_AFFINE_PRINCIPAL_SCALES_H
#define TS_SOLID_AFFINE_PRINCIPAL_SCALES_H

#include <glm/glm.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Computes the unsorted three-axis SVD for a boundary transform.
 * @param first Linear map on input and first frame on success.
 * @param scale Singular values in the original QR order.
 * @param last Second frame applied after scaling.
 * @return True if every singular value converged and is positive.
 */
[[nodiscard]] bool PrincipalScales(glm::dmat3& first, glm::dvec3& scale, glm::dmat3& last) noexcept;

}

#endif
