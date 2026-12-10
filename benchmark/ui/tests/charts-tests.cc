/**
 * @file charts-tests.cc
 * @brief Exercises chart geometry, validation, clipping, zoom and CPU/GPU-neutral drawing.
 */

#include "common/functional/scope-exit.h"
#include "ui/builder/layout-builder.h"
#include "ui/platform/application.h"
#include "ui/platform/window-options.h"
#include "ui/view/base/element-host.h"
#include "ui/view/controller/basic/canvas.h"
#include "ui/view/controller/ext/charts/charts.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <limits>
#include <optional>

namespace XOS::UI {
namespace {

/** @brief Locate a source datum in logical view coordinates. */
bool HasMark(Charts& chart, ChartItem item) {
    for (float y = 14; y < 212; y += 4) {
        for (float x = 35; x < 311; x += 4) {
            if (chart.Pick({x, y}) == item) {
                return true;
            }
        }
    }
    return false;
}

/** @brief Check negative stacks, mixed series, missing data, and zoom clipping. */
bool CheckCartesian(Charts& chart) {
    const double gap = std::numeric_limits<double>::quiet_NaN();
    if (!chart.SetSeries({
            {    ChartType::BAR,  "First",  {{0, -8}, {1, 4}, {2, 12}}},
            {    ChartType::BAR, "Second",   {{0, -4}, {1, 7}, {2, 6}}},
            {   ChartType::AREA,  "Trend", {{0, 9}, {1, gap}, {2, 10}}},
            {   ChartType::LINE,  "Quota",   {{0, -3}, {1, 6}, {2, 4}}},
            {ChartType::SCATTER, "Sample",          {{2, 15}, {1, 13}}}
    })) {
        return false;
    }
    chart.SetCategories({"April", "May", "June"});
    if (!HasMark(chart, {0, 0}) || !HasMark(chart, {1, 0}) || !HasMark(chart, {3, 1}) ||
        !HasMark(chart, {4, 1}) || HasMark(chart, {2, 1})) {
        return false;
    }
    if (!chart.SetXWindow(.5, 1.) || HasMark(chart, {0, 0}) || !HasMark(chart, {0, 2}) ||
        chart.SetXWindow(.8, .1)) {
        return false;
    }
    if (!chart.SetXWindow(0, 1) ||
        chart.SetSeries({
            {ChartType::LINE, "Unsorted", {{1, 2}, {0, 2}}}
    }) ||
        chart.SetSeries({{ChartType::PIE, "Invalid", {{0, -1}}}}) ||
        chart.SetSeries(
            {{ChartType::LINE, "Line", {{0, 1}}}, {ChartType::DONUT, "Radial", {{0, 1}}}}) ||
        !HasMark(chart, {0, 0})) {
        return false;
    }
    if (!chart.SetLegendVisible(0, false) || HasMark(chart, {0, 0}) || !HasMark(chart, {1, 0}) ||
        chart.SetLegendVisible(100, false)) {
        return false;
    }
    chart.SetCategories({});
    return chart.SetSeries({
               {ChartType::SCATTER, "Edges", {{100, 0}, {0, 100}}}
    }) &&
           HasMark(chart, {0, 0}) && HasMark(chart, {0, 1});
}

/** @brief Check exact radial pick angles, holes and the one-slice rendering path. */
bool CheckRadial(Charts& chart, SkSurface& surface) {
    if (!chart.SetAttribute("legend", "false") ||
        !chart.SetSeries({
            {ChartType::DONUT, "Channels", {{0, 2, "Direct"}, {0, 2, "Search"}}}
    })) {
        return false;
    }
    constexpr SkPoint kCenter{160, 120};
    constexpr SkPoint kRight{226, 120};
    constexpr SkPoint kLeft{94, 120};
    if (chart.Pick(kCenter) || chart.Pick(kRight) != ChartItem{0, 0} ||
        chart.Pick(kLeft) != ChartItem{0, 1} || chart.SetXWindow(.25, .75) ||
        !chart.SetLegendVisible(0, false) || chart.Pick(kRight) != ChartItem{0, 1}) {
        return false;
    }
    auto& canvas = *surface.getCanvas();
    canvas.clear(SK_ColorTRANSPARENT);
    chart.Paint(canvas);
    SkBitmap   pixels;
    const auto info = SkImageInfo::MakeN32Premul(320, 240);
    if (!pixels.tryAllocPixels(info) || !surface.readPixels(pixels.pixmap(), 0, 0) ||
        SkColorGetA(pixels.getColor(160, 86)) != 0 ||
        SkColorGetA(pixels.getColor(226, 120)) != 255) {
        return false;
    }
    return chart.SetSeries({
               {ChartType::PIE, "One slice", {{0, 1}}}
    }) &&
           chart.Pick(kCenter) == ChartItem{0, 0} && chart.SetLegendVisible(0, false) &&
           !chart.Pick(kRight);
}

/**
 * @brief Verify that a dataset paints its configured color onto the destination backend.
 * @param chart Fixture view with data and a hidden legend.
 * @param surface Destination backend.
 * @param color Expected series color in the plot.
 * @return True if sampled output contains the color.
 */
bool HasPaintColor(Charts& chart, SkSurface& surface, SkColor color) {
    auto& canvas = *surface.getCanvas();
    canvas.clear(SK_ColorTRANSPARENT);
    chart.Paint(canvas);
    SkBitmap pixels;
    if (!pixels.tryAllocPixels(surface.imageInfo()) || !surface.readPixels(pixels.pixmap(), 0, 0)) {
        return false;
    }
    for (int y = 16; y < 220; ++y) {
        for (int x = 38; x < 306; ++x) {
            if (pixels.getColor(x, y) == color) {
                return true;
            }
        }
    }
    return false;
}

/**
 * @brief Verify that shortcut input uses the same renderer and preserves the prior chart on error.
 * @param chart Fixture view.
 * @param surface Destination backend.
 * @return True when API results and source positions are correct.
 */
bool CheckSimpleApi(Charts& chart, SkSurface& surface) {
    using Error = ChartDataResult::Error;
    const std::array values{2., 8., 6.};
    chart.SetTitle("Traffic");
    chart.SetStackedBars(false);
    chart.SetPalette({SK_ColorBLUE, SK_ColorGREEN});
    if (!chart.SetLine(values, "Requests", {"Mon", "Tue", "Wed"}) || !chart.GetPoint({0, 1}) ||
        chart.GetPoint({0, 1})->x_ != 1 || chart.GetPoint({0, 1})->y_ != 8 ||
        chart.GetPoint({1, 0}) || !HasPaintColor(chart, surface, SK_ColorBLUE)) {
        return false;
    }
    const auto invalid = chart.SetArea({2, 8, 6}, "Bad labels", {"Mon"});
    if (invalid || invalid.error_ != Error::INVALID_CATEGORY_INDEX || invalid.series_ != 0 ||
        invalid.point_ != 1 || chart.GetSeries().front().type_ != ChartType::LINE ||
        chart.GetPoint({0, 1})->y_ != 8) {
        return false;
    }
    if (!chart.SetData(
            {ChartSeries::Bars({10, 12}, "Actual"), ChartSeries::Line({11, 13}, "Target")},
            {"Mon", "Tue"}) ||
        chart.GetSeries().size() != 2 || !chart.SetXWindow(.2, .9)) {
        return false;
    }
    chart.ResetZoom();
    if (!chart.SetBars({
            2, 4
    }) ||
        !HasPaintColor(chart, surface, SK_ColorBLUE) || !chart.SetArea({1, 3}) ||
        !HasPaintColor(chart, surface, SkColorSetA(SK_ColorBLUE, 63)) ||
        !chart.SetPie({{"Public", 3}, {"Private", 7}}) ||
        !HasPaintColor(chart, surface, SK_ColorGREEN) || !chart.SetDonut({{"A", 2}, {"B", 3}})) {
        return false;
    }
    std::vector<ChartPoint> points{
        { 0, 9},
        {20, 2}
    };
    const auto* storage = points.data();
    if (!chart.SetScatter(std::move(points)) || chart.GetPoint({0, 0}) != storage) {
        return false;
    }
    chart.ClearData();
    return chart.GetSeries().empty() && !chart.GetPoint({0, 0});
}

/**
 * @brief Rasterize one chart and confirm that it painted visible pixels and has a pickable item.
 * @param chart Fixture view with data.
 * @param surface Destination backend.
 * @return True when data was rendered.
 */
bool IsDrawn(Charts& chart, SkSurface& surface) {
    auto& canvas = *surface.getCanvas();
    canvas.clear(SK_ColorTRANSPARENT);
    chart.Paint(canvas);
    SkBitmap pixels;
    if (!pixels.tryAllocPixels(surface.imageInfo()) || !surface.readPixels(pixels.pixmap(), 0, 0)) {
        return false;
    }
    std::size_t ink = 0;
    for (int y = 40; y < 206; y += 3) {
        for (int x = 16; x < 304; x += 3) {
            ink += SkColorGetA(pixels.getColor(x, y)) > 0;
        }
    }
    const auto count = chart.GetSeries().front().points_.size();
    for (std::size_t point = 0; point < count; ++point) {
        if (HasMark(chart, {0, point})) {
            return ink > 12;
        }
    }
    return false;
}

/**
 * @brief Exercise the advanced rendering strategies and check invalid topology is rejected.
 * @param chart Fixture view.
 * @param surface Destination backend.
 * @return True when each advanced renderer paints and picks its data.
 */
bool CheckAdvanced(Charts& chart, SkSurface& surface) {
    chart.SetTitle({});
    chart.SetLegendEnabled(false);
    if (!chart.SetRadar({"Speed", "Quality", "Cost", "Reach"}, {90, 53, 75, 64}) ||
        !IsDrawn(chart, surface) || !chart.SetGauge(72, 0, 100, "Capacity") ||
        !IsDrawn(chart, surface) ||
        chart.SetGauge(101).error_ != ChartDataResult::Error::INVALID_VALUE) {
        std::cerr << "Radar or gauge regression failed.\n";
        return false;
    }
    const std::vector<ChartNode> nodes{
        {"Search",  5},
        {  "Read", 20},
        {"Orders", 12},
        { "Renew",  8}
    };
    const std::vector<ChartLink> links{
        {0, 1, 5},
        {1, 2, 3},
        {1, 3, 2}
    };
    for (const auto type :
         {ChartType::TREE,
          ChartType::TREEMAP,
          ChartType::GRAPH,
          ChartType::CHORD,
          ChartType::SANKEY}) {
        if (!chart.SetNetwork(type, nodes, links) || !IsDrawn(chart, surface)) {
            std::cerr << "Network renderer regression failed for type " << static_cast<int>(type)
                      << '\n';
            return false;
        }
    }
    const double small = std::numeric_limits<double>::denorm_min();
    if (!chart.SetChord(
            {
                {"Source"},
                {"Target"}
    },
            {{0, 1, small}}) ||
        !IsDrawn(chart, surface) || !chart.SetSankey({{"Source"}, {"Target"}}, {{0, 1, small}}) ||
        !IsDrawn(chart, surface)) {
        std::cerr << "A subnormal link weight must keep a finite layout.\n";
        return false;
    }
    using Error = ChartDataResult::Error;
    return chart.SetSankey(
                    nodes,
                    {
                        {0, 1},
                        {1, 0}
    })
                   .error_ == Error::CYCLIC_LINKS &&
           chart.SetTree(nodes, {{0, 2}, {1, 2}}).error_ == Error::MULTIPLE_PARENTS &&
           chart.SetGraph(nodes, {{0, 4}}).error_ == Error::INVALID_LINK &&
           chart.GetSeries().front().type_ == ChartType::SANKEY;
}

/**
 * @brief Verify that a dense chart retains its pixels across device scales and cached draws.
 * @param chart Fixture view.
 * @param surface Destination backend, sized at one pixel per logical pixel.
 * @return True when the same point paints correctly at both tested scales.
 */
bool CheckDenseLayer(Charts& chart, SkSurface& surface) {
    chart.SetTitle({});
    chart.SetLegendEnabled(false);
    chart.SetPalette({SK_ColorGREEN});
    std::vector<ChartPoint> points(5000, {0, 0});
    if (!chart.SetScatter(std::move(points)) || chart.Pick({178.5f, 110}) != ChartItem{0, 4999}) {
        return false;
    }
    SkBitmap pixel;
    if (!pixel.tryAllocPixels(SkImageInfo::MakeN32Premul(1, 1))) {
        return false;
    }
    const auto scaled = surface.getCanvas()->makeSurface(SkImageInfo::MakeN32Premul(640, 480));
    if (!scaled) {
        return false;
    }
    const auto paint = [&](SkSurface& target, int scale) {
        auto&               canvas = *target.getCanvas();
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.clear(SK_ColorTRANSPARENT);
        canvas.scale(scale, scale);
        chart.Paint(canvas);
        return target.readPixels(pixel.pixmap(), 178 * scale, 110 * scale) &&
               pixel.getColor(0, 0) == SK_ColorGREEN &&
               target.readPixels(pixel.pixmap(), 4 * scale, 4 * scale) &&
               pixel.getColor(0, 0) == SK_ColorTRANSPARENT;
    };
    // Return to 1x to catch stale scale-dependent cache entries.
    return paint(surface, 1) && paint(surface, 1) && paint(*scaled, 2) && paint(*scaled, 2) &&
           paint(surface, 1);
}

}

/** @brief Verifies shared chart geometry on raster or on a caller-supplied GPU target. */
bool CheckCharts(SkCanvas* destination) {
    std::string error;
    const auto  chart = std::dynamic_pointer_cast<Charts>(
        BuildLayoutXml(R"(<charts width="320" height="240" stack-bars="true" />)", {}, error));
    const auto info    = SkImageInfo::MakeN32Premul(320, 240);
    const auto surface = destination ? destination->makeSurface(info) : SkSurfaces::Raster(info);
    if (!chart || !surface) {
        std::cerr << "Charts setup: " << error << '\n';
        return false;
    }
    chart->Layout(SkSize::Make(320, 240));
    if (!CheckCartesian(*chart)) {
        std::cerr << "Charts Cartesian regression failed.\n";
        return false;
    }
    if (!CheckRadial(*chart, *surface) || !CheckSimpleApi(*chart, *surface)) {
        std::cerr << "Charts radial or shortcut regression failed.\n";
        return false;
    }
    if (!CheckAdvanced(*chart, *surface) || !CheckDenseLayer(*chart, *surface)) {
        std::cerr << "Charts advanced renderer or dense-layer regression failed.\n";
        return false;
    }
    return true;
}

/**
 * @brief Verify chart output on the selected native renderer and activate a submitted chart item.
 * @param kind Backend to open, or automatic for the current desktop.
 * @param mode Render mode that must actually submit frames.
 * @return True when all geometry and hosted interaction checks pass.
 */
bool CheckNativeCharts(BackendKind kind, RenderMode mode) {
    using namespace std::chrono_literals;
    const auto app = Application::Create(kind);
    if (!app || (kind != BackendKind::AUTOMATIC && app->GetBackend() != kind)) {
        std::cerr << "Could not open the requested desktop backend.\n";
        return false;
    }
    const auto window = app->OpenWindow(
        {.title_ = "Native charts check", .width_ = 320, .height_ = 240, .render_mode_ = mode});
    if (!window) {
        std::cerr << "Could not open the chart test window.\n";
        return false;
    }

    std::size_t submitted   = 0;
    bool        correctMode = true;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        ++submitted;
        correctMode &= frame.render_mode_ == mode && frame.metrics_.scale_ > 0;
    });
    const Common::ScopeExit close([&]() noexcept {
        window->SetFrameSubmissionCallback({});
        window->Close();
    });
    const auto              pumpFrames = [&](std::size_t previous) {
        const auto deadline = Window::Clock::now() + 8s;
        while (submitted == previous && !window->IsClosed() && Window::Clock::now() < deadline &&
               app->Pump(20ms)) {
        }
        return submitted > previous && correctMode;
    };

    const auto          probe = std::make_shared<CanvasView>();
    std::optional<bool> checked;
    probe->SetPaintCallback([&](SkCanvas* canvas) {
        if (!checked) {
            checked = CheckCharts(canvas);
        }
    });
    const auto host = ElementHost::Attach(window, probe);
    if (!host || (submitted == 0 && !pumpFrames(0)) || !correctMode || !checked.value_or(false)) {
        std::cerr
            << "Chart geometry failed or the window did not submit with the requested renderer.\n";
        return false;
    }

    const auto chart = std::make_shared<Charts>();
    chart->SetLegendEnabled(false);
    if (!chart->SetDonut({
            { "First", 2},
            {"Second", 2}
    })) {
        return false;
    }
    std::optional<ChartItem> activated;
    chart->SetOnItemActivated([&](ChartItem item) { activated = item; });
    auto previous = submitted;
    if (!host->SetRoot(chart) || !pumpFrames(previous)) {
        std::cerr << "The native window did not submit the mounted chart.\n";
        return false;
    }
    const auto      bounds = chart->GetBounds();
    const auto      radius = std::min(bounds.width() - 28, bounds.height() - 24) * .43f;
    const SkPoint   point{bounds.centerX() + radius * .8f, bounds.centerY()};
    const ChartItem expected{0, 0};
    previous = submitted;
    host->OnPointer({PointerEvent::Type::MOVE, point.x(), point.y()});
    host->OnPointer({PointerEvent::Type::DOWN, point.x(), point.y()});
    host->OnPointer({PointerEvent::Type::UP, point.x(), point.y()});
    if (chart->Pick(point) != expected || activated != expected || !pumpFrames(previous)) {
        std::cerr << "Hosted chart picking, activation or tooltip redraw failed.\n";
        return false;
    }
    std::cout << "Native charts passed (" << (mode == RenderMode::GPU ? "GPU" : "CPU") << ", scale "
              << window->GetMetrics().scale_ << ")\n";
    return true;
}

