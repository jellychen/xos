/**
 * @file outline-stretch.cc
 * @brief Locates changes in incident face orientation along snapshot edges.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "outline-stretch.h"

#include "body-query.h"
#include "face-index.h"

#include <algorithm>
#include <cmath>

#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Finds edge intervals separating front-facing and back-facing incident surfaces.
 * @param view Unit direction toward the viewer.
 * @param size Positive model scale used for edge-on probes and endpoint filtering.
 * @return Ordered intervals before occlusion, or no value on invalid input or evaluation failure.
 */
std::optional<std::vector<OutlineStretch>> BodyQuery::OutlineStretches(glm::dvec3 view, double size)
    const {
    if (!index_ ||
        !(std::abs(glm::length(view) - 1.) <= 1.e-9 && size > 0. && std::isfinite(size))) {
        return {};
    }
    const auto&                 body  = index_->body_;
    const auto&                 shell = body.Shell();
    const auto&                 g     = shell.geometry_;
    const auto                  step  = size * 1.e-5;
    std::vector<OutlineStretch> result;
    for (std::size_t e = 0; e < shell.edges_.size(); ++e) {
        const auto faces = body.EdgeFaces(e);
        if (!faces) {
            return {};
        }
        /* Half-turn and ball charts split one periodic support into several faces. */
        if (faces->x == faces->y || (g && g->ball_) ||
            (index_->round_ && !index_->PeriodicRound() && faces->x >= 2 && faces->y >= 2 &&
             faces->x / 2 == faces->y / 2)) {
            continue;
        }
        const auto range = EdgeInterval(e);
        if (!range) {
            return {};
        }
        const auto tol    = g && e < g->tolerances_.size() ? g->tolerances_[e] : 0.;
        const auto accept = 4. * std::max(tol, 1.e-7) + size * 1.e-7;
        const auto state  = [&](double t) -> std::optional<bool> {
            const auto sample = EdgeAt(e, t);
            if (!sample) {
                return {};
            }
            const auto& [point, along] = *sample;
            const auto front           = [&](std::size_t f) -> std::optional<bool> {
                const auto uv = FaceUV(f, point, accept);
                if (!uv) {
                    return {};
                }
                const auto normal = FaceNormal(f, *uv);
                if (!normal) {
                    return {};
                }
                auto facing = glm::dot(*normal, view);
                if (std::abs(facing) <= 1.e-6) {
                    /* A grazing wall can lean into the view on either side of its edge. */
                    const auto lateral = glm::cross(*normal, along);
                    const auto length  = glm::length(lateral);
                    if (!(length > 0. && std::isfinite(length))) {
                        return false;
                    }
                    const auto across = lateral / length;
                    for (double side : {step, -step}) {
                        const auto at = FaceUV(f, point + across * side, accept + .1 * step);
                        if (!at) {
                            continue;
                        }
                        const auto n = FaceNormal(f, *at);
                        if (!n) {
                            continue;
                        }
                        const auto lean = glm::dot(*n, view);
                        if (std::abs(lean) > std::abs(facing)) {
                            facing = lean;
                        }
                    }
                }
                return facing > 1.e-9;
            };
            const auto a = front(faces->x), b = front(faces->y);
            if (!a || !b) {
                return {};
            }
            return *a != *b;
        };
        const auto begin = range->x, end = range->y, span = end - begin;
        const auto emit = [&](double a, double b) {
            if (a - begin <= span * 1.e-5) {
                a = begin;
            }
            if (end - b <= span * 1.e-5) {
                b = end;
            }
            const bool whole = a == begin && b == end;
            const auto p = EdgeAt(e, a), q = EdgeAt(e, b);
            if (!p || !q) {
                return false;
            }
            if (whole || b - a >= span * 1.e-6 ||
                glm::distance(p->first, q->first) > size * 1.e-9) {
                result.push_back({
                    e, {       a,        b},
                     {p->first, q->first},
                     whole
                });
            }
            return true;
        };
        auto previous = state(begin);
        if (!previous) {
            return {};
        }
        double start = begin, left = begin;
        for (unsigned i = 1; i <= 32; ++i) {
            const auto right   = i == 32 ? end : begin + span * double(i) / 32.;
            const auto current = state(right);
            if (!current) {
                return {};
            }
            if (*current != *previous) {
                auto lo = left, hi = right;
                for (unsigned j = 0; j < 60; ++j) {
                    const auto mid = .5 * (lo + hi);
                    if (mid == lo || mid == hi) {
                        break;
                    }
                    const auto probe = state(mid);
                    if (!probe) {
                        return {};
                    }
                    if (*probe == *previous) {
                        lo = mid;
                    } else {
                        hi = mid;
                    }
                }
                const auto split = .5 * (lo + hi);
                if (*current) {
                    start = split;
                } else if (!emit(start, split)) {
                    return {};
                }
            }
            left     = right;
            previous = current;
        }
        if (*previous && !emit(start, end)) {
            return {};
        }
    }
    return result;
}

}
