/**
 * @file shell-validation.h
 * @brief Common acceptance tests for shell generation and interactive offsets.
 */

#ifndef TS_SURFACE_DOCTOR_SHELL_VALIDATION_H
#define TS_SURFACE_DOCTOR_SHELL_VALIDATION_H

#include "surface/mesh.h"

#include <span>

namespace XOS::TS::Surface::Doctor {

/**
 * @brief Rejects inverted edge directions even after a layer has passed through itself.
 * @param source Original mesh.
 * @param candidate Unpublished mesh containing the same control handles.
 * @param partners Optional mapping to the second layer.
 * @return True for a complete outward solid with updated normal caches.
 */
[[nodiscard]] bool
AcceptShell(const Mesh& source, Mesh& candidate, std::span<const Vertex> partners = {});

}

#endif
