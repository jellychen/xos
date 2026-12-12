/**
 * @file
 * @brief Keeps transport side effects outside slicing and verifies the physical destination.
 */

#include "print-host.h"

#include <sstream>

namespace XOS::PrinterSlicer {

/**
 * @brief Builds a complete command stream before contacting the selected host.
 * @param mesh In-memory mesh.
 * @param profile Hardware settings and target identity.
 * @param pipeline Source pipeline whose handlers and stop token are preserved.
 * @return NONE on staging or a structured preflight, connection or delivery error.
 */
SliceError PrintHost::UploadGcode(
    const MeshView&       mesh,
    const PrinterProfile& profile,
    const Pipeline&       pipeline) noexcept {
    if (profile.device_id_.find_first_not_of(" \t\r\n") == std::string::npos ||
        profile.machine_.model_.find_first_not_of(" \t\r\n") == std::string::npos) {
        return {ErrorCode::INVALID_OPTIONS, "A printer model and physical device ID are required."};
    }
    const auto stop = pipeline.stop_;
    if (stop.stop_requested()) {
        return {ErrorCode::CANCELLED, "Cancelled before preparing printer upload."};
    }
    try {
        /*
         * No adapter sees partially generated commands. Probe after slicing to
         * minimize the interval between device verification and upload.
         */
        std::ostringstream file;
        auto               job   = pipeline;
        auto               error = job.SetPrinterProfile(profile);
        if (error.code_ == ErrorCode::NONE) {
            error = SliceToGcode(mesh, file, job);
        }
        if (error.code_ != ErrorCode::NONE) {
            return error;
        }
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled before checking the print host."};
        }
        const auto target = Probe(stop);
        if (const auto* failure = std::get_if<SliceError>(&target)) {
            if (failure->code_ == ErrorCode::NONE) {
                return {ErrorCode::IO_ERROR, "Host did not identify the printer."};
            }
            return *failure;
        }
        const auto& unit = std::get<PhysicalPrinter>(target);
        if (unit.device_id_ != profile.device_id_ || unit.model_ != profile.machine_.model_ ||
            unit.nozzle_diameter_mm_ != profile.machine_.nozzle_diameter_mm_ ||
            !unit.accepts_relative_e_) {
            return {
                ErrorCode::INVALID_OPTIONS, "Target device, nozzle or command format mismatch."};
        }
        if (stop.stop_requested()) {
            return {ErrorCode::CANCELLED, "Cancelled before sending G-code."};
        }
        const auto bytes = std::move(file).str();
        return Upload(unit, bytes, stop);
    } catch (const std::bad_alloc&) {
        return {ErrorCode::RESOURCE_LIMIT, "Insufficient memory to stage the print job."};
    } catch (...) {
        return {ErrorCode::IO_ERROR, "Print host failed to stage the job."};
    }
}

}
