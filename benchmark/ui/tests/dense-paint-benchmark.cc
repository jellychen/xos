/**
 * @file dense-paint-benchmark.cc
 * @brief Measures large visible grids on raster surfaces and native windows.
 */

#include "ui/backend/application.h"
#include "ui/backend/window-options.h"
#include "ui/renderer/tile/tile-cache.h"
#include "ui/view/views.h"
#include "ui/view/base/element-draw-timing.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPictureRecorder.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSurface.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iomanip>
#include <memory>
#include <numeric>
#include <ostream>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::UI {
namespace {

/**
 * @brief Width of the element grid in cells.
 */
constexpr int kColumns = 200;

/**
 * @brief Height of the element grid in cells.
 */
constexpr int kDefaultRows = 100;

/**
 * @brief Width and height of each element in logical pixels.
 */
constexpr int kSide = 8;

/**
 * @brief Number of physical pixels per logical pixel.
 */
constexpr int kScale = 2;

/**
 * @brief Measured frame count for each scene.
 */
constexpr int kFrames = 160;

/**
 * @brief Position a leaf so every cell is visible and exactly fills its own grid space.
 * @param leaf Element to position.
 * @param column Zero-based horizontal cell number.
 * @param row Zero-based vertical cell number.
 * @param width Cell width in logical pixels.
 * @param height Cell height in logical pixels.
 */
void Place(Element& leaf, int column, int row, float width = kSide, float height = kSide) {
    leaf.EditLayout([=](YGNodeRef node) {
        YGNodeStyleSetPositionType(node, YGPositionTypeAbsolute);
        YGNodeStyleSetPosition(node, YGEdgeLeft, column * width);
        YGNodeStyleSetPosition(node, YGEdgeTop, row * height);
        YGNodeStyleSetWidth(node, width);
        YGNodeStyleSetHeight(node, height);
    });
}

/**
 * @brief Convert a measured interval to fractional milliseconds.
 * @param duration Elapsed monotonic time.
 * @return Duration in milliseconds.
 */
double Millis(Window::Clock::duration duration) {
    return std::chrono::duration<double, std::milli>(duration).count();
}

/**
 * @brief Print a sorted distribution for one native frame phase.
 * @param output Stream receiving measurements.
 * @param label Phase name.
 * @param samples Exactly one sample for each benchmark frame.
 * @param budget Reference period of the current output, in milliseconds.
 */
void ReportNativeSamples(
    std::ostream&                output,
    std::string_view             label,
    std::array<double, kFrames>& samples,
    double                       budget) {
    std::ranges::sort(samples);
    const auto late = samples.end() - std::ranges::upper_bound(samples, budget);
    output << label << " (ms)  p50 " << samples[kFrames / 2] << "  p95 "
           << samples[kFrames * 95 / 100 - 1] << "  max " << samples.back() << "  over " << budget
           << " ms " << late << '\n';
}

/**
 * @brief Correlate long submission intervals with native tick and drawing timings.
 * @param output Stream receiving the longest interval and all others above the threshold.
 * @param timeline Last warmup submission followed by at least one measured submission.
 * @param period Output period in milliseconds.
 */
void ReportDenseFramePacing(
    std::ostream&                    output,
    std::span<const FrameSubmission> timeline,
    double                           period) {
    const auto  budget   = period * 1.5;
    std::size_t observed = 0;
    std::size_t relayed  = 0;
    std::size_t longest  = 1;
    for (std::size_t index = 1; index < timeline.size(); ++index) {
        const auto& tick = timeline[index].display_tick_;
        if (tick) {
            ++observed;
            relayed += tick->posted_.has_value();
        }
        if (timeline[index].submitted_ - timeline[index - 1].submitted_ >
            timeline[longest].submitted_ - timeline[longest - 1].submitted_) {
            longest = index;
        }
    }
    output << "Native tick timings: " << observed << '/' << timeline.size() - 1 << " sampled, "
           << relayed << " relayed from a worker\n";
    for (std::size_t index = 1; index < timeline.size(); ++index) {
        const auto& previous = timeline[index - 1];
        const auto& frame    = timeline[index];
        const auto  interval = Millis(frame.submitted_ - previous.submitted_);
        if (interval <= budget && index != longest) {
            continue;
        }
        output << (index == longest ? "Longest" : "Long") << " submission interval sample " << index
               << ": " << interval << " ms";
        if (const auto& tick = frame.display_tick_) {
            output << ", submit to next request " << Millis(tick->requested_ - previous.submitted_)
                   << " ms, request to tick receipt " << Millis(tick->received_ - tick->requested_)
                   << " ms, tick receipt to draw " << Millis(frame.draw_started_ - tick->received_)
                   << " ms";
            if (tick->posted_) {
                output << ", worker queue to UI " << Millis(tick->received_ - *tick->posted_)
                       << " ms";
            }
            if (const auto& prior = previous.display_tick_) {
                output << ", UI tick interval " << Millis(tick->received_ - prior->received_)
                       << " ms";
                if (prior->posted_.has_value() != tick->posted_.has_value()) {
                    output << ", native tick delivery changed";
                } else if (prior->native_time_us_ && tick->native_time_us_ &&
                           *tick->native_time_us_ >= *prior->native_time_us_) {
                    output << ", native timestamp interval "
                           << (*tick->native_time_us_ - *prior->native_time_us_) / 1000.0 << " ms";
                }
            }
        }
        output << ", acquire " << Millis(frame.surface_ready_ - frame.draw_started_) << " ms, draw "
               << Millis(frame.draw_finished_ - frame.surface_ready_) << " ms, submit "
               << Millis(frame.submitted_ - frame.draw_finished_) << " ms\n";
    }
}

/**
 * @brief Run a dense scene and verify that Skia filled every cell.
 * @param custom True to call actual custom draw callbacks and change every cell each frame.
 * @param rows Number of grid rows in the test scene.
 * @param output Stream receiving frame times.
 * @return True when all visible elements rendered for the measured frames.
 */
bool RunScene(bool custom, int rows, std::ostream& output) {
    using Milliseconds = std::chrono::duration<double, std::milli>;
    ElementGroup root;
    const auto   viewport = SkSize::Make(kColumns * kSide, rows * kSide);
    const auto   surface  = SkSurfaces::Raster(
        SkImageInfo::MakeN32Premul(kColumns * kSide * kScale, rows * kSide * kScale));
    if (!surface) {
        return false;
    }

    std::size_t draws      = 0;
    SkColor     frameColor = SK_ColorRED;
    std::vector<CanvasView*> canvases;
    if (custom) {
        canvases.reserve(kColumns * rows);
    }
    for (int row = 0; row < rows; ++row) {
        for (int column = 0; column < kColumns; ++column) {
            std::shared_ptr<Element> element;
            if (custom) {
                auto canvas = std::make_shared<CanvasView>();
                canvas->SetDrawHandler([&](SkCanvas& target, const SkRect& bounds) {
                    SkPaint paint;
                    paint.setColor(frameColor);
                    target.drawRect(bounds, paint);
                    ++draws;
                });
                canvases.push_back(canvas.get());
                element = std::move(canvas);
            } else {
                element = std::make_shared<Element>();
                element->SetBackground(SK_ColorBLUE);
            }
            Place(*element, column, row);
            if (!root.AddChild(std::move(element))) {
                return false;
            }
        }
    }

    auto& canvas = *surface->getCanvas();
    canvas.scale(kScale, kScale);
    const auto paint = [&] {
        root.Layout(viewport);
        canvas.clear(SK_ColorTRANSPARENT);
        root.Paint(canvas);
    };
    paint();
    std::array<double, kFrames> times{};
    for (int frame = 0; frame < kFrames; ++frame) {
        draws            = 0;
        frameColor       = frame % 2 == 0 ? SK_ColorRED : SK_ColorGREEN;
        const auto start = Window::Clock::now();
        for (auto* view : canvases) {
            view->RequestDraw();
        }
        paint();
        times[frame] = Milliseconds(Window::Clock::now() - start).count();
        if (custom && draws != kColumns * rows) {
            return false;
        }
    }

    SkPixmap pixels;
    if (!surface->peekPixels(&pixels)) {
        return false;
    }
    const auto expected = custom ? frameColor : SK_ColorBLUE;
    for (int row = 0; row < rows; ++row) {
        for (int column = 0; column < kColumns; ++column) {
            if (pixels.getColor((column * kSide + 1) * kScale, (row * kSide + 1) * kScale) !=
                expected) {
                return false;
            }
        }
    }

    std::sort(times.begin(), times.end());
    const auto misses =
        std::ranges::count_if(times, [](double elapsed) { return elapsed > 1000.0 / 60; });
    output << (custom ? "Changing custom draws" : "Solid elements") << "  " << kColumns * rows
           << " visible, " << kFrames << " frames at " << kScale << "x (ms)  " << std::fixed
           << std::setprecision(2) << "p50 " << times[kFrames / 2] << "  p95 "
           << times[kFrames * 95 / 100 - 1] << "  max " << times.back() << "  over 16.67 ms "
           << misses << '\n';
    return true;
}

/**
 * @brief Count raw tile recording callbacks independently of CanvasView's own layer cache.
 */
class TileViewportProbe final : public Element {
public:

    /**
     * @brief Record the test cell on the active tile canvas.
     */
    std::function<void(SkCanvas&, const SkRect&)> draw_;

