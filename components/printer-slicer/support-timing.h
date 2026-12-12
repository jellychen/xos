/**
 * @file
 * @brief Defines the machine used to compare whole-job motion during balanced support selection.
 */

#ifndef PRINTER_SLICER_SUPPORT_TIMING_H
#define PRINTER_SLICER_SUPPORT_TIMING_H

#include "gcode-options.h"
#include "motion-profile.h"

namespace XOS::PrinterSlicer {

/**
 * @brief Controls balanced support timing for retained slice jobs and machine export.
 */
struct SupportTiming {
    /**
     * @brief Export profile used by Slice and SliceModel. SliceToGcode uses its actual export
     * profile.
     */
    GcodeOptions gcode_{};
    /**
     * @brief Accelerations and cornering model shared with EstimatePrintTime.
     */
    MotionProfile motion_{};
};

}

#endif
