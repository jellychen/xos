/**
 * @file profile.h
 * @brief Constructs the shared cross-section of all selected bevel edges.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_E_PROFILE_H
#define TS_SURFACE_OPERATOR_CHAMFER_E_PROFILE_H

#include "op.h"

namespace XOS::TS::Surface::Chamfer::E::Detail {

/**
 * @brief Samples the normalized quadrant in rail order with equal chord lengths.
 * @param options Borrowed style and optional custom samples.
 * @param segments Number of profile intervals, at most 128.
 * @param samples Empty for a legacy section. Otherwise includes both rail endpoints.
 * @return False for invalid parameters or a non-injective sampled section.
 */
[[nodiscard]] bool
SampleProfile(const BevelOptions& options, size_t segments, std::vector<glm::vec2>& samples);

}

#endif
