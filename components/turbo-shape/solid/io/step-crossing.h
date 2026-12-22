/**
 * @file step-crossing.h
 * @brief Single-body STEP transfer and correspondence marks.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_STEP_CROSSING_H
#define TS_SOLID_IO_STEP_CROSSING_H

#include "record-marks.h"
#include "solid/topo/body.h"
#include <string>
#include <string_view>

namespace XOS::TS::Solid {

/**
 * @brief Encodes one UTF-8 label as a quoted STEP Part 21 string.
 * @param text Unicode input with optional ASCII controls.
 * @return Quoted literal or an empty string for malformed UTF-8.
 */
[[nodiscard]] std::string StepString(std::string_view text);

/**
 * @brief Transfers one checked solid between kernels.
 */
class StepCrossing {
public:

    /**
     * @brief Writes exactly one validated body in memory.
     * @param body Source solid.
     * @return Complete STEP file or no value on unsupported geometry.
     */
    [[nodiscard]] static std::optional<std::string> Write(const Body& body);

    /**
     * @brief Accepts one complete solid with a single identity placement.
     * @param step Complete STEP file in memory.
     * @return Checked body or an empty snapshot on failure.
     */
    [[nodiscard]] static Body Read(std::string_view step);

    /**
     * @brief Collects one internal point per face and the parameter midpoint of each edge.
     * @param body Source solid.
     * @return Ordered marks or no value if any entity lacks a sample.
     */
    [[nodiscard]] static std::optional<RecordMarks> Marks(const Body& body);
};
}

#endif
