/**
 * @file refit.h
 * @brief Declares tensor refitting and whole-domain deviation checks.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NET_REFIT_H
#define TS_SOLID_NET_REFIT_H

#include "solid/surface/tensor.h"

namespace XOS::TS::Solid {

namespace Detail {

/**
 * @brief Sample and certificate budgets for one face and one transaction.
 */
inline constexpr std::size_t kRefitSamples = 1u << 20, kEditSamples = 1u << 22;

/**
 * @brief Constructs a clamped uniform space on the original parameter interval.
 * @param range Finite increasing parameter interval.
 * @param degree Requested polynomial degree.
 * @param spans Number of nonempty uniform spans.
 * @return Placed basis or no value on an invalid or collapsed interval.
 */
[[nodiscard]] std::optional<Basis> RefitSpace(glm::dvec2 range, unsigned degree, std::size_t spans);

/**
 * @brief Refits a clamped polynomial tensor by two endpoint-constrained least-squares passes.
 * @param source Valid source tensor.
 * @param target Two uniformly spaced clamped spaces on the original parameter box.
 * @return Fitted tensor or no value when the sample budget or the factorization fails.
 */
[[nodiscard]] std::optional<Tensor> RefitNet(const Tensor& source, std::array<Basis, 2> target);

/**
 * @brief Counts the control points in the common Bezier partition before allocating it.
 * @param source Original polynomial tensor.
 * @param target Requested parameter spaces.
 * @return Count of patch points or zero for incompatible domains.
 */
[[nodiscard]] std::size_t CertificateSize(const Tensor& source, const std::array<Basis, 2>& target);

/**
 * @brief Bounds pointwise movement by matching elevated Bezier nets on the union of both knot sets.
 * @param a Original polynomial tensor.
 * @param b Candidate on the same parameter box.
 * @return Conservative distance or no value for invalid inputs or overflow.
 */
[[nodiscard]] std::optional<double> NetDistance(const Tensor& a, const Tensor& b);
/**
 * @brief Places a boundary exactly in the proposed basis, including rounded knot coincidences.
 * @param source Original tensor.
 * @param side Native side index.
 * @param target Proposed uniform basis, updated only after an exact match.
 * @return Held control row or no value if the boundary needs to move.
 */
[[nodiscard]] std::optional<std::vector<glm::dvec4>>
HeldBoundary(const Tensor& source, unsigned side, Basis& target);
}

}

#endif
