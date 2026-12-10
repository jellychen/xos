/**
 * @file
 * @brief Exports a slice as generic single-extruder Cartesian G-code.
 */

#ifndef PRINTER_SLICER_GCODE_H
#define PRINTER_SLICER_GCODE_H

#include "printer-slicer.h"
#include "motion-profile.h"

#include <ostream>
#include <span>

namespace XOS::PrinterSlicer {

/**
 * @brief Numerically defines the bed and a generic filament extrusion process.
 */
struct GcodeOptions {
    /**
     * @brief Usable size of a zero-origin Cartesian bed in millimeters.
     */
    glm::dvec3 build_size_{220.0, 220.0, 250.0};
    /**
     * @brief Center the model and supports within the bed before applying the XY shift.
     */
    bool center_on_bed_ = true;
    /**
     * @brief Additional XY placement adjustment in millimeters.
     */
    glm::dvec2 xy_shift_{0.0};
    /**
     * @brief Filament diameter in millimeters.
     */
    double filament_diameter_ = 1.75;
    /**
     * @brief Maximum requested melt flow in cubic millimeters per second.
     */
    double max_flow_ = 10.0;
    /**
     * @brief Nominal travel speed in millimeters per second.
     */
    double travel_speed_ = 130.0;
    /**
     * @brief Fallback print speed in millimeters per second for internal paths.
     */
    double print_speed_ = 50.0;
    /**
     * @brief Exterior and first layer print speed in millimeters per second.
     */
    double outer_speed_ = 25.0;
    /**
     * @brief Speed for anchored bridges in millimeters per second.
     */
    double bridge_speed_ = 23.0;
    /**
     * @brief Relative material flow for bridges.
     */
    double bridge_flow_ = 1.0;
    /**
     * @brief Retraction length in millimeters of filament for long travels, or zero.
     */
    double retraction_ = 0.8;
    /**
     * @brief Retraction and re-prime speed in millimeters per second.
     */
    double retract_speed_ = 30.0;
    /**
     * @brief Reorder compatible infill strokes only if their travel cost decreases.
     */
    bool optimize_hatch_travel_ = true;
    /**
     * @brief Omit retraction on short sparse-infill moves proven to stay inside the model.
     */
    bool omit_enclosed_infill_retractions_ = true;
    /**
     * @brief Hotend setpoint in degrees Celsius.
     */
    unsigned nozzle_temperature_ = 200;
    /**
     * @brief Bed setpoint in degrees Celsius, or zero for an unheated bed.
     */
    unsigned bed_temperature_ = 60;
    /**
     * @brief Permit intentional support deposition trapped inside a sealed single-material cavity.
     */
    bool allow_enclosed_supports_ = false;
    /**
     * @brief Speeds in mm/s and extrusion multipliers for exposed top skin and ironing.
     */
    double top_speed_ = 25.0, top_flow_ = 1.0, ironing_speed_ = 15.0, ironing_flow_ = 0.03;
    /**
     * @brief Optional part cooling during top finishing, in percent. Negative one leaves fan
     * control alone.
     */
    int top_fan_percent_ = -1;
    /**
     * @brief Optimize travel between independent two-point support strokes of the same role.
     */
    bool optimize_support_travel_ = true;
    /**
     * @brief Target seconds per layer for cooling. Zero disables feed-rate adjustment.
     */
    double minimum_layer_seconds_ = 0.0;
    /**
     * @brief Lowest fraction of each eligible deposition speed when slowing short layers.
     */
    double cooling_speed_floor_ratio_ = 0.2;
};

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
    const Pipeline&     pipeline = {},
    const GcodeOptions& options  = {}) noexcept;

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
    const Pipeline&           pipeline = {},
    const GcodeOptions&       options  = {}) noexcept;

}

#endif
