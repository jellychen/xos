/**
 * @file report.cc
 * @brief Checks the complete polygon mesh publication contract.
 */

#include "report.h"

namespace XOS::TS::SoupDoctor {

/**
 * @brief Checks both geometric defect selections without inspecting other categories.
 * @return True for a short edge, collapsed ring or insufficient face area.
 */
bool Report::HasDegeneracies() const noexcept {
    return !degenerate_edges_.empty() || !degenerate_faces_.empty();
}

/**
 * @brief Requires closed topology, positive material orientation and a complete clear scan.
 * @return True only when there are no remaining defects.
 */
bool Report::IsClean() const noexcept {
    return valid_ && manifold_ && watertight_ && complete_ && open_edges_.empty() &&
           non_manifold_edges_.empty() && inconsistent_edges_.empty() && !HasDegeneracies() &&
           isolated_vertices_.empty() && invalid_vertices_.empty() &&
           non_manifold_vertices_.empty() && coincident_vertices_.empty() &&
           duplicate_faces_.empty() && unresolved_faces_.empty() && reversed_faces_.empty() &&
           zero_volume_shells_.empty() && intersections_.empty();
}

}
