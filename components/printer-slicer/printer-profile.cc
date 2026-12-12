/**
 * @file
 * @brief Checks reusable hardware and material settings before installing them in a pipeline.
 */

#include "printer-profile.h"

#include "pipeline.h"

#include <algorithm>

namespace XOS::PrinterSlicer {

/**
 * @brief Combines the printer defaults and the selected material for the exporter.
 * @return An independent command configuration.
 */
GcodeOptions PrinterProfile::Gcode() const noexcept {
    auto options                = machine_.gcode_;
    options.filament_diameter_  = filament_.diameter_mm_;
    options.nozzle_temperature_ = filament_.nozzle_c_;
    options.bed_temperature_    = filament_.bed_c_;
    options.has_heated_bed_     = options.has_heated_bed_ && machine_.max_bed_c_ != 0;
    if (filament_.max_flow_mm3_s_) {
        options.max_flow_ = std::min(options.max_flow_, *filament_.max_flow_mm3_s_);
    }
    return options;
}

/**
 * @brief Checks explicit values and nozzle-derived defaults against supported dimensions.
 * @return NONE or a structured option error.
 */
SliceError PrinterProfile::Validate() const noexcept {
    if (!(machine_.nozzle_diameter_mm_ >= 0.02 && machine_.nozzle_diameter_mm_ <= 10.0)) {
        return {ErrorCode::INVALID_OPTIONS, "Nozzle diameter must be between 0.02 and 10 mm."};
    }
    const auto compatible = [&](const auto& choices) {
        return choices.empty() || (!machine_.model_.empty() &&
                                   std::ranges::find(choices, machine_.model_) != choices.end());
    };
    if (!compatible(process_.compatible_models_) || !compatible(filament_.compatible_models_)) {
        return {
            ErrorCode::INVALID_OPTIONS, "Process or filament does not support this printer model."};
    }
    const auto& nozzles = process_.compatible_nozzles_mm_;
    if ((!nozzles.empty() &&
         std::ranges::find(nozzles, machine_.nozzle_diameter_mm_) == nozzles.end()) ||
        !(filament_.minimum_nozzle_mm_ >= 0.0 &&
          filament_.minimum_nozzle_mm_ <= machine_.nozzle_diameter_mm_)) {
        return {
            ErrorCode::INVALID_OPTIONS, "Process or filament is incompatible with this nozzle."};
    }
    if (filament_.diameter_mm_ != machine_.gcode_.filament_diameter_) {
        return {ErrorCode::INVALID_OPTIONS, "Filament diameter does not match the printer."};
    }
    if (filament_.nozzle_c_ > machine_.max_nozzle_c_ || filament_.bed_c_ > machine_.max_bed_c_ ||
        (!machine_.gcode_.has_heated_bed_ && filament_.bed_c_ != 0)) {
        return {ErrorCode::INVALID_OPTIONS, "Material temperature exceeds the device limit."};
    }
    if (!(machine_.gcode_.max_flow_ >= 0.01 && machine_.gcode_.max_flow_ <= 1000.0)) {
        return {
            ErrorCode::INVALID_OPTIONS, "Machine flow limit must be between 0.01 and 1000 mm³/s."};
    }
    if (filament_.max_flow_mm3_s_ &&
        !(*filament_.max_flow_mm3_s_ >= 0.01 && *filament_.max_flow_mm3_s_ <= 1000.0)) {
        return {
            ErrorCode::INVALID_OPTIONS, "Filament flow limit must be between 0.01 and 1000 mm³/s."};
    }
    const double width  = LineWidth();
    const double height = LayerHeight();
    if (!(width >= 0.02 && width <= 10.0)) {
        return {ErrorCode::INVALID_OPTIONS, "Line width must be between 0.02 and 10 mm."};
    }
    if (!(height >= 0.01 && height <= 5.0 && process_.first_layer_height_mm_ >= 0.0 &&
          process_.first_layer_height_mm_ <= 5.0 && height <= width &&
          process_.first_layer_height_mm_ <= width && height <= machine_.nozzle_diameter_mm_ &&
          process_.first_layer_height_mm_ <= machine_.nozzle_diameter_mm_)) {
        return {ErrorCode::INVALID_OPTIONS, "Layer height exceeds the nozzle or bead limits."};
    }
    if (!Gcode().IsValid()) {
        return {ErrorCode::INVALID_OPTIONS, "Invalid printer build area or extrusion settings."};
    }
    if (!machine_.motion_.IsValid()) {
        return {ErrorCode::INVALID_OPTIONS, "Invalid printer accelerations or junction deviation."};
    }
    return {};
}

/**
 * @brief Checks physical identity without treating an unspecified identifier as a match.
 * @param other Setup to compare against.
 * @return True only if both identify the same device, nozzle diameter and feedstock.
 */
bool PrinterProfile::SameHardwareAndSpool(const PrinterProfile& other) const noexcept {
    const auto known = [](const std::string& value) {
        return value.find_first_not_of(" \t\r\n") != std::string::npos;
    };
    return Validate().code_ == ErrorCode::NONE && other.Validate().code_ == ErrorCode::NONE &&
           known(machine_.model_) && known(device_id_) && known(filament_.material_) &&
           known(spool_id_) && machine_.model_ == other.machine_.model_ &&
           device_id_ == other.device_id_ && filament_.material_ == other.filament_.material_ &&
           spool_id_ == other.spool_id_ &&
           machine_.nozzle_diameter_mm_ == other.machine_.nozzle_diameter_mm_ &&
           filament_.diameter_mm_ == other.filament_.diameter_mm_;
}

/**
 * @brief Applies a validated device without replacing handlers, support settings or edits.
 * @param profile Reusable hardware and material settings. No references are retained.
 * @return NONE on success, or a validation error with the pipeline unchanged.
 */
SliceError Pipeline::SetPrinterProfile(const PrinterProfile& profile) noexcept {
    const auto status = profile.Validate();
    if (status.code_ != ErrorCode::NONE) {
        return status;
    }
    options_.line_width_         = profile.LineWidth();
    options_.layer_height_       = profile.LayerHeight();
    options_.first_layer_height_ = profile.process_.first_layer_height_mm_;
    support_timing_              = {profile.Gcode(), profile.machine_.motion_};
    return {};
}

}
