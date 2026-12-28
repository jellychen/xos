/**
 * @file inspection-sites.h
 * @brief Extract a bounded set of navigable selections before releasing the worker mesh.
 */
#ifndef APP_SR3D_MODEL_INSPECTION_SITES_H
#define APP_SR3D_MODEL_INSPECTION_SITES_H

#include "inspection-site.h"
#include <cstddef>
#include <memory>
#include <stop_token>

namespace XOS::TS::SoupDoctor {
struct Report;
}

namespace XOS::Sr3d::Detail {
struct Cage;

/**
 * @brief Resolve locations while the positions and source numbering are still identical.
 * @param world Evaluated source in world millimeters.
 * @param report Unmodified findings from the doctor.
 * @param openings Receives the number of verified boundary loops or zero when uncertain.
 * @param stop Cancellation of the current worker ticket.
 * @return Shared guides or no data after cancellation.
 */
[[nodiscard]] std::shared_ptr<const InspectionSites> LocateSites(
    const Cage&                   world,
    const TS::SoupDoctor::Report& report,
    std::size_t&                  openings,
    std::stop_token               stop);

}
#endif