    /**
     * @brief Report changed cell pixels through the ordinary view-tree damage path.
     */
    void RequestDraw() noexcept {
        const auto bounds = GetBounds();
        InvalidatePaint(SkRect::MakeWH(bounds.width(), bounds.height()));
    }

private:

    /**
     * @brief Paint after the tile cache has chosen this cell for recording.
     * @param canvas Tile recorder or direct test canvas.
     * @param bounds Cell-local logical bounds.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override { draw_(canvas, bounds); }
};

/**
 * @brief Measure a small moving viewport over a tiled scene with many custom draw callbacks.
 * @param output Stream receiving initial draw, scrolling and content update timings.
 * @return True when each viewport contains the expected scene pixels.
 */
bool CheckTileViewportWork(std::ostream& output) {
    constexpr int kRows   = 250;
    constexpr int kWidth  = 384;
    constexpr int kHeight = 320;
    constexpr std::array kChangedCells{SkIPoint::Make(1, 1), SkIPoint::Make(14, 14)};
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(kWidth, kHeight));
    if (!surface) {
        return false;
    }
    std::size_t draws = 0;
    bool        alternate = false;
    bool        alternateSparse = false;
    const auto color = [&](int row, int column) {
        const auto changed =
            alternateSparse && std::ranges::find(kChangedCells, SkIPoint::Make(column, row)) !=
                                   kChangedCells.end();
        return (row + column + alternate + changed) % 2 == 0 ? SK_ColorBLUE : SK_ColorGREEN;
    };
    ElementGroup root;
    for (int row = 0; row < kRows; ++row) {
        for (int column = 0; column < kColumns; ++column) {
            auto cell = std::make_shared<TileViewportProbe>();
            cell->draw_ = [&, row, column](SkCanvas& canvas, const SkRect& bounds) {
                SkPaint paint;
                paint.setColor(color(row, column));
                canvas.drawRect(bounds, paint);
                ++draws;
            };
            Place(*cell, column, row);
            if (!root.AddChild(std::move(cell))) {
                return false;
            }
        }
    }
    root.SetTileCaching(true);
    root.Layout(SkSize::Make(kColumns * kSide, kRows * kSide));
    const auto viewport = SkISize::Make(kWidth, kHeight);
    const auto draw = [&](int row, int column, double& time, std::size_t& callbacks, SkISize size) {
        const int width  = size.width();
        const int height = size.height();
        auto&     canvas = *surface->getCanvas();
        canvas.clear(SK_ColorTRANSPARENT);
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.clipIRect(SkIRect::MakeWH(width, height));
        canvas.scale(kScale, kScale);
        canvas.translate(-column * kSide, -row * kSide);
        draws            = 0;
        const auto start = Window::Clock::now();
        root.Paint(canvas);
        time      = Millis(Window::Clock::now() - start);
        callbacks = draws;
        SkPixmap pixels;
        return surface->peekPixels(&pixels) && pixels.getColor(1, 1) == color(row, column) &&
               pixels.getColor(width - 1, height - 1) ==
                   color(
                       row + (height - 1) / (kSide * kScale),
                       column + (width - 1) / (kSide * kScale));
    };

    double      first   = 0;
    std::size_t initial = 0;
    if (!draw(0, 0, first, initial, viewport)) {
        return false;
    }
    output << "First tiled viewport over " << kColumns * kRows << " elements (ms) " << first
           << ", draw callbacks " << initial << '\n';
    constexpr int kAlignedExtent = 256;
    if (!draw(64, 64, first, initial, SkISize::Make(kAlignedExtent, kAlignedExtent))) {
        return false;
    }
    output << "Tile-aligned viewport draw callbacks " << initial << '\n';
    constexpr int kCellsPerTile = kAlignedExtent / (kSide * kScale);
    if (initial != kCellsPerTile * kCellsPerTile) {
        return false;
    }
    for (const bool changing : {false, true}) {
        std::array<double, kFrames>      elapsed{};
        std::array<std::size_t, kFrames> callbacks{};
        for (int frame = 0; frame < kFrames; ++frame) {
            if (changing) {
                alternate = !alternate;
                if (!root.SetCornerRadius(alternate ? .25f : 0.f)) {
                    return false;
                }
            }
            const int row    = frame * 5 % (kRows - kHeight / (kSide * kScale));
            const int column = frame * 7 % (kColumns - kWidth / (kSide * kScale));
            if (!draw(row, column, elapsed[frame], callbacks[frame], viewport)) {
                return false;
            }
        }
        ReportNativeSamples(output, changing ? "Changed tiled viewport" : "Panning tiled viewport",
                            elapsed, 1000.0 / 60);
        output << "Maximum viewport draw callbacks " << *std::ranges::max_element(callbacks) << '\n';
    }

    // This transparent relay lets the comparison submit the old bounding rectangle through the
    // same view-tree path, without changing what either of the two cases draws.
    const auto relay = std::make_shared<CanvasView>();
    const auto combined = SkRect::MakeLTRB(kSide, kSide, 15 * kSide, 15 * kSide);
    Place(*relay, 0, 0);
    if (!relay->SetSize(SkSize::Make(combined.right(), combined.bottom())) ||
        !root.AddChild(relay)) {
        return false;
    }
    root.Layout(SkSize::Make(kColumns * kSide, kRows * kSide));
    if (!draw(0, 0, first, initial, viewport) || !draw(0, 0, first, initial, viewport)) {
        return false;
    }
    const auto children = root.GetChildren();
    const auto changedPixelsMatch = [&] {
        SkPixmap pixels;
        return surface->peekPixels(&pixels) &&
               std::ranges::all_of(kChangedCells, [&](const auto& cell) {
                   return pixels.getColor(
                              (cell.x() * kSide + kSide / 2) * kScale,
                              (cell.y() * kSide + kSide / 2) * kScale) == color(cell.y(), cell.x());
               });
    };
    std::array<std::array<double, kFrames>, 2> elapsed{};
    std::array<std::size_t, 2> peak{};
    for (int frame = 0; frame < kFrames; ++frame) {
        // Alternate the case order so color and execution order do not favor either mode.
        for (int pass = 0; pass < 2; ++pass) {
            const auto mode = (frame + pass) % 2;
            alternateSparse = !alternateSparse;
            if (mode == 0) {
                relay->RequestDraw(combined);
            } else {
                for (const auto& cell : kChangedCells) {
                    static_cast<TileViewportProbe&>(*children[cell.y() * kColumns + cell.x()])
                        .RequestDraw();
                }
            }
            std::size_t callbacks = 0;
            if (!draw(0, 0, elapsed[mode][frame], callbacks, viewport) || !changedPixelsMatch()) {
                return false;
            }
            peak[mode] = std::max(peak[mode], callbacks);
        }
    }
    ReportNativeSamples(output, "Same tile, combined damage", elapsed[0], 1000.0 / 60);
    ReportNativeSamples(output, "Same tile, separate damage", elapsed[1], 1000.0 / 60);
    output << "Maximum same-tile draw callbacks " << peak[0] << " combined, " << peak[1]
           << " separate\n";

    constexpr int kAwayColumn = 64;
    if (!draw(0, kAwayColumn, first, initial, viewport)) {
        return false;
    }
    std::array<double, kFrames> revisits{};
    std::size_t                 peakRevisit = 0;
    for (auto& revisit : revisits) {
        alternateSparse = !alternateSparse;
        for (const auto& cell : kChangedCells) {
            static_cast<TileViewportProbe&>(*children[cell.y() * kColumns + cell.x()])
                .RequestDraw();
        }
        std::size_t callbacks = 0;
        if (!draw(0, kAwayColumn, first, callbacks, viewport) || callbacks != 0 ||
            !draw(0, 0, revisit, callbacks, viewport) || !changedPixelsMatch()) {
            return false;
        }
        peakRevisit = std::max(peakRevisit, callbacks);
    }
    ReportNativeSamples(output, "Return to an updated offscreen tile", revisits, 1000.0 / 60);
    output << "Maximum draw callbacks on return " << peakRevisit << '\n';
    return peak[1] > 0 && peak[1] < peak[0] && peakRevisit == peak[1];
}

}

/**
 * @brief Benchmark both solid geometry and actively changing custom draw callbacks.
 * @param output Stream receiving frame times.
 * @param extended True for the fifty-thousand-element scene.
 * @return True when both raster scenes pass all pixel and draw-count checks.
 */
bool CheckDensePaint(std::ostream& output, bool extended) {
    const auto rows = extended ? 250 : kDefaultRows;
    return RunScene(false, rows, output) && RunScene(true, rows, output);
}

/**
 * @brief Compare Yoga and full element layout during dense flex reflow.
 * @param output Stream receiving resize and row-geometry timings.
 * @return True when the view bounds reflect both constraint and style changes.
 */
