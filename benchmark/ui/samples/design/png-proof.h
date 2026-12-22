/**
 * @file png-proof.h
 * @brief Exports and compares screenshots of the native UI example.
 */

#ifndef NXR_BENCHMARK_UI_DESIGN_PNG_PROOF_H
#define NXR_BENCHMARK_UI_DESIGN_PNG_PROOF_H

#include <filesystem>

namespace XOS::UI {

class Element;
class ElementHost;

namespace Sample {

/**
 * @brief Rasterize an XML-built tree and optionally compare a reference PNG of the same size.
 * @param root Detached root to lay out and paint.
 * @param width Logical client width in pixels.
 * @param height Logical client height in pixels.
 * @param scale Output pixels per logical pixel.
 * @param output PNG destination for the actual image.
 * @param reference Optional reference PNG path.
 * @param difference PNG destination for the heat map when comparing.
 * @param tolerance Maximum allowed difference per 8-bit premultiplied sRGB or alpha channel.
 * @param host Optional in-memory host for drawing open overlays.
 * @param changesOnly Skip matching outputs and diagnostics in batch comparisons.
 * @return Zero on success, one on I/O or raster error, or two for a valid difference.
 */
[[nodiscard]] int WriteProof(
    Element&                     root,
    int                          width,
    int                          height,
    float                        scale,
    const std::filesystem::path& output,
    const std::filesystem::path& reference,
    const std::filesystem::path& difference,
    int                          tolerance,
    ElementHost*                 host = nullptr,
    bool                         changesOnly = false);

}
}

#endif
