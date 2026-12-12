/**
 * @file insert-contours.cc
 * @brief Stream Picasso commands directly into the curve intersection graph.
 */

#include "../path.h"
#include "curve/cubic.h"
#include "curve/reduce-order.h"
#include "graph/contour.h"

namespace XOS::Picasso::Detail::Boolean {
namespace {
/**
 * @brief Canonicalize values too close to zero to support stable angular sorting.
 * @param p Rounded binary32 position.
 * @return Coordinate with small components snapped to zero.
 */
FloatPoint Canonical(FloatPoint p) noexcept {
    return {
        std::abs(p.x_) < kFltEpsilonOrderableErr ? 0.f : p.x_,
        std::abs(p.y_) < kFltEpsilonOrderableErr ? 0.f : p.y_};
}

/**
 * @brief Reduce a subcurve to its lowest usable degree and canonicalize its controls.
 * @param points Original or reduced controls.
 * @param cubic Whether to reduce a cubic or quadratic segment.
 * @return Reduced degree or move for an unusable interval.
 */
ContourPath::Verb Reduce(FloatPoint* points, bool cubic) {
    FloatPoint reduced[4];
    auto kind = cubic ? ReduceOrder::Cubic(points, reduced) : ReduceOrder::Quad(points, reduced);
    if (kind == ContourPath::MOVE_VERB) {
        return kind;
    }
    if (kind != (cubic ? ContourPath::CUBIC_VERB : ContourPath::QUAD_VERB)) {
        std::copy_n(reduced, GraphVerbToPoints(kind) + 1, points);
    }
    for (int i = 0; i <= GraphVerbToPoints(kind); ++i) {
        points[i] = Canonical(points[i]);
    }
    return kind == ContourPath::LINE_VERB && DoublePoint::ApproximatelyEqual(points[0], points[1])
               ? ContourPath::MOVE_VERB
               : kind;
}

/**
 * @brief Split at loops and changes of curvature before inserting a cubic.
 * @param sink Contour that retains copied controls.
 * @param points Four cubic controls.
 * @return Whether all nondegenerate intervals were recoverable.
 */
bool EmitCubic(GraphContourBuilder& sink, FloatPoint* points) {
    float     cuts[3];
    const int n = DCubic::ComplexBreak(points, cuts);
    if (n == 0) {
        sink.AddCurve(ContourPath::CUBIC_VERB, points);
        return true;
    }
    std::sort(cuts, cuts + n);
    FloatPoint        source[4][4], pieces[4][4];
    ContourPath::Verb kinds[4];
    for (int i = 0; i <= n; ++i) {
        const auto part = DCubic::SubDivide(points, i ? cuts[i - 1] : 0, i < n ? cuts[i] : 1);
        if (!part.ToFloatPoints(source[i])) {
            return false;
        }
        std::copy_n(source[i], 4, pieces[i]);
        kinds[i] = Reduce(pieces[i], true);
        if (kinds[i] == ContourPath::CUBIC_VERB) {
            std::copy_n(pieces[i], 4, source[i]);
        }
    }

    /*
     * A collapsed interval still anchors its live neighbours. Extend both sides
     * to its endpoints before deciding whether their degree can be reduced.
     */
    for (int i = 0; i <= n; ++i) {
        if (kinds[i] == ContourPath::MOVE_VERB) {
            continue;
        }
        int first = i, last = i;
        while (first && kinds[first - 1] == ContourPath::MOVE_VERB) {
            --first;
        }
        while (last < n && kinds[last + 1] == ContourPath::MOVE_VERB) {
            ++last;
        }
        if (first != i || last != i) {
            std::copy_n(source[i], 4, pieces[i]);
            pieces[i][0] = source[first][0];
            pieces[i][3] = source[last][3];
            kinds[i]     = Reduce(pieces[i], true);
            if (kinds[i] == ContourPath::MOVE_VERB) {
                return false;
            }
        }
        sink.AddCurve(kinds[i], pieces[i]);
    }
    return true;
}

/**
 * @brief Split reversing quadratic tangents if both halves have usable extent.
 * @param sink Retaining graph builder.
 * @param points Quadratic controls.
 * @return False for nonfinite subdivision results.
 */
bool EmitQuadratic(GraphContourBuilder& sink, FloatPoint* points) {
    FloatPoint split[5];
    if ((points[1] - points[0]).Dot(points[2] - points[1]) < 0 &&
        ChopQuadAtMaxCurvature(points, split) == 2) {
        for (auto& p : split) {
            if (!p.IsFinite()) {
                return false;
            }
            p = Canonical(p);
        }
        FloatPoint left[3]{split[0], split[1], split[2]}, right[3]{split[2], split[3], split[4]};
        auto       a = Reduce(left, false), b = Reduce(right, false);
        if (a != ContourPath::MOVE_VERB && b != ContourPath::MOVE_VERB) {
            sink.AddCurve(a, left);
            sink.AddCurve(b, right);
            return true;
        }
    }
    sink.AddCurve(ContourPath::QUAD_VERB, points);
    return true;
}
}

/**
 * @brief Normalize and close contours with a one-segment lookbehind.
 * @param source Input geometry in path coordinates.
 * @param rule Resolved fill convention.
 * @param second Whether edges belong to the second operand.
 * @param state Graph lifetime and allocation context.
 * @param tail Last populated contour for constant-time append.
 * @return False when an intersection candidate cannot be represented.
 */
bool InsertContours(
    const Path&        source,
    FillRule           rule,
    bool               second,
    GraphGlobalState&  state,
    GraphContourHead*& tail) {
    GraphContourBuilder sink(tail);
    FloatPoint          origin{}, current{}, pending[4]{};
    auto                kind    = ContourPath::MOVE_VERB;
    bool                started = false;
    auto                emit    = [&]() {
        if (kind == ContourPath::MOVE_VERB) {
            return true;
        }
        if (!started) {
            if (tail->Count()) {
                auto* node = state.Allocator()->Make<GraphContourHead>();
                tail->SetNext(node);
                tail = node;
            }
            tail->Init(&state, second, rule == FillRule::EVEN_ODD);
            sink.SetContour(tail);
            started = true;
        }
        switch (kind) {
        case ContourPath::LINE_VERB:  sink.AddLine(pending); return true;
        case ContourPath::QUAD_VERB:  return EmitQuadratic(sink, pending);
        case ContourPath::CUBIC_VERB: return EmitCubic(sink, pending);
        default:                      return false;
        }
    };
    auto finish = [&]() {
        if (kind == ContourPath::MOVE_VERB) {
            return true;
        }
        const bool snap = DoublePoint::ApproximatelyEqual(current, origin);
        if (snap) {
            pending[GraphVerbToPoints(kind)] = origin;
        }
        if (!(snap && kind == ContourPath::LINE_VERB && pending[0] == origin) && !emit()) {
            return false;
        }
        if (!snap) {
            FloatPoint closing[]{current, origin};
            sink.AddLine(closing);
        }
        sink.Flush();
        if (started && tail->Count()) {
            tail->Complete();
        }
        started = false;
        current = origin;
        kind    = ContourPath::MOVE_VERB;
        return true;
    };
    for (const auto& command : source.Commands()) {
        auto read = [&](size_t i) {
            auto p = command.points_[i];
            return Canonical({float(p.x_), float(p.y_)});
        };
        if (command.verb_ == PathVerb::MOVE || command.verb_ == PathVerb::CLOSE) {
            if (!finish()) {
                return false;
            }
            if (command.verb_ == PathVerb::MOVE) {
                origin = current = read(0);
            }
            continue;
        }
        FloatPoint candidate[4]{current, read(0)};
        auto       next = ContourPath::LINE_VERB;
        if (command.verb_ == PathVerb::CUBIC) {
            candidate[2] = read(1);
            candidate[3] = read(2);
            next         = ReduceOrder::Cubic(candidate, candidate);
            if (next == ContourPath::MOVE_VERB) {
                continue;
            }
        } else if (command.verb_ == PathVerb::QUADRATIC) {
            candidate[2] = read(1);
            next         = ReduceOrder::Quad(candidate, candidate);
            if (next == ContourPath::MOVE_VERB) {
                continue;
            }
        } else if (DoublePoint::ApproximatelyEqual(current, candidate[1])) {
            if (kind == ContourPath::CUBIC_VERB || kind == ContourPath::QUAD_VERB) {
                pending[GraphVerbToPoints(kind)] = current = candidate[1];
            }
            continue;
        }
        if (!emit()) {
            return false;
        }
        std::copy_n(candidate, 4, pending);
        kind    = next;
        current = pending[GraphVerbToPoints(kind)];
    }
    return finish();
}
}