bool CheckDenseLayout(std::ostream& output) {
    using Milliseconds = std::chrono::duration<double, std::milli>;
    constexpr int kRows = 250;
    constexpr int kCount = kColumns * kRows;
    constexpr int kSamples = 48;
    constexpr float kWidth = kColumns * kSide;
    constexpr float kHeight = (kRows + 4) * kSide;
    bool valid = true;
    const auto flex = [](YGNodeRef node) {
        YGNodeStyleSetFlexDirection(node, YGFlexDirectionRow);
        YGNodeStyleSetFlexWrap(node, YGWrapWrap);
    };
    const auto sizeLeaf = [](YGNodeRef node) {
        YGNodeStyleSetWidth(node, kSide);
        YGNodeStyleSetHeight(node, kSide);
    };
    const auto measure = [&](std::string_view workload, const auto& run) {
        std::array<double, kSamples> samples{};
        for (int sample = 0; sample < kSamples; ++sample) {
            const auto begin = Window::Clock::now();
            run(sample % 2 == 0);
            samples[sample] = Milliseconds(Window::Clock::now() - begin).count();
        }
        std::ranges::sort(samples);
        output << workload << ", " << kCount << " flex items (ms)  " << std::fixed
               << std::setprecision(2) << "p50 " << samples[kSamples / 2] << "  p95 "
               << samples[kSamples * 95 / 100 - 1] << "  max " << samples.back() << '\n';
    };
    const auto measureYogaResize = [&](std::string_view workload, int styledStride) {
        std::unique_ptr<YGNode, decltype(&YGNodeFreeRecursive)> root(YGNodeNew(), YGNodeFreeRecursive);
        flex(root.get());
        for (int index = 0; index < kCount; ++index) {
            auto* node = YGNodeNew();
            sizeLeaf(node);
            if (styledStride > 0 && index % styledStride == 0) {
                YGNodeStyleSetMargin(node, YGEdgeStart, 1.25f);
                YGNodeStyleSetMargin(node, YGEdgeHorizontal, 0.5f);
                YGNodeStyleSetPosition(node, YGEdgeTop, -0.25f);
                YGNodeStyleSetPadding(node, YGEdgeBottom, 0.75f);
                YGNodeStyleSetBorder(node, YGEdgeBottom, 0.25f);
            }
            YGNodeInsertChild(root.get(), node, index);
        }
        const auto* last = YGNodeGetChild(root.get(), kCount - 1);
        YGNodeCalculateLayout(root.get(), kWidth, kHeight, YGDirectionLTR);
        const auto lastTop = YGNodeLayoutGetTop(last);
        measure(workload, [&](bool narrow) {
            const auto width = narrow ? kWidth - 2 * kSide : kWidth;
            YGNodeCalculateLayout(root.get(), width, kHeight, YGDirectionLTR);
            valid = valid && YGNodeLayoutGetWidth(root.get()) == width &&
                    (narrow ? YGNodeLayoutGetTop(last) > lastTop
                            : YGNodeLayoutGetTop(last) == lastTop);
        });
    };
    measureYogaResize("Yoga viewport resize", 0);
    measureYogaResize("Yoga viewport resize with styled edges on 25% of items", 4);
    measureYogaResize("Yoga viewport resize with styled edges on all items", 1);

    ElementGroup root;
    root.EditLayout(flex);
    for (int index = 0; index < kCount; ++index) {
        auto leaf = std::make_shared<CanvasView>();
        leaf->EditLayout(sizeLeaf);
        if (!root.AddChild(std::move(leaf))) {
            return false;
        }
    }
    const auto first = root.GetChildren().front();
    const auto last = root.GetChildren().back();
    const auto viewport = SkSize::Make(kWidth, kHeight);
    root.Layout(viewport);
    const auto bottom = last->GetBounds().top();
    measure("Element viewport resize", [&](bool narrow) {
        const auto width = narrow ? kWidth - 2 * kSide : kWidth;
        root.Layout(SkSize::Make(width, kHeight));
        valid = valid && root.GetBounds().width() == width &&
                (narrow ? last->GetBounds().top() > bottom : last->GetBounds().top() == bottom);
    });
    measure("Element row-height edit", [&](bool taller) {
        const auto height = taller ? 2 * kSide : kSide;
        first->EditLayout([=](YGNodeRef node) { YGNodeStyleSetHeight(node, height); });
        root.Layout(viewport);
        valid = valid && first->GetBounds().height() == height &&
                last->GetBounds().top() == bottom + height - kSide;
    });
    return valid;
}

/**
 * @brief Exercise a fully visible grid through the real native window and its display clock.
 * @param app Application driving native presentation.
 * @param output Stream receiving build, layout, frame and submission timings.
 * @param extended True to use fifty thousand elements instead of twenty thousand.
 * @param mode Requested Skia backend for the native window.
 * @param scene Custom drawing, solid fills, localized damage or the interactive tiled grid.
 * @return True when the measured frames used the requested workload and rendering mode.
 */
