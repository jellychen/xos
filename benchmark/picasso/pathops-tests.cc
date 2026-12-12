/**
 * @file pathops-tests.cc
 * @brief Differential tests against separately built, unmodified Skia m144 geometry.
 */
#include "reference-path.h"
#include "path-topology.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSurface.h"
#include "include/pathops/SkPathOps.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <limits>
#include <memory>
#include <cstdio>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
using namespace XOS::Picasso;
using namespace XOS::Picasso::Benchmark;
constexpr int kSize = 64;

/**
 * @brief Decode one line of absolute commands from a differential fixture.
 * @param line Verb tokens followed by single-precision coordinates.
 * @param path Destination for this operand.
 * @return True for a complete path beginning with a move.
 */
bool ReadOperand(const std::string& line, Path& path) {
    std::istringstream input(line);
    char               verb;
    while (input >> verb) {
        if (path.Commands().empty() && verb != 'M') {
            return false;
        }
        if (verb == 'Z') {
            path.Close();
            continue;
        }
        Point a{}, b{}, c{};
        if (!(input >> a.x_ >> a.y_)) {
            return false;
        }
        if (verb == 'M') {
            path.MoveTo(a);
        } else if (verb == 'L') {
            path.LineTo(a);
        } else if (!(input >> b.x_ >> b.y_)) {
            return false;
        } else if (verb == 'Q') {
            path.QuadraticTo(a, b);
        } else if (verb == 'C' && input >> c.x_ >> c.y_) {
            path.CubicTo(a, b, c);
        } else {
            return false;
        }
    }
    return !path.Commands().empty();
}

/**
 * @brief Preserve the original degree of each reference segment.
 * @param path Unmodified Skia result.
 * @return Expected command stream.
 * @throws std::runtime_error If a rational conic appears.
 */
Path Expected(const SkPath& path) {
    Path out;
    out.SetFillRule(
        path.getFillType() == SkPathFillType::kEvenOdd ? FillRule::EVEN_ODD : FillRule::WINDING);
    SkPath::RawIter iter(path);
    SkPoint         pts[4];
    const auto      p = [&](int i) { return Point{pts[i].x(), pts[i].y()}; };
    for (;;) {
        switch (iter.next(pts)) {
        case SkPath::kMove_Verb:  out.MoveTo(p(0)); break;
        case SkPath::kLine_Verb:  out.LineTo(p(1)); break;
        case SkPath::kQuad_Verb:  out.QuadraticTo(p(1), p(2)); break;
        case SkPath::kCubic_Verb: out.CubicTo(p(1), p(2), p(3)); break;
        case SkPath::kClose_Verb: out.Close(); break;
        case SkPath::kDone_Verb:  return out;
        default:                  throw std::runtime_error("Unexpected conic");
        }
    }
}

/**
 * @brief Build contacts that independent random coordinates almost never produce.
 * @param index Geometry family, numbered from zero.
 * @return Two filled paths including reversed, split and partially coincident boundaries.
 */
