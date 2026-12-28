/**
 * @file held-body.cc
 * @brief Implements native record exchange and geometry budget accounting.
 * @details C++20 adaptation of SolidCore held geometry. See solid/NOTICE.
 */

#include "held-body.h"
#include "proof-definition.h"

#include "solid/query/roll-chart.h"
#include "solid/blend/variable-chart.h"
#include "solid/topo/ball-form.h"
#include "solid/topo/periodic-turn.h"
#include "solid/topo/trim-band.h"

#include <algorithm>
#include <limits>

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Saturates additions when multiple handles refer to large shared allocations.
 * @param bytes Running byte budget.
 * @param count Number of payload entries.
 * @param width Bytes per entry.
 */
void Charge(std::size_t& bytes, std::size_t count, std::size_t width) noexcept {
    constexpr auto maximum = std::numeric_limits<std::size_t>::max();
    bytes                  = count > (maximum - bytes) / width ? maximum : bytes + count * width;
}

/**
 * @brief Adds the external arrays of a three-dimensional curve.
 * @param bytes Running byte budget.
 * @param curve Stored homogeneous curve.
 */
void ChargeCurve(std::size_t& bytes, const Curve& curve) noexcept {
    Charge(bytes, curve.Space().Knots().size(), sizeof(double));
    Charge(bytes, curve.Controls().size(), sizeof(glm::dvec4));
}

}

/**
 * @brief Copies the local incidence and expands default vertex tolerances.
 * @return Detached record with shared immutable supports.
 */
BodyRecord HeldBody::Export() const {
    const auto& shell = body_.Shell();
    return {
        shell,
        tolerances_ ? *tolerances_
                    : std::vector<double>(shell.vertices_.size(), UniformTolerance()),
        body_.placement_zone_};
}

/**
 * @brief Reads the record tolerance at a native vertex.
 * @param vertex Local id.
 * @return Absolute tolerance or no value past the last vertex.
 */
std::optional<double> HeldBody::VertexTolerance(std::size_t vertex) const noexcept {
    if (vertex >= body_.Shell().vertices_.size()) {
        return {};
    }
    return tolerances_ ? (*tolerances_)[vertex] : UniformTolerance();
}

/**
 * @brief Charges positions, supports, trim maps and spline arrays to the owning record.
 * @return Logical payload in bytes, excluding topology, acceleration caches and padding between
 * allocations.
 */
std::size_t HeldBody::GeometryBytes() const noexcept {
    const auto& shell = body_.Shell();
    std::size_t bytes = 0;
    Charge(bytes, shell.vertices_.size(), sizeof(glm::dvec3));
    if (tolerances_) {
        Charge(bytes, tolerances_->size(), sizeof(double));
    }
    if (shell.seams_) {
        Charge(bytes, 1, sizeof(Detail::PlanarSeams));
        Charge(bytes, shell.seams_->Corners().size(), sizeof(glm::dvec3));
        Charge(
            bytes, shell.seams_->parameters_.size(), sizeof(std::pair<std::uint32_t, glm::dvec2>));
        Charge(
            bytes, shell.seams_->lines_.size(), sizeof(std::pair<std::uint32_t, Detail::SeamLine>));
        Charge(bytes, shell.seams_->primary_.size(), sizeof(unsigned char));
        Charge(bytes, shell.seams_->zones_.size(), sizeof(std::pair<std::uint32_t, double>));
    }
    Charge(bytes, shell.faces_.size(), sizeof(PlaneForm));
    Charge(bytes, shell.uses_.size(), sizeof(glm::dvec2));
    if (!shell.geometry_) {
        return bytes;
    }

    const auto& g = *shell.geometry_;
    Charge(bytes, 1, sizeof(TrimGeometry));
    if (g.turn_) {
        Charge(bytes, 1, sizeof(Detail::PeriodicTurn));
        if (g.turn_->Charts()) {
            Charge(bytes, 1, HeldBody(g.turn_->Charts()).GeometryBytes());
        }
        Charge(bytes, g.turn_->Trims().size(), sizeof(Curve));
        for (const auto& trim : g.turn_->Trims()) {
            ChargeCurve(bytes, trim);
        }
    }
    Charge(bytes, g.ball_ ? 1 : 0, sizeof(Detail::BallForm));
    Charge(bytes, g.reversed_.size(), sizeof(unsigned char));
    Charge(bytes, g.sides_.size(), sizeof(unsigned char));
    Charge(bytes, g.transverse_.size(), sizeof(glm::dvec2));
    Charge(bytes, g.tolerances_.size(), sizeof(double));
    Charge(bytes, g.surfaces_.size(), sizeof(Surface) + sizeof(SurfaceForm));
    for (const auto& s : g.surfaces_) {
        if (const auto* definition = Detail::ProofDefinition::Find(s)) {
            Charge(bytes, 1, sizeof(Detail::ProofDefinition));
            if (const auto* base = definition->base_.ControlNet()) {
                Charge(bytes, 1, sizeof(SurfaceForm));
                Charge(bytes, base->controls_.size(), sizeof(glm::dvec4));
                for (const auto& axis : base->basis_) {
                    Charge(bytes, axis.Knots().size(), sizeof(double));
                }
            }
        }
        if (const auto* chart = Detail::VariableChart::Find(s)) {
            Charge(bytes, 1, sizeof(Detail::VariableChart) + sizeof(SurfaceForm));
            const auto& net = *chart->support_.ControlNet();
            Charge(bytes, net.controls_.size(), sizeof(glm::dvec4));
            for (const auto& axis : net.basis_) {
                Charge(bytes, axis.Knots().size(), sizeof(double));
            }
        }
        if (Detail::RollChart::Find(s)) {
            Charge(bytes, 1, sizeof(Detail::RollChart));
        }
        if (s.LinearSupport() && !std::holds_alternative<AxialForm>(*s.Form())) {
            Charge(bytes, 1, sizeof(AxialForm));
        }
        if (const auto* net = s.ControlNet()) {
            for (const auto& b : net->basis_) {
                Charge(bytes, b.Knots().size(), sizeof(double));
            }
            Charge(bytes, net->controls_.size(), sizeof(glm::dvec4));
        } else if (const auto* turn = std::get_if<Revolution>(s.Form())) {
            ChargeCurve(bytes, turn->profile_);
        }
    }

    Charge(bytes, g.curves_.size(), sizeof(std::optional<Curve>));
    for (const auto& c : g.curves_) {
        if (c) {
            ChargeCurve(bytes, *c);
        }
    }
    Charge(bytes, g.maps_.size(), sizeof(ParameterMap));
    for (const auto& map : g.maps_) {
        Charge(bytes, map.nodes_.size(), sizeof(glm::dvec2));
    }
    Charge(bytes, g.bands_.size(), sizeof(std::shared_ptr<const Detail::TrimBand>));
    for (const auto& band : g.bands_) {
        if (band) {
            Charge(bytes, 1, sizeof(Detail::TrimBand));
            for (const auto& rail : band->rails_) {
                if (rail) {
                    Charge(bytes, rail->Controls().size(), sizeof(glm::dvec2));
                }
            }
        }
    }
    return bytes;
}

/**
 * @brief Verifies all faces after resolving the requested ids.
 * @param faces Local face ids.
 * @return Complete native inspection or an invalid request.
 */
Inspection HeldBody::Check(std::span<const std::uint64_t> faces) const {
    const auto size = body_.Shell().faces_.size();
    if (std::ranges::any_of(faces, [size](auto id) { return id >= size; })) {
        return {};
    }
    return body_.Check();
}

}
