/**
 * @file trace-scope.h
 * @brief Records a synchronous trace slice when leaving a scope.
 */

#ifndef COMMON_DIAGNOSTICS_TRACE_SCOPE_H
#define COMMON_DIAGNOSTICS_TRACE_SCOPE_H

#include "trace-event.h"

#include <memory>

namespace XOS::Common {

class TraceRecorder;

namespace Detail {
struct TraceState;
}

/**
 * @brief Move-only completion of one synchronous trace slice.
 * @details Create, move and finish on the same thread. Close nested scopes from inside out.
 *          Scope labels are copied at construction. The scope does not keep the recorder alive.
 */
class TraceScope final {
public:

    /**
     * @brief Construct an inactive trace scope.
     */
    TraceScope() noexcept = default;

    /**
     * @brief Finish a still-active slice.
     */
    ~TraceScope();

    /**
     * @brief Transfer responsibility for finishing the slice.
     * @param other Scope to move from.
     */
    TraceScope(TraceScope&& other) noexcept;

    /**
     * @brief Check whether the recorder and unfinished scope are still active.
     * @return True before finishing when the recorder is alive.
     */
    [[nodiscard]] explicit operator bool() const noexcept;

    /**
     * @brief Record the slice duration immediately.
     * @return True if this call recorded the slice. A second finish or a finish on a different
     *         thread discards the outstanding scope.
     */
    bool Finish() noexcept;

private:

    friend class TraceRecorder;

    /**
     * @brief Initialize a start event and retain a weak reference to its destination buffer.
     * @param state Owned trace recorder state to reference.
     * @param category UTF-8 category label.
     * @param name UTF-8 event name.
     */
    TraceScope(
        const std::shared_ptr<Detail::TraceState>& state,
        std::string_view                           category,
        std::string_view                           name) noexcept;

    /**
     * @brief Weak destination so an open span does not extend the buffer's lifetime.
     */
    std::weak_ptr<Detail::TraceState> state_;

    /**
     * @brief Owned start timestamp, lane and label data.
     */
    Detail::TraceEvent event_;
};

}  // namespace XOS::Common

#endif  // COMMON_DIAGNOSTICS_TRACE_SCOPE_H
