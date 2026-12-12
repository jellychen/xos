/**
 * @file solve.cc
 * @brief Construct and classify the joint contour graph for public set operations.
 */

#include "../path-operation.h"
#include "convert.h"
#include "graph/add-intersections.h"
#include "graph/coincidence.h"
#include "graph/contour.h"
#include "graph/junction.h"
#include "graph/path-writer.h"

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Append one operand to the graph, starting at the last used contour.
 * @param source Original path.
 * @param rule Resolved fill convention.
 * @param second Whether edges belong to the second operand.
 * @param state Shared operation arena.
 * @param tail Last contour, updated on successful insertion.
 * @return False when splitting produced invalid geometry.
 */
bool InsertContours(
    const Path&        source,
    FillRule           rule,
    bool               second,
    GraphGlobalState&  state,
    GraphContourHead*& tail);

/**
 * @brief Trace selected faces after all intersections have been classified.
 * @param contourList Sorted contour list.
 * @param op Requested set operation.
 * @param xorMask Winding or parity mask.
 * @param xorOpMask Winding or parity mask for the other path.
 * @param writer Boundary sink.
 * @return Whether every contour could be walked.
 */
bool WalkPair(
    GraphContourHead*  contourList,
    ContourPathOp      op,
    int                xorMask,
    int                xorOpMask,
    ContourPathWriter* writer);

/**
 * @brief Trace the boundary separating zero and nonzero winding regions.
 * @param contourList Sorted chain of contours for this operation.
 * @param writer Receives oriented output contours.
 * @return False if the selected boundary cannot be reconstructed.
 * @throws std::bad_alloc If scratch or command storage cannot grow.
 */
bool WalkWinding(GraphContourHead* contourList, ContourPathWriter* writer);

/**
 * @brief Trace boundary changes using only crossing parity.
 * @param contourList Sorted chain of contours for this operation.
 * @param writer Receives oriented output contours.
 * @return False if the selected boundary cannot be reconstructed.
 * @throws std::bad_alloc If scratch or command storage cannot grow.
 */
bool WalkParity(GraphContourHead* contourList, ContourPathWriter* writer);

namespace {
/**
 * @brief Compute the row of the winding truth table for one operand.
 * @param rule Concrete fill rule.
 * @return All bits for winding, low bit for parity.
 */
int CrossingMask(FillRule rule) noexcept {
    return rule == FillRule::EVEN_ODD ? EVEN_ODD_FILL_MASK : WINDING_FILL_MASK;
}

/**
 * @brief Return an empty even-odd contour set distinct from a failed operation.
 * @return Successful empty geometry.
 */
ContourPath EmptyResult() {
    ContourPath result;
    result.fill_ = ContourPathFillType::EVEN_ODD;
    return result;
}

/**
 * @brief Detect a non-collinear turn in a convex single contour.
 * @param source Normalized path.
 * @return True for zero-area point and line contours.
 */
bool IsFlat(const ContourPath& source) {
    ContourReader it(source, true);
    FloatPoint    previous{}, direction{};
    while (auto record = it.Next()) {
        auto points = record->points_;
        if (record->verb_ == ContourPathVerb::MOVE) {
            previous  = points.front();
            direction = {};
            continue;
        }
        for (auto p = points.rbegin(); p != points.rend(); ++p) {
            if (*p == previous) {
                continue;
            }
            auto step = *p - previous;
            if (direction.Cross(step) != 0) {
                return false;
            }
            previous  = *p;
            direction = step;
        }
    }
    return true;
}

/**
 * @brief Recognize ordinary rectangle commands without allocating a normalized path.
 * @param source Path in Picasso coordinates.
 * @param bounds Receives the rectangle in binary32.
 * @return True when the contour matches the reference rectangle convention.
 */
bool Rectangle(const Path& source, FloatRect& bounds) {
    const auto commands = source.Commands();
    if (commands.size() < 4) {
        return false;
    }
    if (commands.size() == 5 && commands[0].verb_ == PathVerb::MOVE &&
        commands[4].verb_ == PathVerb::CLOSE && commands[1].verb_ == PathVerb::LINE &&
        commands[2].verb_ == PathVerb::LINE && commands[3].verb_ == PathVerb::LINE) {
        auto point = [&](int i) {
            const auto p = commands[i].points_[0];
            return FloatPoint{float(p.x_), float(p.y_)};
        };
        auto a = point(0), b = point(1), c = point(2), d = point(3);
        if (a.x_ != c.x_ && a.y_ != c.y_ && b == FloatPoint{c.x_, a.y_} &&
            d == FloatPoint{a.x_, c.y_}) {
            bounds = {
                std::min(a.x_, c.x_),
                std::min(a.y_, c.y_),
                std::max(a.x_, c.x_),
                std::max(a.y_, c.y_)};
            return true;
        }
    }
    for (auto& c : commands) {
        if (c.IsCurve()) {
            return false;
        }
    }
    return Convert(source, FillRule::WINDING).IsRect(&bounds);
}
}