bool CheckNativeDensePaint(
    Application&     app,
    std::ostream&    output,
    bool             extended,
    RenderMode       mode,
    std::string_view scene) {
    using Clock = Window::Clock;
    using namespace std::chrono_literals;
    constexpr int kWidth    = 800;
    constexpr int kHeight   = 500;
    constexpr int kWarmup   = 12;
    const bool    show      = scene == "show";
    const bool    secondary = scene == "secondary-damage";
    const bool    damage    = show || secondary || scene == "damage" || scene == "shared-tiles";
    const bool    independent = scene == "independent-fades";
    const bool    animated  = independent || scene == "animated-fills";
    const bool    custom    = scene != "fills" && !animated;
    const auto    rows      = extended ? 250 : kDefaultRows;
    const auto    cells     = static_cast<std::size_t>(kColumns * rows);
    const auto    viewport = SkSize::Make(kWidth, kHeight);

    const WindowOptions options{
        .title_  = show ? "NXR · 50,000 个元素 · GPU Tile" : "NXR native dense rendering benchmark",
        .width_  = kWidth,
        .height_ = kHeight,
        .resizable_   = false,
        .render_mode_ = mode,
    };
    auto window = app.OpenWindow(options);
    if (!window) {
        output << "Could not create a native window in the requested rendering mode.\n";
        return false;
    }

    const auto                  buildStart = Clock::now();
    auto                        root       = std::make_shared<ElementGroup>();
    std::size_t                 draws      = 0;
    std::size_t                 dirtyDraws = 0;
    std::shared_ptr<CanvasView> dirty;
    std::vector<CanvasView*>    demoCells;
    std::vector<Element*>       animationTargets;
    if (animated) {
        animationTargets.reserve(cells);
    }
    int                         highlighted = (rows / 2) * kColumns + kColumns / 2;
    if (show || (custom && !damage)) {
        demoCells.reserve(cells);
    }
    auto       color = SK_ColorRED;
    const auto paint = [&](SkCanvas& canvas, const SkRect& bounds) {
        SkPaint fill;
        fill.setColor(color);
        canvas.drawRect(bounds, fill);
        ++draws;
    };
    for (int row = 0; row < rows; ++row) {
        for (int column = 0; column < kColumns; ++column) {
            std::shared_ptr<Element> cell;
            if (custom) {
                auto view = std::make_shared<CanvasView>();
                if (show || scene == "shared-tiles") {
                    view->SetLayerCachingEnabled(false);
                }
                if (show) {
                    const int                        index = row * kColumns + column;
                    constexpr std::array<SkColor, 4> palette{
                        0xff254f63, 0xff316c77, 0xff3c516d, 0xff52737e};
                    const auto tint = palette[(row / 10 + column / 10) % palette.size()];
                    view->SetDrawHandler([&, index, tint](SkCanvas& canvas, const SkRect& bounds) {
                        SkPaint fill;
                        fill.setColor(index == highlighted ? 0xffffca56 : tint);
                        canvas.drawRect(bounds.makeInset(0.25f, 0.25f), fill);
                    });
                    demoCells.push_back(view.get());
                } else if (!damage) {
                    view->SetDrawHandler(paint);
                    demoCells.push_back(view.get());
                } else if (row == rows / 2 && column == kColumns / 2) {
                    dirty = view;
                    view->SetDrawHandler([&](SkCanvas& canvas, const SkRect& bounds) {
                        ++dirtyDraws;
                        paint(canvas, bounds);
                    });
                } else {
                    view->SetDrawHandler([&](SkCanvas& canvas, const SkRect& bounds) {
                        SkPaint fill;
                        fill.setColor(0xff304060);
                        canvas.drawRect(bounds, fill);
                        ++draws;
                    });
                }
                cell = std::move(view);
            } else {
                cell = std::make_shared<Element>();
                cell->SetBackground((row + column) % 2 == 0 ? SK_ColorRED : SK_ColorBLUE);
                if (animated) {
                    animationTargets.push_back(cell.get());
                }
            }
            Place(
                *cell,
                column,
                row,
                kWidth / static_cast<float>(kColumns),
                kHeight / static_cast<float>(rows));
            if (!root->AddChild(std::move(cell))) {
                return false;
            }
        }
    }
    root->SetTileCaching(damage);
    const auto layoutStart = Clock::now();
    root->Layout(viewport);
    const auto attachStart = Clock::now();
    auto       host        = ElementHost::Attach(window, root);
    if (!host) {
        output << "Could not attach the dense view tree.\n";
        return false;
    }
    if (show) {
        root->AddEventListener("pointer-move", EventPhase::CAPTURE, [&](ViewEvent& event) {
            const auto& pointer = std::get<PointerEvent>(event.GetValue());
            const auto  column =
                std::clamp(static_cast<int>(pointer.x_ * kColumns / kWidth), 0, kColumns - 1);
            const auto row = std::clamp(static_cast<int>(pointer.y_ * rows / kHeight), 0, rows - 1);
            const auto index = row * kColumns + column;
            if (index != highlighted) {
                demoCells[highlighted]->RequestDraw();
                highlighted = index;
                demoCells[highlighted]->RequestDraw();
            }
        });
        app.Run();
        return true;
    }

    AnimationHandle playback;
    std::array<float, 3> previousOpacity{1, 1, 1};
    if (animated) {
        host->SetDrawTimingEnabled(true);
        if (independent) {
            for (std::size_t index = 0; index < animationTargets.size(); ++index) {
                const auto duration = 30s + std::chrono::seconds(index % 19);
                if (!animationTargets[index]->AnimateOpacity(.2f, duration, Easing{})) {
                    return false;
                }
            }
        } else {
            playback = Animate(*root, animationTargets, {.opacity_ = .2f},
                               {.duration_ = 60s, .easing_ = Easing{}});
            if (!playback) {
                return false;
            }
        }
    }
    // A second window can take focus while leaving the measured drawable visible.
    std::shared_ptr<Window> peer;
    if (secondary) {
        peer = app.OpenWindow({
            .title_       = "NXR native pacing peer",
            .width_       = 240,
            .height_      = 120,
            .resizable_   = false,
            .render_mode_ = RenderMode::CPU,
        });
        if (!peer) {
            output << "Could not open the second native window.\n";
            return false;
        }
    }

    std::array<double, kFrames>              drawing{};
    std::array<double, kFrames>              sampling{};
    std::array<double, kFrames>              painting{};
    std::array<double, kFrames>              submission{};
    std::array<double, kFrames>              work{};
    std::array<double, kFrames>              intervals{};
    std::array<std::size_t, kFrames>         drawCounts{};
    std::array<FrameSubmission, kFrames + 1> timeline{};
    WindowMetrics                            metrics{};
    Clock::time_point                        previous;
    double                                   firstFrame = 0;
    int                                      frames     = 0;
    int                                      paced      = 0;
    const auto watchdog = app.StartTimer(30s, false, [&] { app.Quit(); });
    if (!watchdog) {
        return false;
    }
    bool failed = false;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        const auto& bounds = root->GetBounds();
        const bool  validDraws =
            damage ? dirtyDraws == 1 && draws <= cells : !custom || draws == cells;
        if (!validDraws || frame.render_mode_ != mode || bounds.width() < kWidth ||
            bounds.height() < kHeight) {
            output << "Unexpected dense frame: " << draws << '/' << cells << " cells, "
                   << bounds.width() << 'x' << bounds.height() << " logical pixels.\n";
            failed = true;
            app.Quit();
            return;
        }
        if (frames == 0) {
            firstFrame = Millis(frame.submitted_ - attachStart);
        }
        metrics = frame.metrics_;
        if (frames >= kWarmup - 1) {
            timeline[frames - kWarmup + 1] = frame;
        }
        if (frames >= kWarmup) {
            const auto sample = frames - kWarmup;
            if (frame.display_paced_ &&
                (!frame.display_tick_ ||
                 frame.display_tick_->requested_ > frame.display_tick_->received_ ||
                 frame.display_tick_->received_ > frame.draw_started_ ||
                 (frame.display_tick_->posted_ &&
                  (*frame.display_tick_->posted_ < frame.display_tick_->requested_ ||
                   *frame.display_tick_->posted_ > frame.display_tick_->received_)))) {
                output << "Missing or unordered timing for native dense sample " << sample << '\n';
                failed = true;
                app.Quit();
                return;
            }
            if (animated) {
                const auto* timing = host->GetLastDrawTiming();
                const std::array opacity{
                    animationTargets.front()->GetOpacity(),
                    animationTargets[cells / 2]->GetOpacity(),
                    animationTargets.back()->GetOpacity()};
                if (!timing || opacity[0] >= previousOpacity[0] || opacity[1] >= previousOpacity[1] ||
                    opacity[2] >= previousOpacity[2] ||
                    (!independent && (opacity[0] != opacity[1] || opacity[0] != opacity[2]))) {
                    output << "Dense animation missed a sample or target.\n";
                    failed = true;
                    app.Quit();
                    return;
                }
                previousOpacity = opacity;
                sampling[sample] = Millis(timing->frame_update_);
                painting[sample] = Millis(timing->paint_);
            }
            drawing[sample]    = Millis(frame.draw_finished_ - frame.draw_started_);
            submission[sample] = Millis(frame.submitted_ - frame.draw_finished_);
            work[sample]       = Millis(frame.submitted_ - frame.draw_started_);
            intervals[sample]  = Millis(frame.submitted_ - previous);
            drawCounts[sample] = draws;
            paced += frame.display_paced_;
        }
        previous   = frame.submitted_;
        draws      = 0;
        dirtyDraws = 0;
        color      = color == SK_ColorRED ? SK_ColorBLUE : SK_ColorRED;
        if (++frames == kWarmup + kFrames) {
            app.Quit();
        } else if (dirty) {
            dirty->RequestDraw();
        } else {
            for (auto* view : demoCells) {
                view->RequestDraw();
            }
            if (demoCells.empty() && !animated) {
                window->RequestFrame();
            }
        }
    });
    app.Run();
    window->SetFrameSubmissionCallback({});
    app.CancelTimer(watchdog);
    if (peer) {
        peer->Close();
    }
    window->Close();
    if (failed) {
        return false;
    }
    if (frames != kWarmup + kFrames || paced != kFrames) {
        output << "Incomplete native dense sample: " << frames << " frames, " << paced << '/'
               << kFrames << " paced samples.\n";
        return false;
    }
    const auto hz   = metrics.refresh_hz_ > 0 ? metrics.refresh_hz_ : 60.0;
    const auto rate = 1000.0 * kFrames / std::accumulate(intervals.begin(), intervals.end(), 0.0);
    output << std::fixed << std::setprecision(2) << cells
           << (independent ? " visible elements with independent fade tracks, "
               : animated ? " visible elements animating opacity, "
               : damage ? " visible elements with one dirty view, "
               : custom ? " changing visible elements, "
                        : " visible solid elements, ")
           << (mode == RenderMode::GPU ? "GPU" : "CPU") << ", " << metrics.pixel_width_ << 'x'
           << metrics.pixel_height_ << " physical pixels, " << metrics.scale_ << "x, output " << hz
           << " Hz" << (metrics.refresh_hz_ > 0 ? "" : " (reference)") << '\n'
           << "Tree construction: " << Millis(layoutStart - buildStart)
           << " ms, initial Yoga layout: " << Millis(attachStart - layoutStart)
           << " ms, attach to first submit: " << firstFrame << " ms\n"
           << "Display-paced samples: " << paced << '/' << kFrames << ", effective rate: " << rate
           << " submits/s\n";
    if (damage) {
        std::ranges::sort(drawCounts);
        output << "Draw callbacks per frame  p50 " << drawCounts[kFrames / 2] << "  p95 "
               << drawCounts[kFrames * 95 / 100 - 1] << "  max " << drawCounts.back() << '\n';
    }
    if (animated) {
        ReportNativeSamples(output, "Animation sampling", sampling, 1000.0 / hz);
        ReportNativeSamples(output, "Scene painting", painting, 1000.0 / hz);
    }
    ReportNativeSamples(output, "Frame preparation and drawing", drawing, 1000.0 / hz);
    ReportNativeSamples(output, "Native submission", submission, 1000.0 / hz);
    ReportNativeSamples(output, "Total frame work", work, 1000.0 / hz);
    ReportNativeSamples(output, "Submission interval", intervals, 1500.0 / hz);
    ReportDenseFramePacing(output, timeline, 1000.0 / hz);
    return true;
}

/**
 * @brief Compare batched GPU fills with the same ordered rectangles submitted individually.
 * @param canvas Live native GPU canvas used to create the two compatible surfaces.
 * @return True if every pixel matches, including overlaps and custom drawing boundaries.
 */
