/**
 * @file export-control.h
 * @brief Shares progress and publication checks across export operations.
 */

#ifndef XOS_AV_VIDEO_EXPORT_CONTROL_H
#define XOS_AV_VIDEO_EXPORT_CONTROL_H

#include "composition-options.h"
#include "operation.h"
#include "../audio/media-muxer.h"

#include <algorithm>
#include <exception>

namespace XOS::AV::Detail {

/**
 * @brief Report progress and check cancellation after the callback.
 * @param control Export callbacks and cancellation token.
 * @param progress Fraction completed in [0, 1].
 */
inline void Report(const ExportControl& control, double progress) {
    if (control.progress_) {
        try {
            control.progress_(std::clamp(progress, 0.0, 1.0));
        } catch (const std::exception& error) {
            if (progress < 1.0) {
                throw Error{Error::Code::INTERNAL, error.what()};
            }
            // Completion callbacks cannot invalidate a file that is already published.
        } catch (...) {
            if (progress < 1.0) {
                throw Error{Error::Code::INTERNAL, "Export progress callback failed"};
            }
        }
    }
    if (progress < 1.0) {
        CheckStop(control.stop_);
    }
}

/**
 * @brief Finalize and publish the staged media file.
 * @param muxer Active container with all packets written.
 * @param control Export progress and cancellation settings.
 */
inline void Publish(XOS::Detail::MediaMuxer& muxer, const ExportControl& control) {
    CheckStop(control.stop_);
    try {
        muxer.Finish(control.stop_);
    } catch (...) {
        CheckStop(control.stop_);
        throw;
    }
    Report(control, 1.0);
}

}  // namespace XOS::AV::Detail

#endif
