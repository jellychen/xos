/**
 * @file bridge.h
 * @brief Translate validated editor topology at the boundary of the brush engine.
 */
#ifndef TS_SCULPTER_ADAPTER_BRIDGE_H
#define TS_SCULPTER_ADAPTER_BRIDGE_H
#include "sculpter/geo/mesh.h"
#include "surface/mesh.h"

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Borrow page storage by value. Reuse connectivity until topology changes.
 * @param mesh Validated source or private refinement candidate.
 * @param rings Optional incidence table from this exact topology.
 * @return Independent snapshot with COW coordinates.
 */
[[nodiscard]] SculptMesh ImportMesh(
    const Surface::Mesh&         mesh,
    std::shared_ptr<const Rings> rings = {});

/** @brief Exchange only the validated position pages on an isolated editor candidate. */
void ExportPoints(const SculptMesh& version, Surface::Mesh& candidate);

/**
 * @brief Transfer sculpt-only layers when an existing editor consumes the resolved cage.
 * @param version Immutable sculpt buffers.
 * @param target Isolated editor model with the same slots and polygon order.
 * @return False on an incompatible slot count or mismatched property type.
 */
[[nodiscard]] bool RestoreChannels(const SculptMesh& version, Surface::Mesh& target);
}
#endif