bool CheckNativeSolidRects(SkCanvas& canvas) {
    constexpr int kWidth    = 92;
    constexpr int kHeight   = 72;
    const auto    info      = SkImageInfo::MakeN32Premul(kWidth, kHeight, SkColorSpace::MakeSRGB());
    const auto    target    = canvas.makeSurface(info);
    const auto    reference = canvas.makeSurface(info);
    if (!target || !reference || !target->recordingContext()) {
        return false;
    }
    auto& actual   = *target->getCanvas();
    auto& expected = *reference->getCanvas();
    for (auto* drawing : {&actual, &expected}) {
        drawing->clear(SK_ColorWHITE);
        drawing->translate(0.27f, 0.31f);
        drawing->scale(1.15f, 1.25f);
        drawing->clipRect(SkRect::MakeWH(80, 56));
    }
    ElementGroup root;
    const auto   draw = [&](std::shared_ptr<Element> element, SkRect bounds, SkColor color) {
        element->EditLayout([&](YGNodeRef node) {
            YGNodeStyleSetPositionType(node, YGPositionTypeAbsolute);
            YGNodeStyleSetPosition(node, YGEdgeLeft, bounds.left());
            YGNodeStyleSetPosition(node, YGEdgeTop, bounds.top());
            YGNodeStyleSetWidth(node, bounds.width());
            YGNodeStyleSetHeight(node, bounds.height());
        });
        SkPaint paint;
        paint.setColor(color);
        paint.setAlphaf(paint.getAlphaf() * element->GetOpacity());
        expected.drawRect(bounds, paint);
        return root.AddChild(std::move(element));
    };
    const auto fill = [&](SkRect bounds, SkColor color, float opacity = 1.f) {
        auto element = std::make_shared<Element>();
        element->SetBackground(color);
        if (!element->SetOpacity(opacity)) {
            return false;
        }
        return draw(std::move(element), bounds, color);
    };
    for (int row = 0; row < 28; ++row) {
        for (int column = 0; column < 40; ++column) {
            const auto color = (row + column) % 2 == 0 ? 0xff234567 : 0xffd0a254;
            if (!fill(SkRect::MakeXYWH(column * 2, row * 2, 2, 2), color)) {
                return false;
            }
        }
    }
    auto overlay = std::make_shared<CanvasView>();
    overlay->SetDrawHandler([](SkCanvas& destination, const SkRect& bounds) {
        SkPaint paint;
        paint.setColor(SK_ColorGREEN);
        destination.drawRect(bounds.makeOutset(7, 7), paint);
        // Leave an extra save and changed state for the component's enclosing scope to restore.
        destination.save();
        destination.translate(7, -9);
        destination.clipRect(SkRect::MakeEmpty());
    });
    if (!draw(std::move(overlay), SkRect::MakeXYWH(3, 3, 20, 20), SK_ColorGREEN)) {
        return false;
    }
    for (int column = 0; column < 24; ++column) {
        if (!fill(SkRect::MakeXYWH(column, 5, 3, 5), column % 2 ? SK_ColorRED : SK_ColorBLUE)) {
            return false;
        }
    }
    if (!fill(SkRect::MakeXYWH(100, 100, 3, 3), SK_ColorBLACK) ||
        !fill(SkRect::MakeXYWH(2, 2, 15, 12), 0x800060c0)) {
        return false;
    }
    for (float opacity : {.37f, .5f, 0.f, .83f}) {
        for (int column = 0; column < 16; ++column) {
            if (!fill(SkRect::MakeXYWH(column + 5, 18, 7, 5),
                      column % 2 ? 0xffc57927 : 0xff214d9a, opacity)) {
                return false;
            }
        }
    }
    bool paintedOffscreen = false;
    auto offscreen        = std::make_shared<CanvasView>();
    offscreen->SetDrawHandler([&](SkCanvas&, const SkRect&) { paintedOffscreen = true; });
    if (!draw(std::move(offscreen), SkRect::MakeXYWH(100, 100, 3, 3), SK_ColorYELLOW)) {
        return false;
    }
    root.Layout(SkSize::Make(80, 56));
    root.Paint(actual);

    std::array<SkColor, kWidth * kHeight> actualPixels{};
    std::array<SkColor, kWidth * kHeight> expectedPixels{};
    return !paintedOffscreen &&
           target->readPixels(info, actualPixels.data(), info.minRowBytes(), 0, 0) &&
           reference->readPixels(info, expectedPixels.data(), info.minRowBytes(), 0, 0) &&
           actualPixels == expectedPixels;
}

