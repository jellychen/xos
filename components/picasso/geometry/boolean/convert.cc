/**
 * @file convert.cc
 * @brief PathOps input normalization and curve-preserving output.
 */

#include "convert.h"
#include "../path-operation.h"
#if defined(XOS_PICASSO_BOOLEAN_CACHE)
#include "result-cache.h"
#endif

namespace XOS::Picasso {
namespace Detail::Boolean {

/**
 * @brief Classify the arrangement and reconstruct the selected boundary.
 * @param a Left input path.
 * @param b Right input path.
 * @param op Set predicate applied to the two interior states.
 * @param left Resolved fill convention of the first operand.
 * @param right Resolved fill convention of the second operand.
 * @return Owned output contours or no value on graph failure.
 * @throws std::bad_alloc If scratch or command storage cannot grow.
 */
std::optional<ContourPath>
Solve(const Path& a, const Path& b, ContourPathOp op, FillRule left, FillRule right);

/**
 * @brief Compute the common area when both inputs describe axis-aligned rectangles.
 * @param first Left input path.
 * @param second Right input path.
 * @return An independent result, or no value if either input needs graph processing.
 * @throws std::bad_alloc If scratch or command storage cannot grow.
 */
std::optional<Path> IntersectBoxes(const Path& first, const Path& second);

/**
 * @brief Round commands to binary32 and restore implicit moves after closed contours.
 * @param path Shared path geometry.
 * @param rule Fill override or the path's preferred rule.
 * @return Normalized contour stream.
 * @throws std::bad_alloc If allocation fails.
 */
ContourPath Convert(const Path& path, FillRule rule) {
    ContourPathBuilder builder(ContourPathFillType::WINDING);
    ConvertInto(path, rule, builder);
    return builder.Detach();
}

/**
 * @brief Normalize the command stream into reusable storage without changing control order.
 * @param path Borrowed source contours.
 * @param rule Interior convention or the path default.
 * @param builder Destination whose previous verbs and controls are discarded.
 * @throws std::bad_alloc If the destination cannot grow.
 */
void ConvertInto(const Path& path, FillRule rule, ContourPathBuilder& builder) {
    builder.Reset();
    builder.fill_ = path.ResolveFillRule(rule) == FillRule::EVEN_ODD ? ContourPathFillType::EVEN_ODD
                                                                     : ContourPathFillType::WINDING;
    builder.verbs_.reserve(path.Commands().size());
    builder.pts_.reserve(path.Commands().size());
    FloatPoint start{};
    bool       closed = false;
    for (const auto& cmd : path.Commands()) {
        auto point = [&](int i) {
            return FloatPoint{float(cmd.points_[i].x_), float(cmd.points_[i].y_)};
        };
        if (closed && cmd.verb_ != PathVerb::MOVE) {
            builder.MoveTo(start);
        }
        closed = false;
        switch (cmd.verb_) {
        case PathVerb::MOVE:
            start = point(0);
            builder.MoveTo(start);
            break;
        case PathVerb::LINE:      builder.LineTo(point(0)); break;
        case PathVerb::QUADRATIC: builder.QuadTo(point(0), point(1)); break;
        case PathVerb::CUBIC:     builder.CubicTo(point(0), point(1), point(2)); break;
        case PathVerb::CLOSE:
            builder.Close();
            closed = true;
            break;
        }
    }
}
}

/**
 * @brief Run the m144 intersection graph and preserve its emitted contour order.
 * @param first First input path.
 * @param second Second input path.
 * @param operation Boolean operation.
 * @param firstRule First operand fill override.
 * @param secondRule Second operand fill override.
 * @return Exact result in Picasso's command vocabulary, or no value if topology failed.
 * @throws std::bad_alloc If geometry storage is exhausted.
 */
std::optional<Path> TryCombinePaths(
    const Path&   first,
    const Path&   second,
    PathOperation operation,
    FillRule      firstRule,
    FillRule      secondRule) {
    namespace Ops = Detail::Boolean;
    Ops::ContourPathOp op;
    switch (operation) {
    case PathOperation::UNION: op = Ops::UNION_OP; break;
    case PathOperation::INTERSECTION:
        if (auto result = Ops::IntersectBoxes(first, second)) {
            return result;
        }
        op = Ops::INTERSECT_OP;
        break;
    case PathOperation::DIFFERENCE: op = Ops::DIFFERENCE_OP; break;
    case PathOperation::REVERSE_DIFFERENCE:
        return TryCombinePaths(second, first, PathOperation::DIFFERENCE, secondRule, firstRule);
    case PathOperation::XOR: op = Ops::XOR_OP; break;
    default:                 return {};
    }
    const auto left  = first.ResolveFillRule(firstRule);
    const auto right = second.ResolveFillRule(secondRule);
    const auto solve = [&]() -> std::optional<Path> {
        auto result = Ops::Solve(first, second, op, left, right);
        if (!result) {
            return {};
        }
        Path path;
        path.ReserveCommands(result->verbs_.size());
        path.SetFillRule(
            result->fill_ == Ops::ContourPathFillType::EVEN_ODD ? FillRule::EVEN_ODD
                                                                : FillRule::WINDING);
        Ops::ContourReader iter(*result);
        while (auto rec = iter.Next()) {
            auto point = [&](size_t i) {
                auto p = rec->points_[i];
                return Point{p.x_, p.y_};
            };
            switch (rec->verb_) {
            case Ops::ContourPathVerb::MOVE:  path.MoveTo(point(0)); break;
            case Ops::ContourPathVerb::LINE:  path.LineTo(point(1)); break;
            case Ops::ContourPathVerb::QUAD:  path.QuadraticTo(point(1), point(2)); break;
            case Ops::ContourPathVerb::CUBIC: path.CubicTo(point(1), point(2), point(3)); break;
            case Ops::ContourPathVerb::CLOSE: path.Close(); break;
            case Ops::ContourPathVerb::CONIC: return {};
            }
        }
        return path;
    };
#if defined(XOS_PICASSO_BOOLEAN_CACHE)
    if (Ops::ResultCache::Eligible(first, second)) {
        thread_local Ops::ResultCache cache;
        return cache.Get(first, second, operation, left, right, solve);
    }
#endif
    return solve();
}
}