/**
 * @brief Measure an adversarial same-x scatter and cached repeated redraws.
 * @return True when preparation, picking and raster compositing complete.
 */
bool BenchmarkCharts() {
    using Clock                 = std::chrono::steady_clock;
    using Milliseconds          = std::chrono::duration<double, std::milli>;
    using Microseconds          = std::chrono::duration<double, std::micro>;
    constexpr std::size_t count = 100000;
    Charts                chart;
    chart.SetLegendEnabled(false);
    chart.Layout(SkSize::Make(960, 480));
    std::vector<ChartPoint> points;
    points.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        points.push_back({5, static_cast<double>(index)});
    }
    const auto begin = Clock::now();
    if (!chart.SetScatter(std::move(points)) || !chart.Pick({498.5f, 240})) {
        return false;
    }
    const auto          prepare = Milliseconds(Clock::now() - begin).count();
    std::vector<double> samples;
    samples.reserve(4096);
    for (std::size_t i = 0; i < 4096; ++i) {
        const auto start = Clock::now();
        const auto item  = chart.Pick({498.5f, 24.f + static_cast<float>((i * 47) % 416)});
        samples.push_back(Microseconds(Clock::now() - start).count());
        if (!item) {
            return false;
        }
    }
    const auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(960, 480));
    if (!surface) {
        return false;
    }
    chart.Paint(*surface->getCanvas());
    std::vector<double> frames;
    frames.reserve(120);
    for (int i = 0; i < 120; ++i) {
        const auto start = Clock::now();
        chart.Paint(*surface->getCanvas());
        frames.push_back(Milliseconds(Clock::now() - start).count());
    }
    std::ranges::sort(samples);
    std::ranges::sort(frames);
    std::cout << "Charts " << count << " same-x points, prepare " << prepare << " ms, pick p95 "
              << samples[samples.size() * 95 / 100] << " us, cached raster p95 "
              << frames[frames.size() * 95 / 100] << " ms\n";
    return true;
}

}