namespace {

/**
 * @brief Compare sparse viewport recordings against drawing the same scene directly.
 * @param canvas Destination providing the raster or GPU backend for the test surfaces.
 * @return True when panning and offscreen changes preserve pixels and cache reuse.
 */
bool CheckClippedTileViewport(SkCanvas& canvas) {
    const auto info      = SkImageInfo::MakeN32Premul(192, 96, SkColorSpace::MakeSRGB());
    const auto target    = canvas.makeSurface(info);
    const auto reference = canvas.makeSurface(info);
    if (!target || !reference) {
        return false;
    }
    const auto bounds = SkRect::MakeWH(2304, 768);
    const std::array regions{
        SkRect::MakeXYWH(16, 16, 8, 8),
        SkRect::MakeXYWH(92, 36, 14, 10),
        SkRect::MakeXYWH(1616, 16, 148, 40),
    };
    std::array colors{SK_ColorRED, SK_ColorMAGENTA, SK_ColorGREEN};
    const auto draw = [&](SkCanvas& destination) {
        destination.drawColor(0xff17243a);
        SkPaint paint;
        for (std::size_t index = 0; index < colors.size(); ++index) {
            paint.setColor(colors[index]);
            destination.drawRect(regions[index], paint);
        }
    };
    Detail::TileCache cache;
    std::uint64_t     revision    = 1;
    std::size_t       recordings  = 0;
    std::size_t       lastRegions = 0;
    bool              clipped     = true;
    const auto        paint      = [&](SkCanvas& destination, std::span<const SkRect> tiles) {
        ++recordings;
        lastRegions = tiles.size();
        clipped &= !tiles.empty() && tiles.size() <= 4;
        draw(destination);
    };
    std::vector<SkColor> actual(info.width() * info.height());
    std::vector<SkColor> expected(actual.size());
    const auto compare = [&](float left) {
        auto& cached = *target->getCanvas();
        auto& direct = *reference->getCanvas();
        SkAutoCanvasRestore restoreCached(&cached, true);
        SkAutoCanvasRestore restoreDirect(&direct, true);
        for (auto* destination : {&cached, &direct}) {
            destination->clear(SK_ColorTRANSPARENT);
            destination->clipRect(SkRect::MakeXYWH(65, 0, 17, 96), SkClipOp::kDifference);
            destination->translate(.25f - left, .375f);
            destination->clipRect(bounds);
        }
        if (!cache.Draw(cached, bounds, revision, paint)) {
            return false;
        }
        draw(direct);
        return target->readPixels(info, actual.data(), info.minRowBytes(), 0, 0) &&
               reference->readPixels(info, expected.data(), info.minRowBytes(), 0, 0) &&
               actual == expected;
    };
    if (!compare(0) || recordings != 1 || !compare(1600) || recordings != 2 ||
        !compare(0) || recordings != 2 || !compare(1600)) {
        return false;
    }
    colors[0] = SK_ColorBLUE;
    cache.InvalidateRegion(regions[0], ++revision);
    if (!compare(1600) || recordings != 2) {
        return false;
    }
    colors[1] = SK_ColorTRANSPARENT;
    cache.InvalidateRegion(regions[1], ++revision);
    if (!compare(1600) || recordings != 2 || !compare(0) || recordings != 3 || lastRegions != 2 ||
        !compare(0) || recordings != 3) {
        return false;
    }
    // Consecutive revisions without a damage rectangle exercise clipped immediate painting.
    colors[0] = SK_ColorCYAN;
    ++revision;
    if (!compare(0) || recordings != 4) {
        return false;
    }
    colors[0] = SK_ColorYELLOW;
    ++revision;
    return compare(0) && recordings == 5 && compare(0) && recordings == 6 && compare(0) &&
           recordings == 6 && clipped;
}

/** A full CPU repaint must split into the same pixels as the normal tile path. */
bool CheckWholeTileRefresh(SkCanvas& canvas, bool dense) {
    const auto info = SkImageInfo::MakeN32Premul(720, 530, SkColorSpace::MakeSRGB());
    auto target = canvas.makeSurface(info);
    auto reference = canvas.makeSurface(info);
    if (!target || !reference) return false;
    const auto bounds = SkRect::MakeXYWH(8, 4, 547, 401);
    const auto marker = SkRect::MakeXYWH(204, 200, 28, 25);
    std::vector<SkColor> actual(720 * 530), expected(actual.size());
    Detail::TileCache cache;
    int calls = 0;
    bool rasterPass = false;
    const auto compare = [&](int revision, bool clipped = false) {
        auto& cached = *target->getCanvas();
        auto& direct = *reference->getCanvas();
        SkAutoCanvasRestore preserveCached(&cached, true);
        SkAutoCanvasRestore preserveDirect(&direct, true);
        for (auto* dest : {&cached, &direct}) {
            dest->clear(0xff142030);
            dest->translate(2.25f, 1.25f);
            dest->scale(1.25f, 1.25f);
            dest->clipRect(clipped ? marker : bounds);
        }
        const auto draw = [&](SkCanvas& drawing) {
            SkPaint fill;
            fill.setColor(revision == 1 ? SK_ColorRED : 0x8000ff00);
            drawing.drawRect(revision == 1 ? bounds : SkRect::MakeXYWH(245, 28, 310, 370), fill);
            if (dense) {
                fill.setColor(0xff556677);
                for (int i = 0; i < 9000; ++i) {
                    drawing.drawRect(SkRect::MakeXYWH(12 + i % 150 * 3, 8 + i / 150 * 3, 2, 2), fill);
                }
            }
            fill.setColor(revision >= 3 ? SK_ColorYELLOW : SK_ColorBLUE);
            drawing.drawRect(marker, fill);
        };
        if (!cache.Draw(cached, bounds, revision, [&](SkCanvas& drawing, auto) {
                ++calls;
                SkPixmap pixels;
                if (revision == 2 && drawing.peekPixels(&pixels)) rasterPass = true;
                draw(drawing);
            })) return false;
        draw(direct);
        return target->readPixels(info, actual.data(), info.minRowBytes(), 0, 0) &&
               reference->readPixels(info, expected.data(), info.minRowBytes(), 0, 0) &&
               actual == expected;
    };
    if (!compare(1) || !compare(1) || calls != 1 || !compare(2) ||
        rasterPass != (dense && canvas.recordingContext() == nullptr) ||
        !compare(2, true) || !compare(2) || calls != 2) return false;
    cache.InvalidateRegion(marker, 3);
    return compare(3) && compare(3) && calls == 3;
}

/** Exercise mixed edge sizes and ensure reusing storage never reuses old pixels. */
bool CheckTileBackingReuse(SkCanvas& canvas) {
    const auto info = SkImageInfo::MakeN32Premul(768, 512);
    auto target = canvas.makeSurface(info);
    if (!target) return false;
    auto& output = *target->getCanvas();
    ElementDrawTiming timing{};
    Detail::DrawObserverScope observe(&timing);
    Detail::TileCache cache;
    const auto visit = [&](int x, int y) {
        SkAutoCanvasRestore restore(&output, true);
        output.clipRect(SkRect::MakeWH(512, 512));
        output.translate(-512.f * x, -512.f * y);
        return cache.Draw(output, SkRect::MakeWH(4095, 4095), 1,
                          [](SkCanvas& drawing, auto) { drawing.drawColor(SK_ColorRED); });
    };
    for (int i = 0; i < 8; ++i) {
        if (!visit(i % 4, i / 4)) return false;
    }
    // Three clipped edge cells and one full cell enter an all-full pool.
    if (!visit(7, 7)) return false;
    const auto corner = timing.recycled_tiles_;
    cache.ReleaseBacking();
    // readPixels(N32) returns the Skia build's native byte order, which can be RGBA or BGRA.
    std::vector<SkPMColor> pixels(768 * 512);
    int step = 0;
    const auto draw = [&](int width, float scale) {
        SkAutoCanvasRestore restore(&output, true);
        output.clear(SK_ColorBLACK);
        output.scale(scale, scale);
        const bool sparse = (++step % 2) == 0;
        if (!cache.Draw(output, SkRect::MakeWH(width, 512), step, [&](SkCanvas& drawing, auto) {
                SkPaint paint;
                paint.setColor(sparse ? SK_ColorGREEN : SK_ColorRED);
                drawing.drawRect(SkRect::MakeWH(sparse ? 220 : width, 512), paint);
            }) || !target->readPixels(info, pixels.data(), info.minRowBytes(), 0, 0)) return false;
        const int painted = static_cast<int>((sparse ? 220 : width) * scale);
        const auto fill = SkPreMultiplyColor(sparse ? SK_ColorGREEN : SK_ColorRED);
        const auto empty = SkPreMultiplyColor(SK_ColorBLACK);
        for (int i = 0; i < 768 * 512; ++i) {
            if (pixels[i] != (i % 768 < painted ? fill : empty)) return false;
        }
        return true;
    };
    if (!draw(768, 1) || !draw(767, 1) || !draw(768, 1) || !draw(768, 1.25f) ||
        !draw(768, 1)) return false;
    const auto resized = timing.recycled_tiles_ - corner;
    std::printf("Tile reuse: corner %zu/1, resize and scale %zu/20\n", corner, resized);
    if (corner != 1 || resized != 20 || cache.GetBackingBytes() != 768 * 512 * 4) return false;
    // A native hide or memory pressure notification can arrive during recording.
    bool releasedDuringPaint = false;
    if (!cache.Draw(output, SkRect::MakeWH(766, 512), ++step, [&](SkCanvas& drawing, auto) {
            releasedDuringPaint = cache.ReleaseBacking() == 0;
            drawing.drawColor(SK_ColorBLUE);
        }) || !releasedDuringPaint || cache.GetBackingBytes() || cache.GetResidentTextureCount() ||
        !target->readPixels(info, pixels.data(), info.minRowBytes(), 0, 0) ||
        pixels[511 * 768 + 765] != SkPreMultiplyColor(SK_ColorBLUE)) return false;
    return draw(768, 1) && cache.GetBackingBytes() == 768 * 512 * 4;
}

/** Scroll a 64 MiB grid through a 1 MiB viewport and revisit evicted damage. */
bool CheckTileResidency(SkCanvas& canvas) {
    const auto info = SkImageInfo::Make(512, 512, kBGRA_8888_SkColorType, kPremul_SkAlphaType);
    const auto target = canvas.makeSurface(SkImageInfo::MakeN32Premul(512, 512));
    if (!target) return false;
    Detail::TileCache cache;
    const auto bounds = SkRect::MakeWH(4096, 4096);
    const auto patch = SkRect::MakeXYWH(250, 250, 12, 12);
    std::uint64_t revision = 1;
    int records = 0;
    ElementDrawTiming timing{};
    Detail::DrawObserverScope observe(&timing);
    std::vector<SkColor> pixels(512 * 512);
    const auto visit = [&](int page) {
        auto& output = *target->getCanvas();
        SkAutoCanvasRestore restore(&output, true);
        output.clear(SK_ColorBLACK);
        output.translate(-512.f * (page % 8), -512.f * (page / 8));
        const auto color = SkColorSetRGB(20 + page, 30 + page, 60 + page);
        const auto paint = [&](SkCanvas& drawing, std::span<const SkRect>) {
            ++records;
            drawing.drawColor(color);
            if (revision > 1) {
                SkPaint marker;
                marker.setColor(SK_ColorRED);
                drawing.drawRect(patch, marker);
            }
        };
        if (!cache.Draw(output, bounds, revision, paint) || cache.GetBackingBytes() > 8 * 1024 * 1024 ||
            !target->readPixels(info, pixels.data(), info.minRowBytes(), 0, 0)) return false;
        const auto expected = color;
        for (int y = 0; y < 512; ++y) {
            for (int x = 0; x < 512; ++x) {
                const bool marked = !page && revision > 1 && x >= 250 && x < 262 && y >= 250 && y < 262;
                const auto pixel = pixels[y * 512 + x];
                const auto wanted = marked ? SK_ColorRED : expected;
                if (pixel != wanted) return false;
            }
        }
        return true;
    };
    if (!visit(0)) return false;
    cache.InvalidateRegion(patch, ++revision);
    for (int i = 1; i < 64; ++i) {
        if (!visit(i)) return false;
    }
    const auto before = records;
    if (!visit(62) || !visit(63) || records != before || !visit(0) || records != before + 1 ||
        timing.recycled_tiles_ < 224 || cache.GetBackingBytes() != 8 * 1024 * 1024 ||
        (canvas.recordingContext() && cache.GetResidentTextureCount() != 32)) return false;
    std::printf("Tile residency: %zu bytes, %zu recycled backings, %zu textures\n",
                cache.GetBackingBytes(), timing.recycled_tiles_, cache.GetResidentTextureCount());
    const bool fallback = !cache.Draw(*target->getCanvas(), SkRect::MakeWH(4097, 4096),
                                      revision, [](SkCanvas&, auto) {});
    return fallback && !cache.GetBackingBytes() && !cache.GetResidentTextureCount() && visit(0);
}

/**
 * @brief Compare a strided GPU batch or raster viewport with direct drawing across revisions.
 * @param canvas Native device supplying the surfaces used for both drawing paths.
 * @return True when a full refresh, offscreen damage and backend switches preserve pixels.
 */
bool CheckTileBatchRefresh(SkCanvas& canvas) {
    const auto info = SkImageInfo::MakeN32Premul(1024, 1024);
    const auto target = canvas.makeSurface(info);
    const auto reference = canvas.makeSurface(info);
    const auto raster = SkSurfaces::Raster(info);
    if (!target || !reference || !raster) {
        return false;
    }
    const auto bounds = SkRect::MakeIWH(info.width(), info.height());
    const auto viewport = SkRect::MakeXYWH(128, 256, 512, 512);
    const auto marker = SkRect::MakeXYWH(17, 11, 24, 40);
    Detail::TileCache cache;
    SkColor background = SK_ColorBLUE;
    SkColor accent = SK_ColorRED;
    const auto draw = [&](SkCanvas& drawing) {
        drawing.drawColor(background);
        SkPaint paint;
        paint.setColor(accent);
        drawing.drawRect(marker, paint);
        for (int row = 0; row < 8; ++row) {
            for (int col = 0; col < 8; ++col) {
                paint.setColor(SkColorSetRGB(29 * col, 31 * row, 17));
                drawing.drawRect(SkRect::MakeXYWH(128 * col + 5, 128 * row + 7, 11, 10), paint);
            }
        }
    };
    std::vector<SkColor> actual(info.width() * info.height());
    std::vector<SkColor> expected(actual.size());
    const auto compare = [&](SkSurface& surface, const SkRect& clip, std::uint64_t revision) {
        auto& cached = *surface.getCanvas();
        auto& direct = *reference->getCanvas();
        SkAutoCanvasRestore restoreCached(&cached, true);
        SkAutoCanvasRestore restoreDirect(&direct, true);
        for (auto* destination : {&cached, &direct}) {
            destination->clear(SK_ColorTRANSPARENT);
            destination->clipRect(clip);
        }
        if (!cache.Draw(cached, bounds, revision, [&](SkCanvas& recorder, auto) {
                draw(recorder);
            })) {
            return false;
        }
        draw(direct);
        return surface.readPixels(info, actual.data(), info.minRowBytes(), 0, 0) &&
               reference->readPixels(info, expected.data(), info.minRowBytes(), 0, 0) &&
               actual == expected;
    };
    if (!compare(*target, bounds, 1) || !compare(*target, viewport, 1)) {
        return false;
    }
    background = SK_ColorYELLOW;
    if (!compare(*target, viewport, 2) || !compare(*target, bounds, 2)) {
        return false;
    }
    accent = SK_ColorGREEN;
    cache.InvalidateRegion(marker, 3);
    return compare(*target, viewport, 3) && compare(*target, bounds, 3) &&
           compare(*raster, viewport, 3) && compare(*target, bounds, 3);
}

/**
 * @brief Exercise tile-aligned and antialiased clips inside a translated Skia layer.
 * @param canvas Drawing device providing the CPU or GPU test surfaces.
 * @return True when the selected tiles preserve all visible pixels and skip adjacent tiles.
 */
bool CheckTileClipEdges(SkCanvas& canvas) {
    const auto info      = SkImageInfo::MakeN32Premul(192, 192, SkColorSpace::MakeSRGB());
    const auto target    = canvas.makeSurface(info);
    const auto reference = canvas.makeSurface(info);
    if (!target || !reference) {
        return false;
    }
    const auto bounds = SkRect::MakeXYWH(8, 16, 1568, 768);
    // A single fill gives the direct and cached paths the same clip coverage per pixel.
    const auto           draw = [](SkCanvas& destination) { destination.drawColor(SK_ColorGREEN); };
    std::vector<SkColor> actual(info.width() * info.height());
    std::vector<SkColor> expected(actual.size());
    // Cross one grid edge at a time so fractional coverage is compared along a straight edge.
    const std::array clips{
        SkRect::MakeLTRB(32, 24, 160, 152),
        SkRect::MakeLTRB(32, 24, 160.75f, 152),
        SkRect::MakeLTRB(32, 24, 160, 152.75f),
    };
    for (std::size_t index = 0; index < clips.size(); ++index) {
        Detail::TileCache cache;
        auto&             cached    = *target->getCanvas();
        auto&             direct    = *reference->getCanvas();
        const bool        antialias = index != 0;
        for (auto* destination : {&cached, &direct}) {
            destination->clear(SK_ColorTRANSPARENT);
            destination->saveLayer(SkRect::MakeXYWH(4, 4, 180, 172), nullptr);
            destination->clipRect(clips[index], SkClipOp::kIntersect, antialias);
            // The 128-pixel grid has boundaries at x=32/160 and y=24/152 on the device.
            destination->translate(-105.75f, -123.625f);
            destination->scale(1.25f, 1.25f);
            destination->clipRect(bounds);
        }
        std::size_t recordedTiles = 0;
        const bool  drawn =
            cache.Draw(cached, bounds, 1, [&](SkCanvas& recording, std::span<const SkRect> tiles) {
                recordedTiles = tiles.size();
                draw(recording);
            });
        draw(direct);
        cached.restore();
        direct.restore();
        if (!drawn || recordedTiles != (antialias ? 2U : 1U) ||
            !target->readPixels(info, actual.data(), info.minRowBytes(), 0, 0) ||
            !reference->readPixels(info, expected.data(), info.minRowBytes(), 0, 0) ||
            actual != expected) {
            std::fprintf(stderr, "Tile clip %zu recorded %zu tiles\n", index, recordedTiles);
            return false;
        }
        const auto edge      = index == 2 ? SkIPoint::Make(64, 152) : SkIPoint::Make(160, 64);
        const auto edgeAlpha = SkColorGetA(actual[edge.y() * info.width() + edge.x()]);
        if (antialias ? edgeAlpha == 0 || edgeAlpha == 255 : edgeAlpha != 0) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Verify separate patches, overlap coalescing and the bounded fallback on one tile.
 * @param canvas Drawing device providing the test surface.
 * @return True when each repaint preserves every point between disjoint patches.
 */
bool CheckSeparateTileDamage(SkCanvas& canvas) {
    const auto info    = SkImageInfo::MakeN32Premul(256, 256);
    const auto surface = canvas.makeSurface(info);
    if (!surface) {
        return false;
    }
    const auto bounds = SkRect::MakeIWH(info.width(), info.height());
    const std::array separated{SkRect::MakeXYWH(16, 16, 8, 8), SkRect::MakeXYWH(224, 224, 8, 8)};
    auto& target = *surface->getCanvas();
    Detail::TileCache cache;
    std::uint64_t revision = 0;
    std::vector<SkRect> recorded;
    auto background = SK_ColorWHITE;
    const auto paint = [&](SkCanvas& drawing, std::span<const SkRect> needed) {
        recorded.assign(needed.begin(), needed.end());
        drawing.drawColor(background);
    };
    const auto update = [&](std::span<const SkRect> changed, std::size_t expectedCount) {
        for (const auto& rect : changed) {
            cache.InvalidateRegion(rect, ++revision);
        }
        return cache.Draw(target, bounds, revision, paint) && recorded.size() == expectedCount &&
               std::ranges::all_of(changed, [&](const auto& rect) {
                   return std::ranges::any_of(recorded, [&](const auto& patch) {
                       return patch.contains(rect);
                   });
               });
    };
    if (!cache.Draw(target, bounds, revision, paint)) {
        return false;
    }
    background = SK_ColorRED;
    if (!update(separated, 2)) {
        return false;
    }
    SkColor value = SK_ColorTRANSPARENT;
    const SkPixmap pixel(info.makeWH(1, 1), &value, sizeof(value));
    if (!surface->readPixels(pixel, 20, 20) || pixel.getColor(0, 0) != SK_ColorRED ||
        !surface->readPixels(pixel, 228, 228) || pixel.getColor(0, 0) != SK_ColorRED ||
        !surface->readPixels(pixel, 100, 100) || pixel.getColor(0, 0) != SK_ColorWHITE) {
        return false;
    }

    // The last rectangle overlaps the second. Their bounding rectangle then hits the first.
    const std::array overlapping{
        SkRect::MakeXYWH(12, 72, 8, 8),
        SkRect::MakeXYWH(40, 60, 8, 20),
        SkRect::MakeXYWH(12, 60, 32, 4),
    };
    const std::array many{
        SkRect::MakeXYWH(10, 180, 6, 6),
        SkRect::MakeXYWH(54, 180, 6, 6),
        SkRect::MakeXYWH(98, 180, 6, 6),
        SkRect::MakeXYWH(142, 180, 6, 6),
        SkRect::MakeXYWH(186, 180, 6, 6),
    };
    background = SK_ColorBLUE;
    if (!update(std::span(separated).first(1), 1) ||
        !surface->readPixels(pixel, 20, 20) || pixel.getColor(0, 0) != SK_ColorBLUE ||
        !surface->readPixels(pixel, 228, 228) || pixel.getColor(0, 0) != SK_ColorRED ||
        !surface->readPixels(pixel, 100, 100) || pixel.getColor(0, 0) != SK_ColorWHITE) {
        return false;
    }
    return update(overlapping, 1) && update(many, 1);
}

}

/**
 * @brief Compare tile damage and subpixel alignment against direct pixels at four scales.
 * @param canvas Canvas used to create surfaces on the current rendering device.
 * @return True when disjoint updates, cache reuse, and scale changes match direct drawing.
 */
bool CheckTileDamageAndScale(SkCanvas& canvas) {
    constexpr int kWidth    = 1216;
    constexpr int kHeight   = 768;
    const auto    info      = SkImageInfo::MakeN32Premul(kWidth, kHeight, SkColorSpace::MakeSRGB());
    const auto    target    = canvas.makeSurface(info);
    const auto    reference = canvas.makeSurface(info);
    if (!target || !reference) {
        return false;
    }
    const auto       bounds = SkRect::MakeWH(600, 375);
    const std::array regions{
        SkRect::MakeXYWH(6.5f, 8.25f, 22, 20),
        SkRect::MakeXYWH(280, 12, 40, 24),
        SkRect::MakeXYWH(578.25f, 16.5f, 18, 28)};
    std::array colors{SK_ColorRED, SK_ColorGREEN, SK_ColorBLUE};
    const auto draw = [&](SkCanvas& drawing) {
        drawing.clipRect(bounds);
        drawing.drawColor(0xff17243a);
        SkPaint fill;
        fill.setAntiAlias(true);
        for (std::size_t index = 0; index < regions.size(); ++index) {
            fill.setColor(colors[index]);
            drawing.drawRect(regions[index], fill);
        }
    };
    Detail::TileCache cache;
    std::uint64_t     revision   = 0;
    std::size_t       recordings = 0;
    std::size_t       missing    = 0;
    const auto        paint      = [&](SkCanvas& destination, std::span<const SkRect> tiles) {
        ++recordings;
        missing = tiles.size();
        draw(destination);
    };
    std::vector<SkColor> actual(kWidth * kHeight);
    std::vector<SkColor> expected(actual.size());
    const auto           compare = [&](float scale, float x, float y) {
        auto&               actualCanvas   = *target->getCanvas();
        auto&               expectedCanvas = *reference->getCanvas();
        SkAutoCanvasRestore actualState(&actualCanvas, true);
        SkAutoCanvasRestore expectedState(&expectedCanvas, true);
        for (auto* destination : {&actualCanvas, &expectedCanvas}) {
            destination->clear(SK_ColorTRANSPARENT);
            destination->translate(x, y);
            destination->scale(scale, scale);
        }
        if (!cache.Draw(actualCanvas, bounds, revision, paint)) {
            return false;
        }
        draw(expectedCanvas);
        if (!target->readPixels(info, actual.data(), info.minRowBytes(), 0, 0) ||
            !reference->readPixels(info, expected.data(), info.minRowBytes(), 0, 0)) {
            return false;
        }
        const auto                         matrix = expectedCanvas.getLocalToDeviceAs3x3();
        std::array<SkRect, std::tuple_size_v<decltype(regions)>> edges;
        std::ranges::transform(
            regions, edges.begin(), [&](const auto& region) { return matrix.mapRect(region); });
        for (std::size_t index = 0; index < actual.size(); ++index) {
            const auto lhs = actual[index];
            const auto rhs = expected[index];
            if (lhs == rhs) {
                continue;
            }
            const int  column = static_cast<int>(index % kWidth);
            const int  row    = static_cast<int>(index / kWidth);
            const auto pixel  = SkRect::MakeXYWH(column, row, 1, 1);
            // Skia's RGBA raster paths can round partial coverage differently on a tile-sized
            // target. Keep alpha and all fully covered or untouched pixels bit-exact.
            const auto withinRounding = [](int a, int b) { return std::abs(a - b) <= 2; };
            if (SkColorGetA(lhs) == SkColorGetA(rhs) &&
                withinRounding(SkColorGetR(lhs), SkColorGetR(rhs)) &&
                withinRounding(SkColorGetG(lhs), SkColorGetG(rhs)) &&
                withinRounding(SkColorGetB(lhs), SkColorGetB(rhs)) &&
                std::ranges::any_of(edges, [&](const auto& edge) {
                    return SkRect::Intersects(edge, pixel) && !edge.contains(pixel);
                })) {
                continue;
            }
            std::fprintf(
                stderr,
                "Tile pixel at scale %.2f, offset %.2f %.2f, position %d %d: %08x != %08x\n",
                scale,
                x,
                y,
                column,
                row,
                lhs,
                rhs);
            return false;
        }
        return true;
    };
    for (float scale : {1.f, 1.25f, 1.5f, 2.f}) {
        if (!compare(scale, 4.25f, 7.5f)) {
            return false;
        }
        const auto warm = recordings;
        colors[0] ^= 0x00002311;
        cache.InvalidateRegion(regions[0], ++revision);
        colors[2] ^= 0x00001233;
        cache.InvalidateRegion(regions[2], ++revision);
        if (!compare(scale, 4.25f, 7.5f) || recordings != warm + 1 || missing != 2) {
            std::fprintf(
                stderr,
                "Damage recording at scale %.2f: %zu records, %zu regions\n",
                scale,
                recordings - warm,
                missing);
            return false;
        }
        if (!compare(scale, 6.25f, 8.5f) || recordings != warm + 1 ||
            !compare(scale, 6.5f, 8.75f) || recordings != warm + 2) {
            return false;
        }
    }
    // A revision gap covers an unbounded change that must invalidate the whole cache.
    colors[1] = SK_ColorYELLOW;
    ++revision;
    colors[0] = SK_ColorCYAN;
    cache.InvalidateRegion(regions[0], ++revision);
    return compare(2.f, 6.5f, 8.75f) && missing == 0 && CheckClippedTileViewport(canvas) &&
           CheckTileClipEdges(canvas) && CheckSeparateTileDamage(canvas) && CheckTileBatchRefresh(canvas) &&
           CheckTileResidency(canvas) && CheckTileBackingReuse(canvas) &&
           CheckWholeTileRefresh(canvas, false) && CheckWholeTileRefresh(canvas, true);
}

namespace {

/**
 * @brief Measure partial raster updates and verify that a recorded frame keeps its old pixels.
 * @param output Stream receiving single-tile and four-tile update timings.
 * @return True if current frames and the retained recording match their expected pixels.
 */
bool CheckTilePatchWork(std::ostream& output) {
    const auto info    = SkImageInfo::MakeN32Premul(384, 320);
    const auto surface = SkSurfaces::Raster(info);
    if (!surface) {
        return false;
    }
    auto&             canvas      = *surface->getCanvas();
    const auto        bounds      = SkRect::MakeIWH(info.width(), info.height());
    constexpr SkColor kBackground = SkColorSetRGB(13, 32, 49);
    for (const auto damage : {SkRect::MakeXYWH(40, 50, 6, 8), SkRect::MakeXYWH(253, 253, 8, 8)}) {
        Detail::TileCache cache;
        auto              color = SK_ColorRED;
        const auto        paint = [&](SkCanvas& drawing, std::span<const SkRect>) {
            drawing.drawColor(kBackground);
            SkPaint fill;
            fill.setColor(color);
            drawing.drawRect(damage, fill);
        };
        const auto hasPixels = [&](SkColor expected) {
            SkPixmap pixels;
            return surface->peekPixels(&pixels) && pixels.getColor(0, 0) == kBackground &&
                   pixels.getColor(
                       static_cast<int>(damage.centerX()), static_cast<int>(damage.centerY())) ==
                       expected;
        };
        if (!cache.Draw(canvas, bounds, 0, paint)) {
            return false;
        }
        SkPictureRecorder recorder;
        auto&             recorded = *recorder.beginRecording(bounds);
        if (!cache.Draw(recorded, bounds, 0, paint)) {
            return false;
        }
        const auto original = recorder.finishRecordingAsPicture();
        if (!original) {
            return false;
        }

        std::array<double, kFrames> times{};
        for (int index = 0; index < kFrames; ++index) {
            color = index % 2 ? SK_ColorRED : SK_ColorBLUE;
            cache.InvalidateRegion(damage, index + 1);
            const auto begin = Window::Clock::now();
            if (!cache.Draw(canvas, bounds, index + 1, paint)) {
                return false;
            }
            times[index] = Millis(Window::Clock::now() - begin);
            if (!hasPixels(color)) {
                return false;
            }
            if (index == 0) {
                canvas.drawPicture(original);
                if (!hasPixels(SK_ColorRED)) {
                    return false;
                }
            }
        }
        std::ranges::sort(times);
        output << "Tile damage at " << damage.left() << ", " << damage.top() << " (ms)  p50 "
               << times[kFrames / 2] << "  p95 " << times[kFrames * 95 / 100 - 1] << '\n';
    }
    return true;
}

}

/**
 * @brief Compare direct paint, warm tile reuse and a complete tile rebuild on the same scene.
 * @param output Stream receiving frame time distributions.
 * @return True when all three paths match the expected pixel and draw counts.
 */
bool CheckTilePaint(std::ostream& output) {
    using Milliseconds        = std::chrono::duration<double, std::milli>;
    constexpr int kTileExtent = 768;
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(kTileExtent, kTileExtent));
    if (!surface) {
        return false;
    }
    auto& canvas = *surface->getCanvas();
    const auto bounds = SkRect::MakeWH(kTileExtent, kTileExtent);
    for (const auto mode : {"direct", "warm tiles", "changing content", "reused grid, full revision"}) {
        Detail::TileCache cache;
        int recordings = 0;
        const auto paint = [&](SkCanvas& drawing, std::span<const SkRect>) {
            ++recordings;
            SkPaint fill;
            fill.setColor(SK_ColorGREEN);
            for (int row = 0; row < kDefaultRows; ++row) {
                for (int column = 0; column < kColumns; ++column) {
                    drawing.drawRect(SkRect::MakeXYWH(column * 3, row * 7, 2, 6), fill);
                }
            }
        };
        const std::string_view path = mode;
        std::array<double, kFrames> times{};
        for (int frame = 0; frame < kFrames; ++frame) {
            // Confirm reuse of the previous revision outside the timed full-refresh interval.
            if (path == "reused grid, full revision" && frame > 0 &&
                !cache.Draw(canvas, bounds, frame - 1, paint)) {
                return false;
            }
            const auto begin = Window::Clock::now();
            canvas.clear(SK_ColorTRANSPARENT);
            if (path == "direct") {
                paint(canvas, {});
            } else if (!cache.Draw(canvas, bounds, path == "warm tiles" ? 1 : frame, paint)) {
                return false;
            }
            times[frame] = Milliseconds(Window::Clock::now() - begin).count();
        }
        SkPixmap pixels;
        if (recordings != (path == "warm tiles" ? 1 : kFrames) ||
            !surface->peekPixels(&pixels) || pixels.getColor(1, 1) != SK_ColorGREEN ||
            pixels.getColor(550, 680) != SK_ColorGREEN ||
            pixels.getColor(750, 750) != SK_ColorTRANSPARENT) {
            return false;
        }
        std::ranges::sort(times);
        output << "Tile workload " << mode << ", " << kColumns * kDefaultRows
               << " rectangles (ms)  " << std::fixed << std::setprecision(3)
               << "p50 " << times[kFrames / 2] << "  p95 " << times[kFrames * 95 / 100 - 1]
               << "  max " << times.back() << '\n';
    }
    // Vary scene density at fixed resolution to expose full-frame copy overhead.
    for (const int commands : {16, 256, 1024, 4096, 8192}) {
        Detail::TileCache cache;
        std::array<double, kFrames> times{};
        const auto paint = [&](SkCanvas& drawing, auto) {
            SkPaint fill;
            fill.setColor(SK_ColorGREEN);
            for (int i = 0; i < commands; ++i) {
                drawing.drawRect(SkRect::MakeXYWH(i % 192 * 4, i / 192 * 4, 2, 2), fill);
            }
        };
        for (int frame = 0; frame < kFrames; ++frame) {
            if (frame && !cache.Draw(canvas, bounds, frame - 1, paint)) return false;
            const auto start = Window::Clock::now();
            canvas.clear(SK_ColorTRANSPARENT);
            if (!cache.Draw(canvas, bounds, frame, paint)) return false;
            times[frame] = Milliseconds(Window::Clock::now() - start).count();
        }
        SkPixmap pixels;
        if (!surface->peekPixels(&pixels) || pixels.getColor(1, 1) != SK_ColorGREEN ||
            pixels.getColor(3, 3) != SK_ColorTRANSPARENT) return false;
        std::ranges::sort(times);
        output << "Full refresh, " << commands << " rectangles (ms)  p50 " << times[kFrames / 2]
               << "  p95 " << times[kFrames * 95 / 100 - 1] << '\n';
    }
    return CheckTileViewportWork(output) && CheckTilePatchWork(output);
}
}
