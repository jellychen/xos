/**
 * @file
 * @brief Exports a slice as generic single-extruder Cartesian G-code.
 */

#ifndef PRINTER_SLICER_GCODE_H
#define PRINTER_SLICER_GCODE_H

#include "printer-slicer.h"
#include "motion-profile.h"
#include "gcode-options.h"

#include <ostream>
#include <span>

namespace XOS::PrinterSlicer {

/**
 * @brief Checks whether a path plan passes the exporter's preflight.
 * @param layers Finished slice output from a toolpath-enabled pipeline.
 * @param options Cartesian machine and material parameters used for the export.
 * @return NONE on success, or a structured error with the failing layer where applicable.
 * @details No G-code is emitted. Firmware compatibility and physical print quality
 * require validation with the target printer and material.
 */
[[nodiscard]] SliceError ValidateGcodePlan(
    std::span<const Layer> layers,
    const GcodeOptions&    options = {}) noexcept;

/**
 * @brief Estimates Cartesian motion seconds including layer changes, acceleration, travel and
 * retraction.
 * @param layers Complete slice.
 * @param options Export settings used to plan placement, feeds and ordering.
 * @param motion Calibrated effective machine accelerations and cornering tolerance.
 * @return Motion seconds or a preflight error. Thermal waits, homing and firmware delays are
 * excluded.
 */
[[nodiscard]] std::variant<double, SliceError> EstimatePrintTime(
    std::span<const Layer> layers,
    const GcodeOptions&    options = {},
    const MotionProfile&   motion  = {}) noexcept;

/**
 * @brief Estimates whole-job motion with cooperative cancellation.
 * @param layers Complete job to time.
 * @param options Machine and export settings.
 * @param motion Acceleration and cornering profile.
 * @param stop Cancellation request checked during preflight and motion replay.
 * @return Motion seconds or a structured error.
 */
[[nodiscard]] std::variant<double, SliceError> EstimatePrintTime(
    std::span<const Layer> layers,
    const GcodeOptions&    options,
    const MotionProfile&   motion,
    StopToken              stop) noexcept;

/**
 * @brief Writes a complete G-code stream after validating paths and machine limits.
 * @param output Binary or text stream at the desired write position.
 * @param layers Finished slice output from a toolpath-enabled pipeline.
 * @param options Cartesian machine and material parameters.
 * @return Failure or NONE. Preflight failures leave the stream untouched.
 * An I/O failure can leave a partial stream.
 */
[[nodiscard]] SliceError WriteGcode(
    std::ostream&          output,
    std::span<const Layer> layers,
    const GcodeOptions&    options = {}) noexcept;

/**
 * @brief Slices an indexed mesh and writes Cartesian single-extruder G-code.
 * @param mesh Indexed mesh or direct triangle view in millimeters.
 * @param output Caller-owned destination stream.
 * @param pipeline Slicing process and optional stage handlers.
 * @param options Cartesian machine and material parameters.
 * @return Failure or NONE. An I/O failure can leave a partial stream.
 */
[[nodiscard]] SliceError SliceToGcode(
    const MeshView&     mesh,
    std::ostream&       output,
    const Pipeline&     pipeline,
    const GcodeOptions& options) noexcept;

/**
 * @brief Slices positioned triangles and writes Cartesian single-extruder G-code.
 * @param triangles Borrowed closed triangles in millimeters.
 * @param output Caller-owned destination stream.
 * @param pipeline Slicing process and optional stage handlers.
 * @param options Cartesian machine and material parameters.
 * @return Failure or NONE. An I/O failure can leave a partial stream.
 */
[[nodiscard]] SliceError SliceToGcode(
    std::span<const Triangle> triangles,
    std::ostream&             output,
    const Pipeline&           pipeline,
    const GcodeOptions&       options) noexcept;

/**
 * @brief Exports an indexed mesh using the active printer, including its bed and thermal limits.
 * @param mesh Borrowed mesh.
 * @param output Caller-owned destination stream.
 * @param pipeline Slicing process with the configured printer.
 * @return NONE or a structured slicing or export failure.
 */
[[nodiscard]] inline SliceError
SliceToGcode(const MeshView& mesh, std::ostream& output, const Pipeline& pipeline = {}) noexcept {
    return SliceToGcode(mesh, output, pipeline, pipeline.support_timing_.gcode_);
}

/**
 * @brief Exports in-memory triangles using the active printer.
 * @param triangles Borrowed triangles.
 * @param output Caller-owned destination stream.
 * @param pipeline Slicing process with the configured printer.
 * @return NONE or a structured slicing or export failure.
 */
[[nodiscard]] inline SliceError SliceToGcode(
    std::span<const Triangle> triangles,
    std::ostream&             output,
    const Pipeline&           pipeline = {}) noexcept {
    return SliceToGcode(triangles, output, pipeline, pipeline.support_timing_.gcode_);
}

}

#endif
