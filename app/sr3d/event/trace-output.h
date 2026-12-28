/**
 * @file trace-output.h
 * @brief Address the current document's final render without creating a second GPU job.
 */
#ifndef APP_SR3D_EVENT_TRACE_OUTPUT_H
#define APP_SR3D_EVENT_TRACE_OUTPUT_H

#include "components/nerion/core/image.h"
#include <memory>

namespace XOS::Sr3d::Detail {

/** @brief Transient action state. It never enters undo history or saved project data. */
enum class TraceStage {
    PREVIEW,
    RENDERING,
    READY
};

/**
 * @brief The same action starts or stops the render and retrieves an already completed still.
 * @details A ready image is immutable and remains available while the save dialog is open.
 */
struct TraceOutput {
    mutable std::shared_ptr<const Nerion::Image> image_;
    mutable bool                                 denoised_ = false;
};

}
#endif