std::pair<Path, Path> Contact(unsigned index) {
    Path a, b;
    a.MoveTo({8, 48});
    a.CubicTo({8, 8}, {56, 8}, {56, 48});
    a.Close();
    switch (index) {
    case 0:
    case 1:
        b.MoveTo({32, 18});
        if (index == 0) {
            b.CubicTo({44, 18}, {56, 28}, {56, 48});
        } else {
            b.LineTo({56, 48});
            b.CubicTo({56, 28}, {44, 18}, {32, 18});
        }
        b.Close();
        break;
    case 2:
    case 3:
        b.MoveTo({8, 48});
        b.CubicTo({8, 38}, {11, 30.5}, {15.5, 25.5});
        if (index == 3) {
            b.LineTo({56, 55});
        }
        b.Close();
        break;
    case 4:
        b.MoveTo({8, 48});
        b.CubicTo({8, 28}, {20, 18}, {32, 18});
        b.CubicTo({44, 18}, {56, 28}, {56, 48});
        b.Close();
        break;
    case 5:
        b.MoveTo({56, 48});
        b.CubicTo({56, 8}, {8, 8}, {8, 48});
        b.Close();
        break;
    case 6: b.AddRectangle({2, 2}, 60, 16); break;
    case 7:
        b.MoveTo({8, -12});
        b.CubicTo({8, 28}, {56, 28}, {56, -12});
        b.Close();
        break;
    case 8:
    case 9:
        a.Clear();
        a.MoveTo({4, 4});
        a.CubicTo({20, 20}, {36, 20}, {52, 52});
        a.LineTo({52, 4});
        a.Close();
        b.MoveTo({0, 1});
        b.LineTo({60, 46});
        b.LineTo(index == 8 ? Point{0, 60} : Point{60, 0});
        b.Close();
        break;
    case 10:
    case 11:
        a.Clear();
        a.AddRectangle({8, 8}, 48, 48);
        b.MoveTo({8, 8});
        b.CubicTo({index == 10 ? 16. : 61., 8}, {20, 8}, {56, 8});
        b.LineTo({56, 36});
        b.LineTo({8, 36});
        b.Close();
        break;
    case 12:
        b.MoveTo({8, 48});
        b.CubicTo({8, 8}, {56, 8}, {56, 48});
        b.CubicTo({56, 8}, {8, 8}, {8, 48});
        b.Close();
        break;
    case 13: b.AddRectangle({16, 18 + 1.0 / 65536}, 32, 32); break;
    case 14:
        b.MoveTo({8, 48});
        b.CubicTo({8, 8}, {56, 8.0009765625}, {56, 48});
        b.Close();
        break;
    case 15:
        b.MoveTo({32, 18});
        b.CubicTo({32, 18}, {32, 18}, {32, 18});
        b.LineTo({32, 56});
        b.LineTo({0, 56});
        b.Close();
        break;
    }
    return {a, b};
}

/**
 * @brief Exercise contacts, open contours, loops, mixed curves, shared edges and narrow slivers.
 * @param seed Independently reproducible case index.
 * @return Pair of source paths.
 */
