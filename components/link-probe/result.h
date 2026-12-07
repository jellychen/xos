/**
 * @file result.h
 * @brief Owns the results and completion status of a diagnostic.
 */

#ifndef XOS_LINK_PROBE_RESULT_H
#define XOS_LINK_PROBE_RESULT_H

#include "hop.h"

#include <string>
#include <vector>

namespace XOS::LinkProbe {

/**
 * @brief Contains the selected address and all completed probes, including partial results.
 */
struct Result {
    /**
     * @brief Overall completion status.
     */
    Status status_ = Status::UNSUPPORTED;
    /**
     * @brief Numeric destination address, empty when resolution did not select one.
     */
    std::string destination_;
    /**
     * @brief Hops ordered by TTL. Direct diagnostics use one entry with hop limit zero.
     */
    std::vector<Hop> hops_;
    /**
     * @brief Native error associated with the overall status. Zero when unavailable.
     */
    int native_error_ = 0;

    /**
     * @brief Check whether the destination answered or accepted the requested connection.
     * @return True when at least one probe reached the destination and the diagnostic succeeded.
     */
    [[nodiscard]] bool IsSuccessful() const noexcept {
        return status_ == Status::REACHED;
    }
};

}  // namespace XOS::LinkProbe

#endif  // XOS_LINK_PROBE_RESULT_H
