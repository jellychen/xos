/**
 * @file candidate.h
 * @brief Holds an immutable repair preview and its verification report.
 */

#ifndef TS_SOUP_DOCTOR_ASSIST_CANDIDATE_H
#define TS_SOUP_DOCTOR_ASSIST_CANDIDATE_H

#include "soup/doctor/doctor.h"

#include <memory>

namespace XOS::TS::SoupDoctor {

/**
 * @brief Cheaply copyable preview. A copy keeps both the mesh and diagnostics alive.
 */
class Candidate {
public:

    /**
     * @brief Tests whether the kernel accepted every requested postcondition.
     * @return True for a verified mesh. Session::Commit also checks revision freshness.
     */
    [[nodiscard]] bool IsValid() const noexcept;

    /**
     * @brief Borrows the verified model for rendering or comparison.
     * @return Null on failure. Valid until the last copy of this candidate is released.
     */
    [[nodiscard]] const Soup* Mesh() const noexcept;

    /**
     * @brief Borrows diagnostics for the candidate, or for the retained input on failure.
     * @return The report, valid while this candidate owns the preview.
     */
    [[nodiscard]] const Report& Audit() const noexcept;

private:

    friend class Session;

    /**
     * @brief Token shared with the session until a constraint or revision changes.
     */
    std::shared_ptr<const unsigned> token_;

    /**
     * @brief Verified edit or the original snapshot for an unchanged result.
     */
    std::shared_ptr<const Soup> mesh_;

    /**
     * @brief Full attempt report. Its committed flag refers to the private pipeline run.
     */
    std::shared_ptr<const Report> report_;
};

}

#endif