std::pair<Path, Path> Fixture(unsigned seed) {
    if (seed >= 4112 && seed < 4192) {
        /*
         * In a sheared coordinate system these are y = x² and y = -x².
         * Different parameter intervals move their tangency away from t = 1/2.
         */
        constexpr std::array                               slopes{1., 2., 3., 4., -2.};
        constexpr std::array<std::pair<double, double>, 4> left{
            {{-1, 1}, {-2, 3}, {-3, 1}, {-1, 3}}
        };
        constexpr std::array<std::pair<double, double>, 4> right{
            {{-2, 1}, {-1, 2}, {-2, 2}, {-3, 2}}
        };
        const unsigned index = seed - 4112;
        const auto     cap   = [&](std::pair<double, double> range, double sign) {
            const auto [a, b] = range;
            const auto point  = [&](double x, double y) {
                const double t = (x + y) * 0.5;
                return Point{32 + 6 * t, 32 + slopes[index / 16] * t + sign * x * y};
            };
            Path path;
            path.MoveTo(point(a, a));
            path.QuadraticTo(point(a, b), point(b, b));
            path.Close();
            return path;
        };
        return {cap(left[(index / 4) % 4], 1), cap(right[index % 4], -1)};
    }
    if (seed >= 4096 && seed < 4112) {
        return Contact(seed - 4096);
    }
    Path         a, b;
    std::mt19937 rng(0x51ca47u + seed);
    const auto   coordinate = [&]() { return 2. + (rng() % 960) / 16.; };
    const auto   point      = [&]() { return Point{coordinate(), coordinate()}; };
    for (auto path : {&a, &b}) {
        auto start = point();
        path->MoveTo(start);
        for (unsigned j = 0; j < 2 + seed % 3; ++j) {
            if (seed % 4 == 0 || (rng() & 3) == 0) {
                path->LineTo(point());
            } else {
                const auto c1 = point(), c2 = point(), end = point();
                path->CubicTo(c1, c2, end);
            }
        }
        if (seed % 5 != 0) {
            path->Close();
        }
        if (seed % 7 == 0) {
            path->AddRectangle(point(), 10, 11);
        }
    }
    switch (seed < 128 ? seed % 32 : seed % 128) {
    case 0:
        a.Clear();
        a.AddRectangle({0, 0}, 6, 6);
        b.Clear();
        b.AddRectangle({6, 6}, 3, 3);
        break;
    case 1: a.Clear(); break;
    case 2: b.Clear(); break;
    case 3: b = a; break;
    case 4:
        a.Clear();
        b.Clear();
        a.AddRectangle({5, 5}, 50, 50);
        b.AddRectangle({10, 10}, 30, 30);
        break;
    case 5:
        a.Clear();
        a.AddRectangle({15.375, 2}, 0.125, 60);
        break;
    case 6:
        b.Clear();
        b.AddRectangle({20, 10}, -15, 35);
        break;
    case 7:
        a.Clear();
        a.MoveTo({3, 3});
        a.LineTo({60, 60});
        a.LineTo({60, 3});
        a.LineTo({3, 60});
        break;
    case 8:
        a.Clear();
        a.MoveTo({3, 5});
        a.CubicTo({3, 5}, {3, 5}, {3, 5});
        a.Close();
        break;
    case 9:
        a.Clear();
        b.Clear();
        a.AddRectangle({1, 1}, 30, 30);
        b.AddRectangle({31, 1}, 25, 30);
        break;
    case 10:
        a.Clear();
        a.MoveTo({0, 0});
        a.CubicTo({20, 40}, {40, 40}, {60, 0});
        a.Close();
        break;
    case 11:
        a.Clear();
        b.Clear();
        a.AddRectangle({5, 5}, 50, 50);
        b.AddRectangle({5, 55}, 50, -50);
        break;
    case 12:
        a.Clear();
        a.AddRectangle({10, 10}, 40, 40);
        a.AddRectangle({15, 15}, 30, 30);
        break;
    case 13:
        a.Clear();
        a.MoveTo({12, 12});
        a.Close();
        break;
    case 14:
        b.Clear();
        b.MoveTo({0, 0});
        b.LineTo({30, 0});
        b.LineTo({60, 0});
        b.LineTo({60, 60});
        b.LineTo({0, 60});
        b.Close();
        break;
    case 15:
        if (seed >= 128) {
            a.Clear();
            a.AddRectangle({1.25, 12.5}, 19, 8);
            b.Clear();
            b.AddRectangle({20.25 + 1. / 65536., 12.5}, 19, 8);
        }
        break;
    case 16:
        if (seed >= 128) {
            a.Clear();
            a.AddRectangle({12, 12}, 30, 15);
            b.Clear();
            b.AddRectangle({12, 12}, 30, 15);
            b.AddRectangle({12, 12}, 30, 15);
        }
        break;
    case 17:
        if (seed >= 128) {
            a.Clear();
            a.AddRectangle({3, 3}, 6, 6);
            a.LineTo({6, 0});
            a.LineTo({9, 3});
            a.Close();
        }
        break;
    case 18:
        if (seed >= 128) {
            a.Clear();
            a.MoveTo({5, 10});
            a.CubicTo({50, -30}, {50, 80}, {5, 10});
            a.Close();
            b.Clear();
            b.AddRectangle({5, 10}, 40, 16);
        }
        break;
    case 19:
        if (seed >= 128) {
            a.Clear();
            a.AddRectangle({-500000, -500000}, 1000000, 1000000);
        }
        break;
    case 20:
        if (seed >= 128) {
            a.Clear();
            b.Clear();
        }
        break;
    case 21:
        if (seed >= 128) {
            a.Clear();
            a.MoveTo({3, 3});
            a.LineTo({8, 3});
            a.LineTo({8, 8});
            a.LineTo({3, 8});
            a.Close();
            a.MoveTo({100, 100});
            b.Clear();
            b.AddRectangle({2, 2}, 4, 4);
        }
        break;
    case 22:
        if (seed >= 128) {
            a.Clear();
            a.MoveTo({2, 2});
            a.LineTo({20, 2});
            a.LineTo({40, 2});
            a.LineTo({40, 40});
            a.LineTo({2, 40});
            a.Close();
            b.Clear();
            b.AddRectangle({1, 1}, 20, 20);
        }
        break;
    case 23:
        if (seed >= 128) {
            a.Clear();
            b.Clear();
            a.AddRectangle({0, 0}, 1. / 4096, 1. / 4096);
            b.AddRectangle({0, 0}, 1. / 8192, 1. / 8192);
        }
        break;
    default: break;
    }
    return {a, b};
}

