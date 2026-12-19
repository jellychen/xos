/**
 * @file shell-charts.h
 * @brief Charts each new shell boundary independently of the original UV islands.
 */

#ifndef TS_SURFACE_OPERATOR_DEFORMATION_SHELL_CHARTS_H
#define TS_SURFACE_OPERATOR_DEFORMATION_SHELL_CHARTS_H

#include "solidify-map.h"

namespace XOS::TS::Surface::DeformationOps::Detail {

/**
 * @brief Generates unit strips only for texture layers present on the control surface.
 * @param source Original mesh with unchanged boundary cycles.
 * @param shell Assembled private shell.
 * @param map Wall correspondence in boundary order.
 * @return False when any interval loses precision in the destination chart.
 */
[[nodiscard]] bool ChartWalls(const Mesh& source, Mesh& shell, const SolidifyMap& map);

}

#endif
