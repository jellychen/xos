/**
 * @file
 * @brief Stores a complete or role-filtered slice layer independently of its neighbors.
 */

#ifndef PRINTER_SLICER_LAYER_RECORD_H
#define PRINTER_SLICER_LAYER_RECORD_H

#include "layer.h"
#include "slice-error.h"

#include <cstdint>
#include <iosfwd>
#include <variant>

namespace XOS::PrinterSlicer {

/**
 * @brief Selects the content of one independently readable layer record.
 */
enum class LayerPart : std::uint8_t {
    /**
     * @brief Preserve original path order and every layer field.
     */
    ALL,
    /**
     * @brief Retain model contours, model extrusion and wall status.
     */
    MODEL,
    /**
     * @brief Retain support extrusion, interfaces and contacts on this underside.
     */
    SUPPORT,
};

/**
 * @brief Owns the decoded part of one bed-relative layer, including its original index.
 */
struct LayerRecord {
    /**
     * @brief Zero-based index in the original job.
     */
    std::size_t index_ = 0;
    /**
     * @brief Data selection saved in this record.
     */
    LayerPart part_ = LayerPart::ALL;
    /**
     * @brief Independently owned geometry with the original deposition heights.
     */
    Layer layer_;
};

/**
 * @brief Writes one versioned little-endian record with an integrity checksum.
 * @param output Caller-owned binary stream.
 * @param layer Complete source data in bed coordinates.
 * @param index Layer index within the original job.
 * @param part Selection to retain.
 * @return NONE on success, or a structured format, resource or stream error.
 */
[[nodiscard]] SliceError WriteLayer(
    std::ostream& output,
    const Layer&  layer,
    std::size_t   index,
    LayerPart     part = LayerPart::ALL) noexcept;

/**
 * @brief Reads exactly one independently framed record, leaving the stream at the next record.
 * @param input Caller-owned binary stream at the beginning of a record.
 * @return Complete owned layer data or a structured error.
 */
[[nodiscard]] std::variant<LayerRecord, SliceError> ReadLayer(std::istream& input) noexcept;

}

#endif
