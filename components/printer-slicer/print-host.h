/**
 * @file
 * @brief Provides a transport boundary for sending validated, single-extruder print jobs.
 */

#ifndef PRINTER_SLICER_PRINT_HOST_H
#define PRINTER_SLICER_PRINT_HOST_H

#include "gcode.h"

#include <string>
#include <string_view>

namespace XOS::PrinterSlicer {

/**
 * @brief Reports the physical printer currently selected by the host adapter.
 * @details Unknown values are not accepted for delivery. Obtain the nozzle and ID
 * from the connected unit or the adapter's explicit device configuration.
 */
struct PhysicalPrinter {
    /**
     * @brief Model key and unique unit ID, independent of the connection address.
     */
    std::string model_{}, device_id_{};

    /**
     * @brief Installed nozzle diameter in millimeters.
     */
    double nozzle_diameter_mm_ = 0.0;

    /**
     * @brief True for hosts accepting single-extruder XYZ G-code with relative E.
     */
    bool accepts_relative_e_ = false;
};

/**
 * @brief Implement one adapter per transport. The application owns its connection
 * settings, endpoint, timeouts and authentication. Offline slicing never calls it.
 */
class PrintHost {
public:

    /**
     * @brief Releases adapter-owned transport resources.
     */
    virtual ~PrintHost() = default;

    /**
     * @brief Tests the connection and reports the selected unit without sending a job.
     * @param stop Cooperative cancellation.
     * @return Current device or a structured connection error.
     */
    [[nodiscard]] virtual std::variant<PhysicalPrinter, SliceError> Probe(StopToken stop) = 0;

    /**
     * @brief Slices, preflights and uploads a complete file without starting the printer.
     * @param mesh Borrowed geometry valid until return.
     * @param profile Selected machine, material, process and expected physical ID.
     * @param pipeline Job settings copied before applying the profile.
     * @return NONE after the adapter accepts the file, otherwise a structured failure.
     */
    [[nodiscard]] SliceError UploadGcode(
        const MeshView&       mesh,
        const PrinterProfile& profile,
        const Pipeline&       pipeline = {}) noexcept;

    /**
     * @brief Sends a model supplied as in-memory triangles.
     * @param triangles Borrowed faces valid until return.
     * @param profile Requested printer setup and physical ID.
     * @param pipeline Per-job settings.
     * @return Status of staging the G-code on the selected device.
     */
    [[nodiscard]] SliceError UploadGcode(
        std::span<const Triangle> triangles,
        const PrinterProfile&     profile,
        const Pipeline&           pipeline = {}) noexcept {
        return UploadGcode(MeshView{.faces_ = triangles}, profile, pipeline);
    }

protected:

    /**
     * @brief Stages the job on the probed device. Implementations must reject a changed
     * target and must not initiate a print. No automatic retry is performed.
     * @param device Verified target borrowed for this call only.
     * @param gcode Complete file bytes borrowed until return. Copy before retaining.
     * @param stop Cooperative cancellation for transport operations.
     * @return NONE after staging or an adapter-specific error.
     */
    [[nodiscard]] virtual SliceError
    Upload(const PhysicalPrinter& device, std::string_view gcode, StopToken stop) = 0;
};

}

#endif
