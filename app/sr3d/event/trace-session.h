/**
 * @file trace-session.h
 * @brief Request scheduling and bounded acceleration storage from one document.
 */
#ifndef APP_SR3D_EVENT_TRACE_SESSION_H
#define APP_SR3D_EVENT_TRACE_SESSION_H

#include "common/thread/sequenced-task-runner.h"
#include <memory>

namespace XOS::Nerion {
class TraceCache;
}

namespace XOS::Sr3d::Detail {

/** @brief Borrowed synchronous request, answered by the active document controller. */
struct TraceSession {
    mutable Common::SequencedTaskRunner         runner_;
    mutable std::shared_ptr<Nerion::TraceCache> cache_;
};

}
#endif
