/**
 * @file tests.cc
 * @brief Checks the public clipping API with analytic fixtures and reproducible random inputs.
 */

#include "components/clipper/clipper.h"
#include "components/clipper/overlay.h"
#include "components/clipper/sweep.h"

#include <future>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <numbers>
#include <random>
#include <string_view>

namespace {

using namespace XOS::Clipper;

/**
 * @brief Reports failures even in optimized builds.
 * @param passed Required invariant.
 * @param message Description of the case.
 * @throws std::runtime_error On failure.
 */
void Check(bool passed, const char* message) {
    if (!passed) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Checks boolean areas, holes, edge contacts and line clipping.
 * @throws std::runtime_error On a mismatch.
 */
void Smoke() {
    /*
     * The two rectangles overlap by five columns and seven rows.
     */
    const auto a = Rectangle(0, 0, 10, 10);
    const auto b = Rectangle(5, 3, 15, 12);
    Check(Area(Union(a, b)) == 155, "union");
    Check(Area(Intersect(a, b)) == 35, "intersection");
    Check(Area(Difference(a, b)) == 65, "difference");
    Check(Area(Xor(a, b)) == 120, "xor");
    Check(Area(Difference(a, Rectangle(2, 2, 8, 8))) == 64, "hole");
    Check(Area(Union(a, Rectangle(10, 0, 20, 10))) == 200, "shared edge");

    /*
     * The horizontal line should be truncated at the two vertical sides.
     */
    const Paths line{MakePath({-5, 5, 15, 5})};
    const Paths cropped{MakePath({0, 5, 10, 5})};
    Check(ClipLines(line, a) == cropped, "open line");

    /*
     * Both lobes of a crossing ring contribute positive output area.
     */
    const Paths bow{
        {{0, 0}, {10, 10}, {0, 10}, {10, 0}}
    };
    Check(Area(Union(bow)) == 50, "self intersection");
    Check(Area(Offset(a, 2)) == 196, "inflate");
    Check(Area(Offset(a, -2)) == 36, "shrink");
    Check(Area(Offset(a, 2, {.join_ = JoinType::BEVEL})) == 188, "bevel");
    Check(Area(Stroke(line, 4, EndType::BUTT)) == 80, "stroke");

    /*
     * Compare the per-vertex distance callback with a fixed outward offset.
     */
    const auto variable = [](std::span<const Point>, std::size_t) { return 2.0; };
    Check(Area(Offset(a, 0, {.distance_ = variable})) == 196, "variable offset");

    /*
     * This fixture also checks the seam, traversal order and winding.
     */
    const Paths exact{MakePath({10, 3, 15, 3, 15, 12, 5, 12, 5, 10, 0, 10, 0, 0, 10, 0})};
    Check(Union(a, b) == exact, "rectangle vertex order");
#ifdef XOS_CLIPPER_Z
    /*
     * Only newly constructed crossing vertices should get this payload.
     */
    const auto tag    = [](Point, Point, Point, Point, Point) -> std::int64_t { return 777; };
    const auto tagged = Intersect(a, b, {.tag_ = tag});
    Check(std::ranges::count(tagged.front(), 777, &Point::z_) == 2, "intersection tags");
#endif
}

/**
 * @brief Verifies shared-side events, ring starts and component order without normalization.
 * @throws std::runtime_error When a retained point or its traversal position changes.
 */
void Contacts() {
    /*
     * Both endpoints of a contained bottom run survive the union. Removing
     * collinear points should reduce the same boundary to four corners.
     */
    const auto  frame = Rectangle(0, 0, 12, 12);
    const auto  inner = Rectangle(3, 3, 9, 12);
    const Paths retained{MakePath({12, 12, 9, 12, 3, 12, 0, 12, 0, 0, 12, 0})};
    const Paths simple{MakePath({12, 12, 0, 12, 0, 0, 12, 0})};
    Check(Union(inner, frame) == retained, "contained shared side");
    Check(Union(inner, frame, {.preserve_collinear_ = false}) == simple, "merged straight side");
    Check(Union(Rectangle(0, 3, 12, 12), frame) == simple, "matching vertical sides");

    /*
     * Horizontal contact has no interior. Union and XOR both splice the two rings,
     * whereas intersection and subtraction retain no cut in the subject.
     */
    const auto  lower = Rectangle(-6, 12, 5, 17);
    const Paths joined{MakePath({5, 17, -6, 17, -6, 12, 0, 12, 0, 0, 12, 0, 12, 12, 5, 12})};
    Check(Union(lower, frame) == joined && Xor(lower, frame) == joined, "horizontal contact order");
    Check(Intersect(frame, lower).empty() && Difference(frame, lower) == simple, "zero overlap");

    /*
     * A vertical splice on the upper edge must retain the shared starting point.
     */
    const Paths across{MakePath({0, 0, 12, 0, 12, 12, 0, 12, -6, 12, -6, 0})};
    Check(Union(Rectangle(-6, 0, 0, 12), frame) == across, "vertical contact order");
    const auto  partial = Rectangle(-6, 0, 5, 17);
    const Paths remainder{MakePath({0, 0, 0, 12, 5, 12, 5, 17, -6, 17, -6, 0})};
    Check(Difference(partial, frame) == remainder, "difference closing event");

    /*
     * Reverse the inputs independently from the output policy. Components at the
     * same height must remain in the same order when only the output is reversed.
     */
    auto negative = frame;
    auto strip    = Rectangle(-6, 3, 17, 9);
    std::ranges::reverse(negative.front());
    std::ranges::reverse(strip.front());
    Paths sides{MakePath({17, 3, 17, 9, 12, 9, 12, 3}), MakePath({0, 3, 0, 9, -6, 9, -6, 3})};
    Check(
        Difference(strip, negative, {.fill_ = FillRule::NEGATIVE}) == sides,
        "negative component order");
    for (auto& ring : sides) {
        std::ranges::reverse(ring);
    }
    Check(
        Difference(strip, negative, {.fill_ = FillRule::NEGATIVE, .reverse_ = true}) == sides,
        "reversed component order");
    Check(Union(strip, negative, {.fill_ = FillRule::POSITIVE}).empty(), "excluded winding");
}

/**
 * @brief Exercises holes, nested islands, triangle coverage and utility algorithms.
 * @throws std::runtime_error When a geometric invariant fails.
 */
void Topology() {
    /*
     * Alternate the winding at each depth and accumulate the signed area analytically.
     */
    Paths  nested;
    double expected = 0;
    for (int depth = 0; depth < 50; ++depth) {
        /*
         * Leave a fixed gap so even the smallest island remains nondegenerate.
         */
        const int radius = 200 - depth * 3;
        auto&     ring   = nested.emplace_back(Rect{-radius, -radius, radius, radius}.AsPath());
        if (depth % 2) {
            std::ranges::reverse(ring);
        }
        expected += (depth % 2 ? -4 : 4) * radius * radius;
    }

    /*
     * Every contour in this chain has exactly one immediate parent except the root.
     */
    const auto tree = ClipTree(ClipType::UNION, nested);
    Check(tree.paths_.size() == nested.size() && Area(tree.paths_) == expected, "nested area");
    for (std::size_t i = 0; i < nested.size(); ++i) {
        Check(tree.depth_[i] == i && tree.IsHole(i) == bool(i % 2), "recursive island");
        Check(tree.parent_[i] == (i ? i - 1 : tree.root_), "parent index");
        Check(IsPositive(tree.paths_[i]) != tree.IsHole(i), "orientation");
    }
    for (bool refine : {false, true}) {
        /*
         * Changing diagonals must preserve coverage and triangle count.
         */
        const auto faces = Triangulate(tree.paths_, refine);
        Check(Area(faces) == expected && faces.size() == 200, "triangulation of islands");
    }

    /*
     * Two sibling holes require independent bridges to the exterior.
     */
    const Rect  exterior{0, 0, 100, 100}, left{10, 10, 30, 40}, right{60, 60, 80, 80};
    const Paths twoHoles{exterior.AsPath(), left.AsPath(), right.AsPath()};
    Check(Area(Triangulate(twoHoles)) == 9000, "multiple holes");

    /*
     * Crossing constraints cannot define a valid input triangulation.
     */
    bool rejected = false;
    try {
        static_cast<void>(Triangulate(Paths{MakePath({0, 0, 20, 20, 0, 20, 20, 0})}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Check(rejected, "crossing constraints");

    /*
     * The square swept along a line has an analytic rectangular footprint.
     */
    const auto segment = MakePath({0, 0, 20, 0});
    const auto pattern = Rect{-2, -2, 2, 2}.AsPath();
    Check(Area(MinkowskiSum(pattern, segment, false)) == 96, "Minkowski sum");
    Check(Area(MinkowskiDiff(pattern, segment, false)) == 96, "Minkowski difference");

    /*
     * The window retains the interval between x coordinates one and nine.
     */
    const Rect  window{1, -1, 9, 1};
    const Paths expectedLine{MakePath({1, 0, 9, 0})};
    Check(RectClipLines(window, Paths{segment}) == expectedLine, "window lines");
    Check(Area(RectClip(Rect{0, 0, 10, 10}, Paths{pattern})) == 4, "window polygon");

    /*
     * An exact side coordinate must survive truncation in either travel direction.
     */
    const Rect  bounds{-23, -31, 79, 44};
    const Paths vertical{MakePath({70, 10, 70, -80}), MakePath({70, -80, 70, 10})};
    const Paths trimmed{MakePath({70, 10, 70, -31}), MakePath({70, -31, 70, 10})};
    Check(RectClipLines(bounds, vertical) == trimmed, "window side coordinate");
    const Paths enclosed{MakePath({-23, 44, -23, -31, 79, -31, 79, 44})};
    Check(RectClip(bounds, Rectangle(-100, -100, 100, 100)) == enclosed, "enclosed window order");

    /*
     * Through segments are interpolated from opposite ends. Their interior
     * crossing must survive rectangular clipping without splitting the ring.
     */
    const Paths bowtie{MakePath({-80, -80, 80, 80, -80, 80, 80, -80})};
    const Paths clipped{MakePath({-23, -31, -23, -23, 44, 44, -23, 44, -23, 23, 30, -30, 79, -31})};
    Check(RectClip(bounds, bowtie) == clipped, "window crossing and seam");

    /*
     * The diagonal and face order are observable, including on cocircular points.
     */
    const Paths squares{
        MakePath({-100, 100, -100, -100, 100, 100}), MakePath({100, -100, 100, 100, -100, -100})};
    for (bool improve : {false, true}) {
        Check(Triangulate(Rectangle(-100, -100, 100, 100), improve) == squares, "square diagonal");
    }

    /*
     * Removing the bottom of a U leaves two components with four square units each.
     */
    const Paths fork{MakePath({0, 0, 2, 0, 2, 6, 6, 6, 6, 0, 8, 0, 8, 8, 0, 8})};
    const auto  pieces = RectClip(Rect{-1, 1, 9, 3}, fork);
    Check(pieces.size() == 2 && Area(pieces) == 8, "disconnected window fragments");

    /*
     * Fractional coordinates must survive the integer round trip.
     */
    const RectD  square{0.25, 0.25, 5.25, 5.25};
    const PathsD decimal{square.AsPath()};
    Check(Area(Offset(decimal, 0.25)) == 30.25, "decimal offset");
    Check(Area(Union(decimal)) == 25 && Area(Triangulate(decimal)) == 25, "decimal geometry");
    Check(PointInPolygon(Point{2, 0}, pattern) == Location::BOUNDARY, "edge");
    Check(PointInPolygon(Point{0, 0}, pattern) == Location::INSIDE, "interior");
    Check(PointInPolygon(Point{3, 0}, pattern) == Location::OUTSIDE, "exterior");

    /*
     * Only the two endpoints are essential for an open collinear path.
     */
    const Path straight{
        {0, 0},
        {1, 0},
        {2, 0},
        {3, 0},
        {4, 0}
    };
    Check(
        TrimCollinear(straight, true).size() == 2 && RamerDouglasPeucker(straight, 0).size() == 2,
        "simplification");
    Check(Length(straight) == 4 && SimplifyPath(straight, 0, false).size() == 2, "length");
    Check(Union(Paths{Path{}, Path{{0, 0}}, straight}).empty(), "zero area");

    /*
     * A nonhorizontal retraced edge can split the boundary without filling any area.
     */
    const Paths retraced{MakePath({-10, -20, 0, 0, 10, 20})};
    const auto  frame = Rectangle(-9, -10, 9, 10);
    const Paths split{MakePath({9, 10, 5, 10, -9, 10, -9, -10, -5, -10, 9, -10})};
    Check(Union(retraced, frame) == split, "collapsed contour cuts");
    Check(
        Union(retraced, frame, {.preserve_collinear_ = false}).front().size() == 4,
        "discard collapsed cuts");
    Check(Offset(Paths{Path{}}, 2, {.end_ = EndType::ROUND}).empty(), "empty stroke");
    Check(Offset(Rectangle(0, 0, 4, 4), -3).empty(), "collapsed offset");
    Check(Area(Union(nested, {}, {.fill_ = FillRule::EVEN_ODD})) == expected, "parity");
    Check(Area(Union(nested, {}, {.reverse_ = true})) == -expected, "reverse");
    Check(Area(Union(nested, {}, {.fill_ = FillRule::NEGATIVE})) == 0, "negative");
    Check(Area(Union(nested, {}, {.fill_ = FillRule::POSITIVE})) == expected, "positive");
}

/**
 * @brief Checks pairs reduced from angularly ordered contours.
 * @throws std::runtime_error On a changed intersection, seam or lobe order.
 */
void Seams() {
    /*
     * At this translation a snapped crossing is one grid cell from a vertex.
     * The intersection must retain exactly six vertices in scan order.
     */
    const Paths subject{
        {{99999998812807, -99999997972883},
         {99999998481746, -100000001402356},
         {99999998478515, -100000001406955},
         {99999998475306, -100000001411544},
         {100000001084277, -100000001798256}}
    };
    const Paths mask{
        {{100000001939045, -99999998624617},
         {99999999182902, -99999998572098},
         {99999998469840, -100000001411949},
         {99999998477336, -100000001407636},
         {99999998484838, -100000001403304}}
    };
    const Paths intersection{
        {{99999998478515, -100000001406954},
         {99999998484838, -100000001403304},
         {100000000085280, -100000000115850},
         {99999999178656, -99999998589007},
         {99999998487677, -100000001340907},
         {99999998481746, -100000001402356}}
    };
    Check(
        Intersect(subject, mask, {.fill_ = FillRule::POSITIVE}) == intersection,
        "nearby crossing at large coordinates");

    /*
     * The third lobe closes on a horizontal segment of the reversed chain.
     * Starting one vertex later preserves the area but changes the ordered result.
     */
    const Paths left{
        {{646003, 2086310},
         {-1609260, 423277},
         {-1611713, 423277},
         {-2619139, 487819},
         {-1188699, -2511547}}
    };
    const Paths right{
        {{2065786, 1599781},
         {1982022, 2049072},
         {1326531, 1813998},
         {-2015884, 1864913},
         {-1883670, -1651149}}
    };
    const Paths lobes{
        {{646003, 2086310}, {297964, 1829666}, {542109, 1825947}},
        {{2065786, 1599781},
         {1982022, 2049072},
         {1326531, 1813998},
         {542109, 1825947},
         {-337527, -378466}},
        {{-1609260, 423277},
         {297964, 1829666},
         {-2015884, 1864913},
         {-1962519, 445751},
         {-1611713, 423277}},
        {{-1962519, 445751}, {-2619139, 487819}, {-1908033, -1003236}},
        {{-337527, -378466}, {-1679273, -1482903}, {-1188699, -2511547}},
        {{-1679273, -1482903}, {-1908033, -1003236}, {-1883670, -1651149}}
    };
    Check(Xor(left, right, {.fill_ = FillRule::POSITIVE}) == lobes, "reversed top edge");
}

/**
 * @brief Replays grid rounding and tied extrema in translated five-point contours.
 * @throws std::runtime_error On any changed coordinate, seam or contour order.
 */
void SnappedRays() {
    /*
     * Small relative coordinates preserve the exact inputs when shifted together.
     */
    const auto shifted = [](std::initializer_list<std::int64_t> vertices) {
        return TranslatePath(MakePath(vertices), 100000000000000, -100000000000000);
    };

    /*
     * The rounded crossing moves behind the ray to a sharp tip.
     */
    const Paths tipSubject{
        shifted({2936, 3167, -1274, 4127, -1960, 1817, -594, -2606, 1274, -4127})};
    const Paths tipClip{shifted({3796, 84, 579, 3728, -1955, 3215, 767, -3717, 603, -1504})};
    const Paths tipResult{
        shifted({2033,  -792, 3796, 84,    2554, 1491,  2936, 3167,  605,  3699,  579,
                 3728,  524,  3717, -1274, 4127, -1519, 3304, -1955, 3215, -1722, 2621,
                 -1960, 1817, -594, -2606, 765,  -3712, 766,  -3714, 1274, -4127})};
    Check(Union(tipSubject, tipClip, {.fill_ = FillRule::POSITIVE}) == tipResult, "radial tip");

    /*
     * Two intersections share the top row and compete for the first vertex.
     */
    const Paths topSubject{
        shifted({2791, 1311, 1310, 2379, -1857, 1982, -1487, -2701, 338, -2695})};
    const Paths topClip{shifted({2098, 2310, 444, 1053, 119, 3105, -748, -865, -1145, -2904})};
    const Paths topResult{shifted(
        {-1018,
         -2699,
         1883,
         1966,
         1760,
         2054,
         444,
         1053,
         254,
         2247,
         -78,
         2206,
         -748,
         -865,
         -1106,
         -2699})};
    Check(
        Intersect(topSubject, topClip, {.fill_ = FillRule::EVEN_ODD}) == topResult,
        "tied top crossings");

    /*
     * A shallow crossing and an adjacent vertex project onto the same column.
     */
    const Paths bendSubject{
        shifted({3276, 1808, 778, 1213, -2021, -3150, -568, -1324, -889, -3636})};
    const Paths bendClip{shifted({685, 1650, -1356, 1139, -433, -762, -651, -1672, 1803, -134})};
    const Paths bendResult{shifted(
        {1778,
         -149,
         1797,
         -124,
         935,
         1251,
         778,
         1213,
         -458,
         -712,
         -433,
         -762,
         -568,
         -1324,
         -614,
         -1648})};
    Check(
        Intersect(bendSubject, bendClip, {.fill_ = FillRule::POSITIVE}) == bendResult,
        "shallow crossing");

    /*
     * The sweep removes a tiny fold and keeps three lobes in opening order.
     */
    const Paths foldSubject{shifted({1237, 852, 745, 1305, 301, 993, 106, 1499, -1237, -852})};
    const Paths foldClip{shifted({1132, 1719, 231, 931, -240, 2032, -1493, 1388, -506, -823})};
    const Paths foldResult{
        shifted({300, 994, 106, 1499, 38, 1381, 231, 931}),
        shifted({1237, 852, 820, 1236, 43, 31}),
        shifted({-668, -460, -820, -120, -1237, -852})};
    Check(
        Difference(foldSubject, foldClip, {.fill_ = FillRule::EVEN_ODD}) == foldResult,
        "snapped lobe");
}

/**
 * @brief Verifies numeric limits, short SIMD tails and invalid settings.
 * @throws std::runtime_error On incorrect acceptance or an inexact bound.
 */
void Limits() {
    /*
     * Include odd lengths and unaligned starting offsets near the grid limits.
     */
    Path path;
    Rect expected;
    for (int i = 0; i < 257; ++i) {
        /*
         * Exercise the signed range on alternate lanes.
         */
        Point p{i % 2 ? kMaxCoordinate - i : -kMaxCoordinate + i, i * i - 42};
        path.push_back(p);
        expected.Include(p);
        Check(GetBounds(path) == expected, "vector bounds");
    }
    Check(GetBounds(Path{}) == Rect{}, "empty bounds");

    /*
     * Count the three independent numeric validation failures.
     */
    const auto invalid = std::numeric_limits<double>::infinity();
    int        errors  = 0;
    try {
        static_cast<void>(Union(Rectangle(0, 0, kMaxCoordinate + 1, 10)));
    } catch (const std::out_of_range&) {
        ++errors;
    }
    try {
        static_cast<void>(Offset(Paths{}, invalid));
    } catch (const std::invalid_argument&) {
        ++errors;
    }
    try {
        static_cast<void>(Union(PathsD{}, {}, {.precision_ = 9}));
    } catch (const std::invalid_argument&) {
        ++errors;
    }
    Check(errors == 3, "input validation");
}

/**
 * @brief Forces arena spill and checks that results survive repeated scratch resets.
 * @throws std::runtime_error On nondeterminism or borrowed output.
 */
void Repeat() {
    /*
     * A narrow window cuts the ellipse four times and forces several index levels.
     */
    const Paths shape{Ellipse(Point{0, 0}, 50000, 40000, 1024)};
    const auto  mask     = Rectangle(-18000, -60000, 18000, 60000);
    const auto  baseline = Intersect(shape, mask);
    Check(!baseline.empty(), "large geometry");

    /*
     * Release all temporary blocks between calls to detect escaped references.
     */
    std::pmr::unsynchronized_pool_resource pool;
    for (int trial = 0; trial < 40; ++trial) {
        /*
         * Compare the owned vertices after releasing the entire backing pool.
         */
        const auto result = Clip(ClipType::INTERSECTION, shape, mask, {}, {}, &pool);
        pool.release();
        Check(result.closed_ == baseline, "scratch ownership");
    }

    /*
     * Workers borrow the same immutable paths, using independent per-thread arenas.
     */
    std::vector<std::future<Paths>> workers;
    for (int i = 0; i < 4; ++i) {
        workers.emplace_back(
            std::async(std::launch::async, [&] { return Intersect(shape, mask); }));
    }
    for (auto& worker : workers) {
        Check(worker.get() == baseline, "parallel clips");
    }
}

/**
 * @brief Aligns cyclic starts and ring order for internal algorithm cross-checks.
 * @param paths Owned rings with distinct minimum vertices.
 * @return The same points and orientations in lexicographic order.
 */
[[nodiscard]] Paths Align(Paths&& paths) {
    /*
     * Keep repeated vertices and collinear runs visible to the comparison.
     */
    const auto less = [](Point a, Point b) {
        return std::pair{a.x_, a.y_} < std::pair{b.x_, b.y_};
    };
    for (auto& ring : paths) {
        std::ranges::rotate(ring, std::ranges::min_element(ring, less));
    }
    std::ranges::sort(paths, [&](const Path& a, const Path& b) {
        return std::ranges::lexicographical_compare(a, b, less);
    });
    return std::move(paths);
}

/**
 * @brief Cross-checks radial shortcuts against a full arrangement on the same grid.
 * @throws std::runtime_error On any extra, missing or displaced vertex.
 */
void Radial() {
    /*
     * Alternate radii to exercise nonconvex offsets and many small difference lobes.
     */
    std::mt19937                       random(94);
    std::uniform_int_distribution<int> radius(40000, 90000);
    for (int trial = 0; trial < 160; ++trial) {
        /*
         * The two contours have different angular spacing and source vertex counts.
         */
        Paths shape{Ellipse(Point{0, 0}, 100000, 100000, 16 + 2 * (trial % 22))};
        for (auto& p : shape.front()) {
            /*
             * Choose an independent radial displacement for each vertex.
             */
            const auto scale = radius(random);
            p.x_             = p.x_ * scale / 100000;
            p.y_             = p.y_ * scale / 100000;
        }

        /*
         * A closed ellipse tests angular merging and a single window corner tests splicing.
         */
        const Paths mask{Ellipse(Point{0, 0}, 66001, 62003, 43)};
        const auto  window = Rectangle(-250000, -250000, 7, 13);
        for (const auto* clip : {&mask, &window}) {
            for (const auto op :
                 {ClipType::UNION, ClipType::INTERSECTION, ClipType::DIFFERENCE, ClipType::XOR}) {
                /*
                 * Force the general implementation even when the dispatcher takes a shortcut.
                 */
                const auto fast = Align(Clip(op, shape, *clip).closed_);
                const auto general =
                    Align(Detail::Overlay(op, shape, *clip, {}, {}, nullptr).closed_);
                Check(fast == general, "radial boolean vertices");
            }
        }

        /*
         * Supplying an equivalent callback checks the variable-distance implementation.
         */
        const auto constant = [](std::span<const Point>, std::size_t) { return 24.0; };
        Check(
            Align(Offset(shape, 24)) == Align(Offset(shape, 24, {.distance_ = constant})),
            "radial offset vertices");
    }
}

/**
 * @brief Exercises delayed intersections and output ordering over dense angular inputs.
 * @throws std::runtime_error If accelerated clipping changes any coordinate or seam.
 */
void Dense() {
    /*
     * Long, nearly parallel sides can share a rounded x across several rows.
     */
    const auto star = [](std::size_t size, double outer, double inner) {
        Path path;
        path.reserve(size);
        for (std::size_t i = 0; i < size; ++i) {
            const double angle = 2 * std::numbers::pi * i / size;
            const double r     = i % 2 ? inner : outer;
            path.emplace_back(std::llround(r * std::cos(angle)), std::llround(r * std::sin(angle)));
        }
        return Paths{std::move(path)};
    };
    const auto a = star(1024, 500000, 310000);
    const auto b = star(640, 410000, 245000);
    for (auto op : {ClipType::INTERSECTION, ClipType::UNION, ClipType::DIFFERENCE, ClipType::XOR}) {
        /*
         * Compare exact serialization order, including the origin of every lobe.
         */
        const auto direct = Detail::SweepPaths(op, a, b, {}, {}, nullptr);
        Check(direct.has_value(), "dense sweep");
        const auto expected = Clip(op, a, b).closed_;
        Check(expected == direct->closed_, "dense intersection rounding");
        for (int iteration = 0; iteration < 8; ++iteration) {
            Check(Clip(op, a, b).closed_ == expected, "dense repeatability");
        }
    }
}

/**
 * @brief Compares all operations to the analytic overlap of random rectangles.
 * @throws std::runtime_error On a mismatch.
 */
void Stress() {
    /*
     * Use a deterministic stream of translated boxes against a fixed subject.
     */
    std::mt19937                       generator(42);
    std::uniform_int_distribution<int> coordinate(-50, 50);
    const auto                         a = Rectangle(-10, -10, 10, 10);
    for (int i = 0; i < 100000; ++i) {
        /*
         * Compute the overlap as the product of two clamped interval lengths.
         */
        const int    x = coordinate(generator), y = coordinate(generator);
        const auto   b       = Rectangle(x, y, x + 30, y + 20);
        const double overlap = std::max(0, std::min(10, x + 30) - std::max(-10, x)) *
                               std::max(0, std::min(10, y + 20) - std::max(-10, y));
        Check(Area(Union(a, b)) == 1000 - overlap, "random union");
        Check(Area(Intersect(a, b)) == overlap, "random intersection");
        Check(Area(Difference(a, b)) == 400 - overlap, "random difference");
        Check(Area(Xor(a, b)) == 1000 - 2 * overlap, "random xor");
    }
}
}

/**
 * @brief Runs either the smoke or the longer stress suite.
 * @param argc Count including program name.
 * @param argv Optional stress mode.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    Smoke();
    Contacts();
    Topology();
    Seams();
    SnappedRays();
    Limits();
    if (argc > 1 && std::string_view(argv[1]) == "stress") {
        Stress();
        Dense();
        Radial();
        Repeat();
    }
    std::cout << "Clipper tests passed\n";
}