/**
 * @brief Compare exact geometric edge multisets independently of contour traversal.
 * @param path Result including implicitly closing lines.
 * @return Sorted, unoriented lines and Béziers with multiplicity and full precision.
 */
auto Edges(const Path& path) {
    using Edge = std::array<double, 9>;
    std::vector<Edge> edges;
    edges.reserve(path.Commands().size());
    Point start{}, current{};
    for (const auto& cmd : path.Commands()) {
        if (cmd.verb_ == PathVerb::MOVE) {
            start = current = cmd.points_[0];
            continue;
        }
        const bool curve = cmd.IsCurve();
        const auto end   = cmd.verb_ == PathVerb::CLOSE ? start : cmd.points_[cmd.PointCount() - 1];
        if (curve || current.x_ != end.x_ || current.y_ != end.y_) {
            const auto a      = curve ? cmd.points_[0] : Point{};
            const auto b      = cmd.verb_ == PathVerb::CUBIC ? cmd.points_[1] : a;
            const auto degree = cmd.verb_ == PathVerb::CLOSE ? 1 : cmd.PointCount();
            const Edge forward{
                double(degree), current.x_, current.y_, a.x_, a.y_, b.x_, b.y_, end.x_, end.y_};
            const Edge backward{
                double(degree), end.x_, end.y_, b.x_, b.y_, a.x_, a.y_, current.x_, current.y_};
            edges.push_back(std::min(forward, backward));
        }
        current = end;
    }
    std::ranges::sort(edges);
    return edges;
}

/**
 * @brief Print exact public coordinates for a replayable failure.
 * @param label Stream identifier.
 * @param path Output geometry.
 */
void Dump(const char* label, const Path& path) {
    std::fprintf(stderr, "%s rule=%d", label, int(path.ResolveFillRule()));
    for (const auto& cmd : path.Commands()) {
        std::fprintf(stderr, " %c", "MLCZQ"[int(cmd.verb_)]);
        const int n = static_cast<int>(cmd.PointCount());
        for (int i = 0; i < n; ++i) {
            std::fprintf(stderr, " %.17g,%.17g", cmd.points_[i].x_, cmd.points_[i].y_);
        }
    }
    std::fputc('\n', stderr);
}

/**
 * @brief Select which stage of the pipeline to compare.
 */
enum class Comparison {
    END_TO_END,
    GEOMETRY,
    CPU_SKIA,
    CPU_CAIRO
};

using Pixels = std::array<uint32_t, kSize * kSize>;

/**
 * @brief Render a reference mask into transparent premultiplied storage.
 * @param pixels Cleared destination.
 * @param path Operand to render.
 * @param aa Coverage mode.
 * @throws std::runtime_error If the image could not be wrapped.
 */
void DrawReference(Pixels& pixels, const SkPath& path, bool aa) {
    auto surface =
        SkSurfaces::WrapPixels(SkImageInfo::MakeN32Premul(kSize, kSize), pixels.data(), kSize * 4);
    if (!surface) {
        throw std::runtime_error("Could not wrap Skia CPU surface");
    }
    SkPaint paint;
    paint.setColor(SK_ColorWHITE);
    paint.setAntiAlias(aa);
    surface->getCanvas()->drawPath(path, paint);
}

#if defined(XOS_COMPARE_CAIRO)
/**
 * @brief Render the identical Picasso command stream through Cairo's image backend.
 * @param pixels Cleared destination.
 * @param path Source path.
 * @param aa Coverage mode.
 * @throws std::runtime_error On any Cairo error.
 */
void DrawCairo(Pixels& pixels, const Path& path, bool aa) {
    std::unique_ptr<cairo_surface_t, decltype(&cairo_surface_destroy)> surface(
        cairo_image_surface_create_for_data(
            reinterpret_cast<unsigned char*>(pixels.data()),
            CAIRO_FORMAT_ARGB32,
            kSize,
            kSize,
            kSize * 4),
        cairo_surface_destroy);
    std::unique_ptr<cairo_t, decltype(&cairo_destroy)> context(
        cairo_create(surface.get()), cairo_destroy);
    auto* cr = context.get();
    cairo_set_antialias(cr, aa ? CAIRO_ANTIALIAS_GRAY : CAIRO_ANTIALIAS_NONE);
    cairo_set_source_rgba(cr, 1, 1, 1, 1);
    Record(cr, path);
    cairo_fill(cr);
    cairo_surface_flush(surface.get());
    if (cairo_status(cr) != CAIRO_STATUS_SUCCESS ||
        cairo_surface_status(surface.get()) != CAIRO_STATUS_SUCCESS) {
        throw std::runtime_error("Cairo image rendering failed");
    }
}
#endif

