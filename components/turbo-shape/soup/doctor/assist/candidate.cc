/**
 * @file candidate.cc
 * @brief Provides read-only access to a preview without exposing invalid geometry.
 */

#include "candidate.h"

namespace XOS::TS::SoupDoctor {

/**
 * @brief Checks successful validation independently of whether the repair changed any faces.
 * @return True when an audited mesh is available.
 */
bool Candidate::IsValid() const noexcept {
    return mesh_ && report_ && report_->repair_error_ == RepairError::NONE && report_->IsClean();
}

/**
 * @brief Borrows the complete verified candidate.
 * @return Immutable mesh or null after a failed preview.
 */
const Soup* Candidate::Mesh() const noexcept {
    return mesh_.get();
}

/**
 * @brief Returns diagnostics without dereferencing an empty or moved-from handle.
 * @return Stored audit, or an empty report for an unused handle.
 */
const Report& Candidate::Audit() const noexcept {
    static const Report kEmpty;
    return report_ ? *report_ : kEmpty;
}

}
