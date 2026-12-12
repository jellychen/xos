/**
 * @file
 * @brief One-call slicing and G-code export from in-memory geometry.
 */

#ifndef PRINTER_SLICER_SLICER_H
#define PRINTER_SLICER_SLICER_H

#include "gcode.h"

#include <string>

namespace XOS::PrinterSlicer {

/**
 * @brief Reusable simple settings for a single printer. No connection is opened.
 * @details Every call borrows the input until return. Use Pipeline for custom passes.
 * @code
 * auto result = Slicer{.supports_ = true}.Gcode(triangles);
 * @endcode
 */
struct Slicer {
    /**
     * @brief Machine, filament and process presets checked at the start of each job.
     */
    PrinterProfile printer_{};
    /**
     * @brief Enable automatic regional supports. Defaults to the existing support-free process.
     */
    bool supports_ = false;
    /**
     * @brief Optional cooperative cancellation token.
     */
    StopToken stop_{};

    /**
     * @brief Slices once and keeps the original, layers and active printer settings.
     * @param mesh Borrowed mesh in millimeters.
     * @return Independently owned result or a structured error.
     */
    [[nodiscard]] std::variant<SlicedModel, SliceError> Slice(const MeshView& mesh) const noexcept;

    /**
     * @brief Retains model and support geometry from a triangle array.
     * @param triangles Borrowed triangles in millimeters.
     * @return Owned slice or error.
     */
    [[nodiscard]] std::variant<SlicedModel, SliceError> Slice(
        std::span<const Triangle> triangles) const noexcept {
        return Slice(MeshView{.faces_ = triangles});
    }

    /**
     * @brief Produces a complete in-memory file without retaining source geometry.
     * @param mesh Borrowed mesh in millimeters.
     * @return Owned G-code bytes on success or a structured error.
     */
    [[nodiscard]] std::variant<std::string, SliceError> Gcode(const MeshView& mesh) const noexcept;

    /**
     * @brief Generates G-code directly from triangles.
     * @param triangles Borrowed triangles in millimeters.
     * @return Owned G-code bytes or error.
     */
    [[nodiscard]] std::variant<std::string, SliceError> Gcode(
        std::span<const Triangle> triangles) const noexcept {
        return Gcode(MeshView{.faces_ = triangles});
    }

    /**
     * @brief Streams a large job without allocating a complete output string.
     * @param mesh Borrowed mesh in millimeters.
     * @param output Borrowed output stream. A write failure may leave partial bytes.
     * @return NONE on success or a structured error.
     */
    [[nodiscard]] SliceError Gcode(const MeshView& mesh, std::ostream& output) const noexcept;

    /**
     * @brief Generates G-code from triangles into an existing stream.
     * @param triangles Borrowed triangles in millimeters.
     * @param output Borrowed output stream.
     * @return NONE on success or a structured error.
     */
    [[nodiscard]] SliceError Gcode(std::span<const Triangle> triangles, std::ostream& output)
        const noexcept {
        return Gcode(MeshView{.faces_ = triangles}, output);
    }

private:

    /**
     * @brief Resolves the same printer and support settings for both operations.
     * @param pipeline Fresh local pipeline for the current job.
     * @return NONE or the configuration error before any geometry is processed.
     */
    [[nodiscard]] SliceError Configure(Pipeline& pipeline) const noexcept;
};

}

#endif