/**
 * @brief Classify two path interiors or simplify one operand when the other is empty.
 * @param a First path.
 * @param b Second path.
 * @param op Operation, with reverse difference already exchanged.
 * @param left First concrete fill convention.
 * @param right Second concrete fill convention.
 * @return Curve stream or no value if traversal failed.
 * @throws std::bad_alloc On graph allocation failure.
 */
std::optional<ContourPath>
Solve(const Path& a, const Path& b, ContourPathOp op, FillRule left, FillRule right) {
    const Path* first  = &a;
    const Path* second = &b;
    if (a.Commands().empty() || b.Commands().empty()) {
        if (op == INTERSECT_OP || (op == DIFFERENCE_OP && a.Commands().empty())) {
            return EmptyResult();
        }
        if (a.Commands().empty()) {
            first = &b;
            left  = right;
        }
        second     = nullptr;
        auto input = Convert(*first, left);
        if (input.IsConvex()) {
            if (IsFlat(input)) {
                return EmptyResult();
            }
            input.fill_ = ContourPathFillType::EVEN_ODD;
            return input;
        }
    }
    if (first->Commands().size() + (second ? second->Commands().size() : 0) > 4096) {
        return std::nullopt;
    }
    LocalArena<4096> memory;
    GraphContourHead root;
    auto*            tail = &root;
    GraphGlobalState state(&root, &memory);
    GraphCoincidence coincident(&state);
    if (!InsertContours(*first, left, false, state, tail)) {
        return {};
    }
    if (second && !InsertContours(*second, right, true, state, tail)) {
        return {};
    }

    /*
     * Limit the same arrangement size as the native solver before allocating
     * intersection records for a quadratic number of coincident segments.
     */
    size_t edges = 0;
    for (const GraphContour* item = &root; item; item = item->Next()) {
        edges += item->Count();
        if (edges > 1024) {
            return std::nullopt;
        }
    }
    auto* head = &root;
    if (!SortContourList(
            &head, second && left == FillRule::EVEN_ODD, second && right == FillRule::EVEN_ODD)) {
        return EmptyResult();
    }

    /*
     * Sorting by top edge permits early termination. Include the diagonal of
     * this triangular pair matrix to detect self-intersections.
     */
    for (GraphContour* current = head; current; current = current->Next()) {
        for (auto* other = current; other; other = other->Next()) {
            if (!AddIntersectTs(current, other, &coincident)) {
                break;
            }
        }
    }
    if (!HandleCoincidence(head, &coincident)) {
        return {};
    }
    ContourPathWriter output(ContourPathFillType::EVEN_ODD);
    const bool ok = second ? WalkPair(head, op, CrossingMask(left), CrossingMask(right), &output)
                    : left == FillRule::EVEN_ODD ? WalkParity(head, &output)
                                                 : WalkWinding(head, &output);
    if (!ok) {
        return {};
    }
    output.Assemble();
    return output.NativePath();
}

/**
 * @brief Intersect axis-aligned rectangles in the same precision as the general graph.
 * @param first Left operand.
 * @param second Right operand.
 * @return A normalized path, or no value when either contour needs the graph.
 */
std::optional<Path> IntersectBoxes(const Path& first, const Path& second) {
    FloatRect a, b;
    if (!Rectangle(first, a) || !Rectangle(second, b)) {
        return {};
    }
    Path result;
    result.SetFillRule(FillRule::EVEN_ODD);
    if (a.Intersect(b)) {
        result.AddRectangle(
            {a.left_, a.top_}, double(a.right_) - a.left_, double(a.bottom_) - a.top_);
    }
    return result;
}
}
