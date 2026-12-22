/**
 * @file split-record.cc
 * @brief Resolves planar tools and validates strict or partial selection policies.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "split-record.h"

#include "division.h"
#include "imprint.h"
#include "side-field.h"
#include "split.h"
#include "solid/query/body-query.h"

namespace XOS::TS::Solid {
namespace {

/**
 * @brief Resolves full supporting planes without extending a bounded curved or bent wire.
 * @param body Target snapshot used for the reach of open ends.
 * @param tool Original splitting tool.
 * @return Ordered affine supports or no value for unsupported bounded strips.
 */
std::optional<std::vector<PlaneForm>> Planes(const Body& body, const SplitTool& tool) {
    if (const auto* plane = std::get_if<PlaneForm>(&tool)) {
        return std::vector{*plane};
    }
    if (const auto* face = std::get_if<SplitFaceTool>(&tool)) {
        const auto plane = BodyQuery(face->body_).FacePlane(face->face_);
        if (!plane) {
            return {};
        }
        return std::vector{*plane};
    }

    /*
     * Only a single straight segment extends in both directions over the
     * entire target. Extending an interior segment would create extra seams.
     */
    const auto bounds = body.Bounds(1.e-9, false);
    if (!bounds) {
        return {};
    }
    std::optional<std::vector<Detail::SideField>> fields;
    if (const auto* sketch = std::get_if<SketchCuts>(&tool)) {
        for (const auto& chain : sketch->curves_) {
            if (chain.size() != 1 || !std::holds_alternative<PlanarLine>(chain.front())) {
                return {};
            }
        }
        fields = Detail::SketchFields(*sketch, *bounds);
    } else {
        const auto wires = std::get<std::span<const SweptCurve>>(tool);
        for (const auto& wire : wires) {
            if (wire.segments_.size() != 1 ||
                !std::holds_alternative<SpatialLine>(wire.segments_.front())) {
                return {};
            }
        }
        fields = Detail::WireFields(wires, *bounds);
    }
    if (!fields || fields->empty()) {
        return {};
    }
    std::vector<PlaneForm> planes;
    planes.reserve(fields->size());
    for (const auto& field : *fields) {
        if (field.kind_ != FieldKind::CURVE || field.patches_.size() != 1 ||
            !field.patches_.front().Plane()) {
            return {};
        }
        planes.push_back(*field.patches_.front().Plane());
    }
    return planes;
}

}

/**
 * @brief Keeps the original operand and the source of every output entity.
 * @param body Original planar solid.
 * @param faces Requested face numbers.
 * @param tool Unbounded or fully extended planar tools.
 * @return Recorded imprint, absent when nothing crosses or any operation fails.
 */
std::optional<SplitRecord> SplitFacesWhereCrossed(
    const Body&                  body,
    std::span<const std::size_t> faces,
    const SplitTool&             tool) {
    const auto planes = Planes(body, tool);
    if (!planes) {
        return {};
    }
    SplitRecord record;
    auto        result = Detail::Imprint(body, faces, *planes, &record);
    if (!result) {
        return {};
    }

    /*
     * Walk the request instead of the shell to retain the caller's order.
     * All missed faces remain valid kept faces of the result.
     */
    for (std::size_t i = 0; i < faces.size(); ++i) {
        if (!result->added_[i]) {
            record.missed_.push_back(faces[i]);
        }
    }
    record.source_ = body;
    record.result_ = std::move(*result);
    return record;
}

/**
 * @brief Discards the private candidate if any requested face remains whole.
 * @param body Original planar solid.
 * @param faces Every selected face must split.
 * @param tool Planar support or straight extended wire fields.
 * @return Recorded imprint or no value.
 */
std::optional<SplitRecord>
SplitAllFaces(const Body& body, std::span<const std::size_t> faces, const SplitTool& tool) {
    auto record = SplitFacesWhereCrossed(body, faces, tool);
    if (record && !record->missed_.empty()) {
        return {};
    }
    return record;
}

/**
 * @brief Accepts one extended plane and applies the closed-component checks of SplitBody.
 * @param body Original solid.
 * @param tool One complete support.
 * @return Two oriented groups or no value when the split cannot be certified.
 */
std::optional<BodyParts> SplitBodyWithTool(const Body& body, const SplitTool& tool) {
    const auto planes = Planes(body, tool);
    if (!planes || planes->size() != 1) {
        return {};
    }
    return SplitBody(body, planes->front());
}

/**
 * @brief Resolves a single support and keeps the original snapshot when it misses.
 * @param body Source snapshot.
 * @param tool Plane or one complete planar support.
 * @return Immutable operand with ordered parts and history, absent on failure.
 */
std::optional<BodyDivision> DivideBody(const Body& body, const SplitTool& tool) {
    const auto planes = Planes(body, tool);
    if (!planes || planes->size() != 1 || !body) {
        return {};
    }
    BodyDivision record;
    record.source_ = body;
    if (!Detail::Divide(body, planes->front(), nullptr, &record)) {
        return {};
    }
    return record;
}

}
