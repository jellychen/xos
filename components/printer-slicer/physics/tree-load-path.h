/**
 * @file
 * @brief Exposes the internal static solver for routed tree supports.
 */

#ifndef PRINTER_SLICER_PHYSICS_TREE_LOAD_PATH_H
#define PRINTER_SLICER_PHYSICS_TREE_LOAD_PATH_H

#include "support-branch.h"
#include "support-mechanics.h"
#include "../layer.h"
#include "../slice-error.h"
#include "../stop-token.h"

#include <span>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Sizes connected tube sections for the applied loads, buckling and optional tip deflection.
 * @param layers Bed-relative deposition intervals.
 * @param mechanics Calibrated material and loading profile.
 * @param width Extruded tube wall thickness.
 * @param stop Cooperative cancellation for long branched trees.
 * @param tree Parent-linked, anchored sections in layer order with sampled tip loads.
 * @return NONE or a stability, cancellation or feature-availability failure.
 */
[[nodiscard]] SliceError SizeLoadedTree(
    std::span<const Layer>                   layers,
    const SupportMechanics&                  mechanics,
    double                                   width,
    StopToken                                stop,
    std::vector<std::vector<SupportBranch>>& tree);

}

#endif
