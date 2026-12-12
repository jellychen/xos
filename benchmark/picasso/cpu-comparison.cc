/**
 * @file cpu-comparison.cc
 * @brief Compare retained and rebuilt CPU paths on three in-memory raster targets.
 */

#include "reference-path.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSurface.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {

using namespace XOS::Picasso;
using namespace XOS::Picasso::Benchmark;
constexpr int kSize  = 64;
constexpr int kDraws = 256;

/**
 * @brief Create a path without inheriting prepared geometry from another renderer.
 * @param kind Rectangle, curved outline, crossing lines, hole or boolean difference.
 * @param phase Changes the coordinates by a representable subpixel offset.
 * @return Uncached path.
 */
Path Shape(int kind, int phase) {
    Path         path;
    const double x = 3 + (phase % 64) / 16.;
    const double y = 3 + (phase / 64) / 16.;
    if (kind == 0) {
        path.AddRectangle({x, y}, 52, 50);
    } else if (kind == 2) {
        path.MoveTo({x, y});
        path.LineTo({58, 54});
        path.LineTo({27, 2});
        path.LineTo({4, 53});
        path.LineTo({60, 13});
        path.Close();
    } else {
        path.MoveTo({x, 30});
        path.CubicTo({x, y}, {58, y}, {58, 30});
        path.CubicTo({58, 62}, {x, 62}, {x, 30});
        path.Close();
        if (kind == 4) {
            /*
             * Solve outside the timing window. Every backend receives the same
             * curved boundary and independent inner loop, including its fill rule.
             */
            Path aperture;
            aperture.MoveTo({18, 29});
            aperture.QuadraticTo({29, 5}, {43, 29});
            aperture.QuadraticTo({29, 55}, {18, 29});
            aperture.Close();
            return CombinePaths(path, aperture, PathOperation::DIFFERENCE);
        }
        if (kind == 3) {
            path.AddRectangle({20, 18}, 21, 22);
            path.SetFillRule(FillRule::EVEN_ODD);
        }
    }
    return path;
}

/**
 * @brief Rebuild the public path from the same uncached commands supplied to both references.
 * @param path Source geometry.
 * @return Independent path with no retained raster data.
 */
Path Rebuild(const Path& path) {
    Path result;
    result.ReserveCommands(path.Commands().size());
    result.SetFillRule(path.ResolveFillRule());
    for (const auto& command : path.Commands()) {
        const auto& [a, b, c] = command.points_;
        switch (command.verb_) {
        case PathVerb::MOVE:      result.MoveTo(a); break;
        case PathVerb::LINE:      result.LineTo(a); break;
        case PathVerb::QUADRATIC: result.QuadraticTo(a, b); break;
        case PathVerb::CUBIC:     result.CubicTo(a, b, c); break;
        case PathVerb::CLOSE:     result.Close(); break;
        }
    }
    return result;
}

/**
 * @brief Time identical fills and rotate renderer order for every sample.
 * @param kind Geometry index.
 * @param aa Whether to use grayscale coverage.
 * @param retained Whether the path is prepared once outside the timed region.
 * @param streaming Whether rebuilt coordinates must change between frames.
 * @return Skia and Cairo times divided by the Picasso time, in that order.
 * @throws std::runtime_error If an image target could not be rendered.
 */