/**
 * @brief Compare per-pixel alpha on transparent black and count visible errors.
 * @param canvas Reusable target.
 * @param backing CPU target if present, otherwise read back GPU pixels.
 * @param path Picasso result.
 * @param mode Stage under test.
 * @param reference Skia result.
 * @param aa Whether to smooth contours.
 * @return Counts of unequal and visibly different pixels, total absolute error and peak.
 */
std::array<int, 4> ComparePixels(
    Canvas&       canvas,
    Image*        backing,
    const Path&   path,
    const SkPath& reference,
    bool          aa,
    Comparison    mode) {
    Pixels pixels{};
    Pixels geometry{};
#if defined(XOS_COMPARE_CAIRO)
    if (mode == Comparison::CPU_CAIRO) {
        DrawCairo(pixels, path, aa);
    } else
#endif
    {
        DrawReference(
            pixels,
            mode == Comparison::CPU_SKIA ? Reference(path, path.ResolveFillRule()) : reference,
            aa);
    }
    if (mode == Comparison::GEOMETRY) {
        DrawReference(geometry, Reference(path, path.ResolveFillRule()), aa);
    } else {
        Paint source;
        source.SetColor(0xffffffff);
        source.SetAntialias(aa);
        canvas.Clear();
        canvas.Draw(path, source);
    }
#if defined(XOS_PICASSO_HAS_XPU)
    auto readback = backing ? nullptr : canvas.Readback();
    if (readback) {
        backing = readback.get();
    }
#endif
    if (!backing) {
        throw std::runtime_error("Missing readback");
    }
    int changed = 0, large = 0, total = 0, peak = 0;
    for (int y = 0; y < kSize; ++y) {
        const auto* row = mode == Comparison::GEOMETRY ? geometry.data() + y * kSize
                                                       : std::as_const(*backing).Row(y).data();
        for (int x = 0; x < kSize; ++x) {
            int delta = std::abs(int(row[x] >> 24) - int(pixels[y * kSize + x] >> 24));
            if (row[x] != (row[x] >> 24) * 0x01010101u) {
                throw std::runtime_error("Non-premultiplied output");
            }
            changed += delta != 0;
            large += delta > 16;
            peak = std::max(peak, delta);
            total += delta;
        }
    }
    return {changed, large, total, peak};
}
}

/**
 * @brief Compare every operation under all four pairs of fill rules.
 * @param argc Argument count.
 * @param argv Use --gpu for hardware readback, --full for every image, --seed N to replay one
 *             pair, --report FILE for a per-case CSV, and --pixels to check raster agreement only.
 *             Use --geometry for one shared rasterizer or --cpu-skia and --cpu-cairo to isolate
 *             the CPU backend. --dense checks a probe in each pixel and --dump prints one seed.
 *             --stress covers an additional 8192 random path pairs.
 *             --tangencies checks sheared quadratics. --simple selects simple contours.
 *             --contacts uses shared curve fixtures. --membership adds native set truth checks.
 *             --topology checks both outputs for loops, crossings and repeated vertices.
 *             --fixtures reads consecutive pairs of paths, one operand per line.
 * @return Nonzero if geometry, topology or pixel limits fail.
 */
