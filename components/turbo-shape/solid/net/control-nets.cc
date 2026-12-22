/**
 * @file control-nets.cc
 * @brief Reads control nets and collects coincident seams and poles.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "control-nets.h"
#include "diagnostics.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/topo/ball-form.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
/**
 * @brief Detects translated end knot sequences independently of geometric closure.
 * @param basis Validated knot vector.
 * @return True when the periodic extension matches to rounding.
 */
bool Periodic(const Basis& basis) noexcept {
    const auto   knots  = basis.Knots();
    const auto   degree = basis.Degree();
    const auto   stride = basis.Count() - degree;
    const auto   range  = basis.Range();
    const double period = range.y - range.x;
    if (!stride || !(knots.front() < range.x && period > 0.)) {
        return false;
    }
    const double scale = std::max(std::abs(knots.front()), std::abs(knots.back()));
    const double slack = 8. * std::numeric_limits<double>::epsilon() * (scale + period);
    for (std::size_t i = 0; i <= 2 * degree; ++i) {
        if (!(std::abs(knots[i + stride] - knots[i] - period) <= slack)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Unites complete seam twins and collapsed boundary lines in lexicographic order.
 * @param net Net with Euclidean controls in U-major order.
 * @param tolerance Coincidence distance in model units.
 */
void TieBoundaries(ControlNet& net, double tolerance) {
    const auto [nu, nv]           = net.count_;
    const auto               size = net.points_.size();
    std::vector<std::size_t> parent;
    const auto               root = [&](std::size_t i) {
        while (i != parent[i]) {
            parent[i] = parent[parent[i]];
            i         = parent[i];
        }
        return i;
    };
    const auto tie = [&](std::size_t a, std::size_t b) {
        if (parent.empty()) {
            parent.resize(size);
            std::iota(parent.begin(), parent.end(), std::size_t{});
        }
        a                      = root(a);
        b                      = root(b);
        parent[std::max(a, b)] = std::min(a, b);
    };
    const auto same = [&](std::size_t a, std::size_t b) {
        return glm::distance(net.points_[a], net.points_[b]) <= tolerance;
    };
    for (unsigned axis = 0; axis < 2; ++axis) {
        if (!net.clamped_[axis]) {
            continue;
        }
        const auto length = net.count_[1 - axis], step = axis ? nv : 1,
                   offset = axis ? nv - 1 : (nu - 1) * nv;
        bool closed       = true;
        for (std::size_t k = 0; k < length && closed; ++k) {
            closed = same(k * step, offset + k * step);
        }
        if (closed) {
            for (std::size_t k = 0; k < length; ++k) {
                tie(k * step, offset + k * step);
            }
        }
        for (const auto start : {std::size_t{}, offset}) {
            bool pole = true;
            for (std::size_t k = 1; k < length && pole; ++k) {
                pole = same(start, start + k * step);
            }
            if (pole) {
                for (std::size_t k = 1; k < length; ++k) {
                    tie(start, start + k * step);
                }
            }
        }
    }
    if (parent.empty()) {
        return;
    }
    std::vector<std::size_t> group(size, size);
    for (std::size_t i = 0; i < size; ++i) {
        const auto head = root(i);
        if (head != i) {
            group[head] = 0;
        }
    }
    for (std::size_t i = 0; i < size; ++i) {
        const auto head = parent[i];
        if (group[head] == size) {
            continue;
        }
        if (i == head) {
            group[head] = net.ties_.size();
            net.ties_.emplace_back();
        }
        net.ties_[group[head]].push_back({i / nv, i % nv});
    }
}

/**
 * @brief Creates an explicit read refusal.
 * @param status Reason the net cannot be read.
 * @return Empty net with matching read and edit statuses.
 */
ControlNet Refuse(NetStatus status) {
    ControlNet result;
    result.status_ = result.editable_ = status;
    return result;
}

/**
 * @brief Checks whether every trim follows an outer tensor side.
 * @param shell Validated source shell.
 * @param face Index of a tensor face.
 * @return True for an uncut natural rectangle, including collapsed sides.
 */
bool FullDomain(const Boundary& shell, std::size_t face) noexcept {
    const auto& data  = *shell.geometry_;
    const auto& patch = shell.faces_[face];
    if (patch.size_ != 1 || data.Band(face)) {
        return false;
    }
    const auto& loop = shell.loops_[patch.first_];
    for (std::size_t i = 0; i < loop.size_; ++i) {
        const auto index = loop.first_ + i;
        if (index >= data.sides_.size() || data.sides_[index] >= 4) {
            return false;
        }
    }
    return true;
}
}

/**
 * @brief Reads Euclidean points with the V index varying fastest.
 * @param surface Standalone support.
 * @param maxPoints Allocation limit in controls.
 * @param coincident Coincidence distance.
 * @return Independent net or an explicit refusal.
 */
ControlNet ControlNets::Read(const Surface& surface, std::size_t maxPoints, double coincident) {
    const auto* source = surface.ControlNet();
    if (!source) {
        return Refuse(NetStatus::NOT_SPLINE);
    }
    const auto& basis = source->basis_;
    const auto  nu = basis[0].Count(), nv = basis[1].Count();
    if (source->controls_.size() > maxPoints) {
        auto result   = Refuse(NetStatus::TOO_LARGE);
        result.count_ = {nu, nv};
        return result;
    }
    if (!(coincident >= 0. && std::isfinite(coincident))) {
        return Refuse(NetStatus::UNREADABLE);
    }
    ControlNet net;
    net.count_  = {nu, nv};
    net.status_ = net.editable_ = NetStatus::SUCCESS;
    for (unsigned axis = 0; axis < 2; ++axis) {
        const auto& space = basis[axis];
        const auto  k     = space.Knots();
        const auto  range = space.Range();
        net.degree_[axis] = space.Degree();
        net.knots_[axis].assign(k.begin(), k.end());
        net.domain_[axis]   = range;
        net.clamped_[axis]  = k.front() == range.x && k.back() == range.y;
        net.periodic_[axis] = Periodic(space);
    }
    if (net.periodic_[0] || net.periodic_[1]) {
        net.editable_ = NetStatus::PERIODIC;
    } else if (!net.clamped_[0] || !net.clamped_[1]) {
        net.editable_ = NetStatus::UNCLAMPED;
    }
    net.rational_ =
        std::ranges::any_of(source->controls_, [](const glm::dvec4& h) { return h.w != 1.; });
    net.points_.reserve(source->controls_.size());
    if (net.rational_) {
        net.weights_.reserve(source->controls_.size());
    }
    for (std::size_t u = 0; u < nu; ++u) {
        for (std::size_t v = 0; v < nv; ++v) {
            const auto& h = source->controls_[u + nu * v];
            if (h.w == 0. || !std::isfinite(1. / h.w)) {
                return Refuse(NetStatus::UNREADABLE);
            }
            const glm::dvec3 point(h.x / h.w, h.y / h.w, h.z / h.w);
            if (!Detail::Finite(point) || !Detail::Finite(glm::dvec3(h) * (1. / h.w))) {
                return Refuse(NetStatus::UNREADABLE);
            }
            net.points_.push_back(point);
            if (net.rational_) {
                net.weights_.push_back(h.w);
            }
        }
    }
    TieBoundaries(net, coincident);
    return net;
}

/**
 * @brief Resolves the original support of a snapshot face without converting analytic geometry.
 * @param body Immutable source.
 * @param face Record index.
 * @param maxPoints Allocation limit.
 * @param coincident Coincidence distance.
 * @return Net and orientation or a read refusal.
 */
ControlNet
ControlNets::FaceNet(const Body& body, std::size_t face, std::size_t maxPoints, double coincident) {
    if (!body) {
        return Refuse(NetStatus::NO_RECORD);
    }
    const auto& shell = body.Shell();
    if (face >= shell.faces_.size()) {
        return Refuse(NetStatus::NO_FACE);
    }
    if (!shell.geometry_) {
        return Refuse(NetStatus::NOT_SPLINE);
    }
    const auto& data = *shell.geometry_;
    /*
     * An analytic label with a companion spline is not an independent
     * editable spline face in the SolidCore record.
     */
    if (data.ball_ && data.ball_->Support()) {
        return Refuse(NetStatus::NOT_SPLINE);
    }
    auto result = Read(data.surfaces_[face], maxPoints, coincident);
    if (result) {
        result.same_sense_ = !data.reversed_[face];
        result.trimmed_    = !FullDomain(shell, face);
        if (result.trimmed_) {
            result.editable_ = NetStatus::TRIMMED;
        }
    }
    return result;
}

/**
 * @brief Inspects a standalone surface in its own parameters.
 * @param surface Source support.
 * @param tolerance Knot removal tolerance.
 * @param maxPoints Read budget.
 * @param coincident Distance for seam ties and poles.
 * @return Net and findings or the read refusal.
 */
NetCheck ControlNets::Check(
    const Surface& surface,
    double         tolerance,
    std::size_t    maxPoints,
    double         coincident) {
    NetCheck check;
    check.net_ = Read(surface, maxPoints, coincident);
    if (check.net_) {
        Detail::InspectNet(surface, coincident, tolerance, check);
    }
    return check;
}

/**
 * @brief Inspects the immutable support and retains its face restrictions.
 * @param body Source snapshot.
 * @param face Face index.
 * @param tolerance Knot removal tolerance.
 * @param maxPoints Read budget.
 * @param coincident Distance for seam ties and poles.
 * @return Net and findings or the read refusal.
 */
NetCheck ControlNets::CheckNet(
    const Body& body,
    std::size_t face,
    double      tolerance,
    std::size_t maxPoints,
    double      coincident) {
    NetCheck check;
    check.net_ = FaceNet(body, face, maxPoints, coincident);
    if (check.net_) {
        Detail::InspectNet(body.Shell().geometry_->surfaces_[face], coincident, tolerance, check);
    }
    return check;
}

}
