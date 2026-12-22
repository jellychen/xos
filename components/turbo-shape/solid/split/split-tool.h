/**
 * @file split-tool.h
 * @brief Describes a splitting field using a plane, a face or sketch chains.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SPLIT_SPLIT_TOOL_H
#define TS_SOLID_SPLIT_SPLIT_TOOL_H

#include "sketch-cuts.h"
#include "swept-curve.h"
#include "solid/topo/body.h"

namespace XOS::TS::Solid {

/**
 * @brief Retains a tool snapshot and the face whose outward support defines the field.
 */
struct SplitFaceTool {
    /**
     * @brief Immutable tool snapshot.
     */
    Body body_;

    /**
     * @brief Native face number.
     */
    std::size_t face_;
};

/**
 * @brief Selects an oriented plane, a supporting surface or sketch chains or spatial wires.
 */
using SplitTool = std::variant<PlaneForm, SplitFaceTool, SketchCuts, std::span<const SweptCurve>>;

}

#endif
