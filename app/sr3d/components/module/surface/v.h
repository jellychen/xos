/** @file v.h
 * @brief Contextual surface editor mounted in the existing workspace slots.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SURFACE_V_H
#define APP_SR3D_COMPONENTS_MODULE_SURFACE_V_H
#include "../base/slots.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {
Node PlaneBadge(const SurfaceDraft& draft, const Dispatch& send);
void MountSurface(Slots& slots, const State& state, const Dispatch& send);
}
#endif
