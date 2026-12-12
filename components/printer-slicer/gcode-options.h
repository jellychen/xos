/**
 * @file
 * @brief Defines the Cartesian machine and extrusion settings used for motion and export.
 */

#ifndef PRINTER_SLICER_GCODE_OPTIONS_H
#define PRINTER_SLICER_GCODE_OPTIONS_H

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::PrinterSlicer {

/**
 * @brief Selects the printable XY footprint.
 */
enum class BedShape {
    /**
     * @brief Full rectangular footprint.
     */
    RECTANGULAR,
    /**
     * @brief Inscribed circular bed with equal X and Y diameters.
     */
    CIRCULAR,
};

/**
 * @brief Numerically defines the bed and a generic filament extrusion process.
 */
struct GcodeOptions {
    /**
     * @brief Usable XY extents and Z height in millimeters.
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
     * @brief Bed setpoint in degrees Celsius, or zero to disable heating.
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

    /**
     * @brief Footprint and firmware coordinate origin, independent of job centering.
     */
    BedShape bed_shape_     = BedShape::RECTANGULAR;
    bool     center_origin_ = false;

    /**
     * @brief Maximum speed for vertical positioning in mm/s.
     */
    double z_speed_ = 15.0;

    /**
     * @brief Emit bed heater commands only on devices equipped with a heated bed.
     */
    bool has_heated_bed_ = true;

    /**
     * @brief Checks that the Cartesian process and machine parameters can be exported.
     * @return True for a supported profile.
     */
    [[nodiscard]] bool IsValid() const noexcept;
};

}

#endif