std::array<double, 2> Compare(int kind, bool aa, bool retained, bool streaming) {
    constexpr int     kWarmup = 6, kFrames = 21;
    std::vector<Path> paths;
    paths.reserve(kDraws);
    for (int i = 0; i < kDraws; ++i) {
        paths.push_back(Shape(kind, i));
    }
    Image  image(kSize, kSize);
    Canvas canvas(image);
    Paint  paint;
    paint.SetColor(0xffffffff);
    paint.SetAntialias(aa);

    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(kSize, kSize));
    if (!surface) {
        throw std::runtime_error("Skia surface allocation failed");
    }
    auto*   sk = surface->getCanvas();
    SkPaint ink;
    ink.setColor(SK_ColorWHITE);
    ink.setAntiAlias(aa);
    const auto path = Reference(paths.front(), paths.front().ResolveFillRule());

    std::unique_ptr<cairo_surface_t, decltype(&cairo_surface_destroy)> target(
        cairo_image_surface_create(CAIRO_FORMAT_ARGB32, kSize, kSize), cairo_surface_destroy);
    std::unique_ptr<cairo_t, decltype(&cairo_destroy)> context(
        cairo_create(target.get()), cairo_destroy);
    auto* cr = context.get();
    cairo_set_source_rgba(cr, 1, 1, 1, 1);
    cairo_set_antialias(cr, aa ? CAIRO_ANTIALIAS_GRAY : CAIRO_ANTIALIAS_NONE);
    if (retained) {
        Record(cr, paths.front());
    }

    /*
     * All surfaces are CPU-resident. Clear once before each frame outside the
     * timed region. The retained case uses fill_preserve on Cairo, avoiding
     * an append or a copy in the loop. The changing case includes path setup
     * on every backend and uses all 256 distinct coordinate pairs.
     */
    using Clock = std::chrono::steady_clock;
    std::array<std::array<double, kFrames>, 3> times{};
    for (int frame = 0; frame < kWarmup + kFrames; ++frame) {
        /*
         * Prepare a fresh batch for all renderers before starting any clock.
         * The phase advances by one disjoint range per frame, including warmup.
         */
        if (streaming && frame != 0) {
            for (int i = 0; i < kDraws; ++i) {
                paths[i] = Shape(kind, frame * kDraws + i);
            }
        }
        canvas.Clear();
        sk->clear(SK_ColorTRANSPARENT);
        cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
        cairo_paint(cr);
        cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
        for (int step = 0; step < 3; ++step) {
            const int  id    = (step + frame) % 3;
            const auto start = Clock::now();
            if (id == 0) {
                for (const auto& source : paths) {
                    if (retained) {
                        canvas.Draw(paths.front(), paint);
                    } else {
                        canvas.Draw(Rebuild(source), paint);
                    }
                }
            } else if (id == 1) {
                for (const auto& source : paths) {
                    if (retained) {
                        sk->drawPath(path, ink);
                    } else {
                        sk->drawPath(Reference(source, source.ResolveFillRule()), ink);
                    }
                }
            } else {
                for (const auto& source : paths) {
                    if (retained) {
                        cairo_fill_preserve(cr);
                    } else {
                        Record(cr, source);
                        cairo_fill(cr);
                    }
                }
            }
            const auto elapsed =
                std::chrono::duration<double, std::micro>(Clock::now() - start).count();
            if (frame >= kWarmup) {
                times[id][frame - kWarmup] = elapsed / kDraws;
            }
        }
        if (cairo_status(cr) != CAIRO_STATUS_SUCCESS ||
            cairo_surface_status(target.get()) != CAIRO_STATUS_SUCCESS) {
            throw std::runtime_error("Cairo CPU drawing failed");
        }
    }
    for (auto& row : times) {
        std::ranges::sort(row);
    }
    const double native = times[0][kFrames / 2], skia = times[1][kFrames / 2],
                 cairo = times[2][kFrames / 2];
    constexpr std::array labels{"rectangle", "cubic", "crossing", "hole", "boolean"};
    std::printf(
        "%s,%d,%d,%.6f,%.6f,%.6f,%.4f,%.4f\n",
        labels[kind],
        aa,
        retained,
        native,
        skia,
        cairo,
        skia / native,
        cairo / native);
    return {skia / native, cairo / native};
}
}

/**
 * @brief Run both path lifetimes with and without antialiasing.
 * @param argc Number of arguments.
 * @param argv Optional --streaming, --require-skia and --require-3x switches.
 * @return Two for invalid arguments, one for a missed target, zero otherwise.
 */
int main(int argc, char** argv) {
    /*
     * Keep the original two-reference threshold independent of the strict
     * Skia win. Streaming measures rebuilt paths only.
     */
    bool requireBoth = false, requireSkia = false, streaming = false;
    for (int index = 1; index < argc; ++index) {
        const std::string_view flag(argv[index]);
        if (flag == "--require-3x") {
            requireBoth = true;
        } else if (flag == "--require-skia") {
            requireSkia = true;
        } else if (flag == "--streaming") {
            streaming = true;
        } else {
            return 2;
        }
    }

    /*
     * Always emit the complete matrix, even when an earlier sample missed a target.
     */
    std::puts("shape,aa,retained,picasso_us,skia_us,cairo_us,skia_ratio,cairo_ratio");
    bool pass = true;
    for (int kind = 0; kind < 5; ++kind) {
        for (bool aa : {false, true}) {
            for (bool retained : {true, false}) {
                if (streaming && retained) {
                    continue;
                }
                const auto [skia, cairo] = Compare(kind, aa, retained, streaming);
                pass &= (!requireSkia || skia > 1) && (!requireBoth || std::min(skia, cairo) >= 3);
            }
        }
    }
    return pass ? 0 : 1;
}
