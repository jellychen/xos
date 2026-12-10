/**
 * @file composition-options.h
 * @brief Defines video export settings and progress reporting.
 */

#ifndef XOS_AV_VIDEO_COMPOSITION_OPTIONS_H
#define XOS_AV_VIDEO_COMPOSITION_OPTIONS_H

#include "common/thread/stop-token.h"

#include <functional>
#include <string>

namespace XOS::AV {

/**
 * @brief Cooperative cancellation and optional progress shared by AV exports.
 */
struct ExportControl {
    Common::StopToken           stop_;  ///< Checked during local I/O and before output publication.
    std::function<void(double)> progress_;  ///< Called on the export thread with values in [0, 1].
};

}  // namespace XOS::AV

#endif
