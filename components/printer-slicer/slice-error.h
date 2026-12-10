/**
 * @file
 * @brief Defines structured, allocation-free error details.
 */

#ifndef PRINTER_SLICER_SLICE_ERROR_H
#define PRINTER_SLICER_SLICE_ERROR_H

#include <cstddef>
#include <limits>
#include <string_view>

namespace XOS::PrinterSlicer {

/**
 * @brief Identifies a failed slicing condition.
 */
enum class ErrorCode {
    /**
     * @brief The operation succeeded.
     */
    NONE,
    /**
     * @brief A slicing option or custom layer schedule is out of range.
     */
    INVALID_OPTIONS,
    /**
     * @brief The indexed geometry is empty, degenerate, or malformed.
     */
    INVALID_MESH,
    /**
     * @brief A welded mesh edge has only one incident face.
     */
    OPEN_MESH,
    /**
     * @brief A welded mesh edge has more than two incident faces.
     */
    NON_MANIFOLD_MESH,
    /**
     * @brief A layer has intersecting, touching, or degenerate contours.
     */
    INVALID_CONTOUR,
    /**
     * @brief A custom toolpath is malformed.
     */
    INVALID_TOOLPATH,
    /**
     * @brief A configured limit or memory budget was exhausted.
     */
    RESOURCE_LIMIT,
    /**
     * @brief The caller requested cancellation.
     */
    CANCELLED,
    /**
     * @brief A custom handler threw an exception.
     */
    HANDLER_FAILED,
    /**
     * @brief A system or numerical failure prevented a complete result.
     */
    INTERNAL_ERROR,
    /**
     * @brief The machine instruction output stream failed.
     */
    IO_ERROR,
    /**
     * @brief A print layer has missing model extrusion or an unresolved section.
     */
    INCOMPLETE_TOOLPATH,
    /**
     * @brief No admissible support satisfies the requested contact, geometry, or load constraints.
     */
    SUPPORT_STABILITY_FAILED,
    /**
     * @brief Breakaway support lies inside a sealed void with no exterior removal path.
     */
    ENCLOSED_SUPPORT,
};

/**
 * @brief Reports a failure without owning dynamic storage.
 */
struct SliceError {
    /**
     * @brief Failure category.
     */
    ErrorCode code_ = ErrorCode::NONE;
    /**
     * @brief Static detail string. Custom handlers must use static storage.
     */
    std::string_view message_;
    /**
     * @brief Affected triangle, vertex, layer, or handler index where known.
     */
    std::size_t index_ = std::numeric_limits<std::size_t>::max();
};

}

#endif