int main(int argc, char** argv) {
    Comparison               mode = Comparison::END_TO_END;
    bool                     gpu = false, full = false, strict = true;
    bool                     dump = false, dense = false, membership = false;
    unsigned                 begin = 0, end = 4096;
    std::ofstream            report;
    std::ifstream            fixtures;
    std::vector<std::string> lines;
    bool                     single     = false;
    bool                     topology   = false;
    bool                     simple     = false;
    unsigned                 violations = 0, inspected = 0;
    unsigned                 referenceCrossings = 0, referenceRepeats = 0;
    for (int arg = 1; arg < argc; ++arg) {
        auto option = std::string_view(argv[arg]);
        if (option == "--simple") {
            simple = true;
        } else if (option == "--topology") {
            topology = true;
        } else if (option == "--fixtures" && arg + 1 < argc) {
            fixtures.open(argv[++arg]);
            std::string line;
            while (std::getline(fixtures, line)) {
                lines.push_back(line);
            }
            if (!fixtures.eof() || lines.empty() || lines.size() % 2 != 0) {
                return 2;
            }
            full = true;
        } else if (option == "--membership") {
            membership = true;
        } else if (option == "--stress") {
            begin = 4192;
            end   = 12384;
            full  = true;
        } else if (option == "--tangencies") {
            begin = 4112;
            end   = 4192;
            full  = true;
        } else if (option == "--contacts") {
            begin = 4096;
            end   = 4112;
            full  = true;
        } else if (option == "--dense") {
            dense = true;
        } else if (option == "--dump") {
            dump = true;
        } else if (option == "--geometry") {
            mode = Comparison::GEOMETRY;
        } else if (option == "--cpu-skia") {
            mode = Comparison::CPU_SKIA;
#if defined(XOS_COMPARE_CAIRO)
        } else if (option == "--cpu-cairo") {
            mode = Comparison::CPU_CAIRO;
#endif
        } else if (option == "--gpu") {
            gpu = true;
        } else if (option == "--full") {
            full = true;
        } else if (option == "--pixels") {
            strict = false;
        } else if (option == "--seed" && arg + 1 < argc) {
            auto input    = std::string_view(argv[++arg]);
            auto [p, err] = std::from_chars(input.data(), input.data() + input.size(), begin);
            if (err != std::errc{} || p != input.data() + input.size() ||
                begin == std::numeric_limits<unsigned>::max()) {
                return 2;
            }
            single = true;
            end    = begin + 1;
            full   = true;
        } else if (option == "--report" && arg + 1 < argc) {
            report.open(argv[++arg]);
            if (!report) {
                return 2;
            }
            report << "seed,left_rule,right_rule,operation,skia_success,picasso_success,commands_"
                      "equal,probe_errors,aa,changed,over16,absolute_sum,peak,edges_equal\n";
        } else {
            return 2;
        }
    }
    if (!lines.empty()) {
        if (!single) {
            begin = 0;
            end   = static_cast<unsigned>(lines.size() / 2);
        }
        if (end > lines.size() / 2) {
            return 2;
        }
    }
    if ((dump && end - begin != 1) || (gpu && mode != Comparison::END_TO_END)) {
        return 2;
    }
    const bool rasterOnly = mode == Comparison::CPU_SKIA || mode == Comparison::CPU_CAIRO;
    Image      image(kSize, kSize);
    Canvas     cpu(image);
    Canvas*    canvas = &cpu;
#if defined(XOS_PICASSO_HAS_XPU)
    std::unique_ptr<Canvas> device;
    if (gpu) {
        device = std::make_unique<Canvas>(kSize, kSize);
        canvas = device.get();
    }
#else
    if (gpu) {
        return 2;
    }
#endif
    unsigned           sameEdges = 0;
    unsigned long long queries = 0, incorrect = 0;
    unsigned mismatch = 0, sharedFailures = 0, missing = 0, extra = 0, operations = 0, images = 0,
             probeErrors = 0, probeCases = 0, wrongNative = 0, wrongRef = 0;
    std::array<unsigned long long, 2> changed{}, large{}, total{};
    std::array<int, 2>                peak{}, worst{};
    constexpr std::array              ops{
        PathOperation::UNION,
        PathOperation::INTERSECTION,
        PathOperation::DIFFERENCE,
        PathOperation::XOR,
        PathOperation::REVERSE_DIFFERENCE};
    constexpr std::array labels{"union", "intersection", "difference", "xor", "reverse_difference"};
    constexpr std::array refs{
        kUnion_SkPathOp,
        kIntersect_SkPathOp,
        kDifference_SkPathOp,
        kXOR_SkPathOp,
        kReverseDifference_SkPathOp};
    for (unsigned seed = begin; seed < end; ++seed) {
        auto [a, b] = lines.empty() ? Fixture(seed) : std::pair<Path, Path>{};
        if (!lines.empty() &&
            (!ReadOperand(lines[2 * seed], a) || !ReadOperand(lines[2 * seed + 1], b))) {
            return 2;
        }
        for (auto ra : {FillRule::WINDING, FillRule::EVEN_ODD}) {
            a.SetFillRule(ra);
            auto first = Reference(a, ra);
            for (auto rb : {FillRule::WINDING, FillRule::EVEN_ODD}) {
                b.SetFillRule(rb);
                auto second = Reference(b, rb);
                for (size_t index = 0; index < ops.size(); ++index) {
                    ++operations;
                    auto ref    = Op(first, second, refs[index]);
                    auto actual = simple ? TryCombineSimplePaths(a, b, ops[index])
                                         : TryCombinePaths(a, b, ops[index]);
                    if (topology && actual) {
                        ++inspected;
                        const auto problem = Topology::Violation(*actual);
                        if (*problem) {
                            ++violations;
                            std::fprintf(
                                stderr,
                                "Topology %s seed=%u rules=%d/%d op=%s\n",
                                problem,
                                seed,
                                int(ra),
                                int(rb),
                                labels[index]);
                        }
                    }
                    const bool both = ref && actual;
                    sharedFailures += !ref && !actual;
                    missing += ref && !actual;
                    extra += !ref && actual;
                    bool     same       = false;
                    bool     equivalent = false;
                    unsigned errors     = 0;
                    /*
                     * Check the public hit tester on both operands and the native
                     * result even when the reference did not return a path.
                     */
                    if (membership && actual) {
                        for (int y = 0; y < kSize; y += 8) {
                            for (int x = 0; x < kSize; x += 8) {
                                const Point      p{x + 2.193, y + 3.351};
                                const bool       u = a.Contains(p), v = b.Contains(p);
                                const std::array truth{u || v, u && v, u && !v, u != v, !u && v};
                                ++queries;
                                if (actual->Contains(p) != truth[index] && ++incorrect <= 10) {
                                    std::fprintf(
                                        stderr,
                                        "Native set discrepancy seed=%u rules=%d/%d op=%s at "
                                        "%.9g,%.9g\n",
                                        seed,
                                        int(ra),
                                        int(rb),
                                        labels[index],
                                        p.x_,
                                        p.y_);
                                }
                            }
                        }
                    }
                    if (dump) {
                        std::fprintf(
                            stderr,
                            "seed=%u op=%s reference=%d actual=%d\n",
                            seed,
                            labels[index],
                            bool(ref),
                            bool(actual));
                        Dump("left", a);
                        Dump("right", b);
                        if (ref) {
                            Dump("expected", Expected(*ref));
                        }
                        if (actual) {
                            Dump("actual", *actual);
                        }
                    }
                    if (both) {
                        auto expected = Expected(*ref);
                        if (topology) {
                            const std::string_view issue = Topology::Violation(expected);
                            referenceRepeats += issue == "repeat";
                            referenceCrossings += !issue.empty() && issue != "repeat";
                        }
                        same = expected.ResolveFillRule() == actual->ResolveFillRule() &&
                               std::ranges::equal(expected.Commands(), actual->Commands());
                        equivalent =
                            same || (expected.ResolveFillRule() == actual->ResolveFillRule() &&
                                     Edges(expected) == Edges(*actual));
                        sameEdges += equivalent;
                        if (!same) {
                            ++mismatch;
                            /*
                             * Query both contour streams with the same point-in-path
                             * implementation. This separates different traversal orders from
                             * changed filled regions.
                             */
                            auto      converted = Reference(*actual, actual->ResolveFillRule());
                            const int step      = dense ? 1 : 8;
                            for (int y = 0; y < kSize; y += step) {
                                for (int x = 0; x < kSize; x += step) {
                                    const float u        = x + (dense ? 0.193f : 2.193f);
                                    const float v        = y + (dense ? 0.351f : 3.351f);
                                    const bool  native   = converted.contains(u, v),
                                               reference = ref->contains(u, v);
                                    if (native != reference) {
                                        ++errors;
                                        const bool left  = first.contains(u, v),
                                                   right = second.contains(u, v);
                                        const std::array truth{
                                            left || right,
                                            left && right,
                                            left && !right,
                                            left != right,
                                            !left && right};
                                        if (dump) {
                                            std::fprintf(
                                                stderr,
                                                "probe=%.17g,%.17g native=%d reference=%d "
                                                "operand_result=%d\n",
                                                u,
                                                v,
                                                native,
                                                reference,
                                                truth[index]);
                                        }
                                        wrongNative += native != truth[index];
                                        wrongRef += reference != truth[index];
                                    }
                                }
                            }
                            if (errors && ++probeCases <= 8) {
                                std::fprintf(
                                    stderr,
                                    "Interior mismatch seed=%u rules=%d/%d op=%s probes=%u\n",
                                    seed,
                                    int(ra),
                                    int(rb),
                                    labels[index],
                                    errors);
                            }
                            probeErrors += errors;
                        }
                    }
                    const auto record = [&](int aa, int unequal, int severe, int sum, int maximum) {
                        if (report.is_open()) {
                            report << seed << ',' << int(ra) << ',' << int(rb) << ','
                                   << labels[index] << ',' << bool(ref) << ',' << bool(actual)
                                   << ',' << same << ',' << errors << ',' << aa << ',' << unequal
                                   << ',' << severe << ',' << sum << ',' << maximum << ','
                                   << equivalent << '\n';
                        }
                    };
                    if (!both || !(full || (seed < 128 && int(ra) == int(seed % 2) &&
                                            int(rb) == int((seed / 2) % 2)))) {
                        record(-1, 0, 0, 0, 0);
                        continue;
                    }
                    ++images;
                    for (int aa : {0, 1}) {
                        auto [unequal, n, sum, maximum] =
                            ComparePixels(*canvas, gpu ? nullptr : &image, *actual, *ref, aa, mode);
                        changed[aa] += unequal;
                        large[aa] += n;
                        total[aa] += sum;
                        if (n > worst[aa] && n > (aa ? 164 : 90)) {
                            std::fprintf(
                                stderr,
                                "Pixel mismatch seed=%u rules=%d/%d op=%s aa=%d over16=%d\n",
                                seed,
                                int(ra),
                                int(rb),
                                labels[index],
                                aa,
                                n);
                        }
                        worst[aa] = std::max(worst[aa], n);
                        peak[aa]  = std::max(peak[aa], maximum);
                        record(aa, unequal, n, sum, maximum);
                    }
                }
            }
        }
    }
    if (report.is_open()) {
        report.close();
        if (!report) {
            return 2;
        }
    }
    std::printf(
        "exact_edge_sets=%u operations=%u command_mismatches=%u matched_failures=%u "
        "picasso_only_failures=%u "
        "skia_only_failures=%u probe_errors=%u affected_cases=%u\n",
        sameEdges,
        operations,
        mismatch,
        sharedFailures,
        missing,
        extra,
        probeErrors,
        probeCases);
    std::printf(
        "Disputed probes against operand truth: Picasso errors=%u Skia errors=%u\n",
        wrongNative,
        wrongRef);
    if (membership) {
        std::printf("native_queries=%llu native_membership_errors=%llu\n", queries, incorrect);
    }
    if (topology) {
        std::printf(
            "inspected=%u violations=%u skia_crossings=%u skia_repeats=%u\n",
            inspected,
            violations,
            referenceCrossings,
            referenceRepeats);
    }
    bool failed = violations || (topology && inspected != operations) || incorrect ||
                  (membership && queries != 64ull * operations) ||
                  (!rasterOnly && strict && (mismatch || extra || probeErrors)) || missing ||
                  !images;
    for (int aa : {0, 1}) {
        auto count = images * kSize * kSize;
        if (!count) {
            return 1;
        }
        std::printf(
            "%s aa=%d images=%u pixels=%u changed=%llu delta>16=%llu mean=%.5f peak=%d "
            "worst_image=%d\n",
            gpu                             ? "GPU"
            : mode == Comparison::GEOMETRY  ? "Both-Skia-raster"
            : mode == Comparison::CPU_SKIA  ? "CPU-vs-Skia"
            : mode == Comparison::CPU_CAIRO ? "CPU-vs-Cairo"
                                            : "CPU",
            aa,
            images,
            count,
            changed[aa],
            large[aa],
            double(total[aa]) / count,
            peak[aa],
            worst[aa]);
        failed |= large[aa] * 100 > count || total[aa] > count || worst[aa] > (aa ? 164 : 90);
    }
    return failed ? 1 : 0;
}
