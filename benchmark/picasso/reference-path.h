/**
 * @file reference-path.h
 * @brief Translate the public path stream for independent CPU comparisons.
 */

#ifndef BENCHMARK_PICASSO_REFERENCE_PATH_H
#define BENCHMARK_PICASSO_REFERENCE_PATH_H

#include "components/picasso/picasso.h"
#include "include/core/SkPathBuilder.h"

#if defined(XOS_COMPARE_CAIRO)
#include <cairo/cairo.h>
#endif

namespace XOS::Picasso::Benchmark {

/**
 * @brief Build the independent reference directly from the public input stream.
 * @param path Test input.
 * @param rule Operand fill.
 * @return Reference operand.
 */
inline SkPath Reference(const Path& path, FillRule rule) {
    SkPathBuilder builder(
        rule == FillRule::EVEN_ODD ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding);
    for (auto& c : path.Commands()) {
        const auto p = [&](size_t i) {
            return SkPoint{float(c.points_[i].x_), float(c.points_[i].y_)};
        };
        switch (c.verb_) {
        case PathVerb::MOVE:      builder.moveTo(p(0)); break;
        case PathVerb::LINE:      builder.lineTo(p(0)); break;
        case PathVerb::QUADRATIC: builder.quadTo(p(0), p(1)); break;
        case PathVerb::CUBIC:     builder.cubicTo(p(0), p(1), p(2)); break;
        case PathVerb::CLOSE:     builder.close(); break;
        }
    }
    return builder.detach();
}

#if defined(XOS_COMPARE_CAIRO)
/**
 * @brief Record the same absolute geometry on a Cairo context.
 * @param cr Caller-owned image context.
 * @param path Native command stream.
 */
inline void Record(cairo_t* cr, const Path& path) {
    cairo_set_fill_rule(
        cr,
        path.ResolveFillRule() == FillRule::EVEN_ODD ? CAIRO_FILL_RULE_EVEN_ODD
                                                     : CAIRO_FILL_RULE_WINDING);
    Point current{}, start{};
    for (const auto& command : path.Commands()) {
        const auto [a, b, c] = command.CubicPoints(current);
        switch (command.verb_) {
        case PathVerb::MOVE:
            current = start = a;
            cairo_move_to(cr, a.x_, a.y_);
            break;
        case PathVerb::LINE:
            current = a;
            cairo_line_to(cr, a.x_, a.y_);
            break;
        case PathVerb::QUADRATIC:
        case PathVerb::CUBIC:
            current = c;
            cairo_curve_to(cr, a.x_, a.y_, b.x_, b.y_, c.x_, c.y_);
            break;
        case PathVerb::CLOSE:
            current = start;
            cairo_close_path(cr);
            break;
        }
    }
}

#endif

}

#endif
