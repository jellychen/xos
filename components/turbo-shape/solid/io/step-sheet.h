/**
 * @file step-sheet.h
 * @brief Decodes circular STEP sheet roots independently of closed manifold solids.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_STEP_SHEET_H
#define TS_SOLID_IO_STEP_SHEET_H

#include "step-space.h"

#include <unordered_set>

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Resolves an open disk or annulus represented by a single planar face.
 * @param model Shared STEP entity index.
 * @param id Surface model identifier.
 * @param scale Millimeters per source unit.
 * @param used Shared set of consumed topology records.
 * @param sheet Private destination discarded on failure.
 * @return Success only for a complete and consistent circular boundary.
 */
[[nodiscard]] ReadStatus ReadStepSheet(
    const StepModel&              model,
    unsigned                      id,
    double                        scale,
    std::unordered_set<unsigned>& used,
    CircularSheet&                sheet);
}

}

#endif
