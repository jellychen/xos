/**
 * @file piece-sides.cc
 * @brief Classifies trimmed face witnesses against independent splitting fields.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "body-query.h"
#include "face-index.h"

#include "solid/split/plane-cut.h"
#include "solid/split/side-field.h"

#include <cmath>
#include <limits>

namespace XOS::TS::Solid {
namespace {

/**
 * @brief Prepares one field per tool curve or a single surface field.
 * @param body Split snapshot used for bounding sweeps.
 * @param tool Original splitting tool.
 * @return Prepared fields or no value for an invalid tool.
 */
std::optional<std::vector<Detail::SideField>> Fields(const Body& body, const SplitTool& tool) {
    if (const auto* sketch = std::get_if<SketchCuts>(&tool)) {
        const auto bounds = body.Bounds(1.e-9, false);
        return bounds ? Detail::SketchFields(*sketch, *bounds) : std::nullopt;
    }
    if (const auto* wires = std::get_if<std::span<const SweptCurve>>(&tool)) {
        const auto bounds = body.Bounds(1.e-9, false);
        return bounds ? Detail::WireFields(*wires, *bounds) : std::nullopt;
    }
    std::vector<Detail::SideField> fields(1);
    auto&                          field = fields.front();
    if (const auto* plane = std::get_if<PlaneForm>(&tool)) {
        const auto frame = Detail::CutFrame(*plane);
        if (!frame) {
            return {};
        }
        field.patches_.emplace_back(Surface::Plane(*frame));
        return fields;
    }

    /*
     * Use the whole supporting surface, including the region beyond the
     * tool face trim. A bounded chart is retained for true tensor patches.
     */
    const auto& [source, face] = std::get<SplitFaceTool>(tool);
    if (!source || face >= source.Counts().faces_) {
        return {};
    }
    field.kind_       = FieldKind::FACE;
    const auto& shell = source.Shell();
    if (const auto& g = shell.geometry_) {
        const auto& support = g->surfaces_[face];
        const auto* axis    = support.LinearSupport();
        auto        surface = axis ? Surface::Axial(*axis) : support;
        if (!surface) {
            return {};
        }
        field.patches_.emplace_back(std::move(surface), g->reversed_[face]);
    } else {
        const auto plane = BodyQuery(source).FacePlane(face);
        if (!plane) {
            return {};
        }
        field.patches_.emplace_back(Surface::Plane(*plane));
    }
    return fields;
}

}

/**
 * @brief Locates each face witness once and compares it to every field in tool order.
 * @param faces Native indices in request order.
 * @param tool Tool whose fields already partition the selected faces.
 * @return Unknown entries for unresolved witnesses, tangencies and on-tool faces.
 */
std::optional<PieceSides> BodyQuery::SplitPieceSides(
    std::span<const std::size_t> faces,
    const SplitTool&             tool) const {
    if (!index_) {
        return {};
    }
    const auto fields = Fields(index_->body_, tool);
    if (!fields) {
        return {};
    }
    PieceSides result;
    result.fields_.reserve(fields->size());
    for (const auto& field : *fields) {
        result.fields_.push_back(field.kind_);
    }
    const double tolerance = std::max(1.e-9, index_->PickSize() * 1.e-6);

    /*
     * A row stays unresolved without a witness. Only a strictly closer
     * patch can replace the current one, preserving segment order at ties.
     */
    result.sides_.reserve(faces.size());
    for (auto face : faces) {
        auto&      row   = result.sides_.emplace_back(fields->size());
        const auto point = FaceInternalPoint(face);
        if (!point) {
            continue;
        }
        for (std::size_t i = 0; i < fields->size(); ++i) {
            const auto& field = (*fields)[i];
            if (!field.ahead_) {
                continue;
            }
            double distance = std::numeric_limits<double>::infinity(), side = 0.;
            for (const auto& patch : field.patches_) {
                const auto hit = patch.Measure(*point);
                if (hit && hit->x < distance) {
                    distance = hit->x;
                    side     = hit->y;
                }
            }
            if (std::isfinite(side) && std::abs(side) > tolerance) {
                row[i] = (side > 0.) == *field.ahead_;
            }
        }
    }
    return result;
}

}
