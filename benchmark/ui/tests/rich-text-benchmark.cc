/**
 * @file rich-text-benchmark.cc
 * @brief Measures cold layout, viewport paint, selection and width changes for mixed content.
 */

#include "ui/view/views.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::UI {
namespace {

using Clock = std::chrono::steady_clock;

/**
 * @brief Convert a monotonic interval to milliseconds.
 * @param start Phase start time.
 * @return Milliseconds elapsed at the time of the call.
 */
double Elapsed(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

/**
 * @brief Report viewport times in order of magnitude.
 * @param label Name of the measured operation.
 * @param samples Samples in milliseconds.
 */
template <std::size_t Count>
void Report(std::string_view label, std::array<double, Count> samples) {
    std::ranges::sort(samples);
    std::cout << label << " p50=" << samples[Count / 2] << " p95=" << samples[Count * 95 / 100]
              << " max=" << samples.back() << " ms" << std::endl;
}

/**
 * @brief Scroll over a synthetic document with alternating styles and periodic inline images.
 * @param count Number of source elements including explicit line breaks.
 * @param profile Repeated paragraphs, distinct paragraphs, or a single continuous paragraph.
 * @return Zero if every stage completed with a nonempty document.
 */
int Benchmark(std::size_t count, std::string_view profile) {
    constexpr int viewportWidth  = 720;
    constexpr int viewportHeight = 480;
    auto          icon           = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(24, 18));
    auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(viewportWidth, viewportHeight));
    if (!icon || !surface) {
        return 1;
    }
    icon->getCanvas()->clear(SkColorSetRGB(235, 120, 30));
    const auto               image = icon->makeImageSnapshot();
    std::vector<RichTextRun> runs;
    runs.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        switch (index % 10) {
        case 0:
            runs.push_back(
                {.text_      = (profile == "unique" || profile == "updates")
                                   ? "Report " + std::to_string(index / 10) + " "
                                   : "Report ",
                 .font_size_ = 19,
                 .bold_      = true});
            break;
        case 3: runs.push_back({.text_ = "[image]", .image_ = image}); break;
        case 7: runs.push_back({.text_ = "重点 👩‍💻 ", .italic_ = true}); break;
        case 9: runs.push_back({.text_ = profile == "continuous" ? " " : "\n"}); break;
        default:
            runs.push_back({.text_ = "viewport text ", .color_ = SkColorSetRGB(30, 56, 96)});
            break;
        }
    }
    ElementGroup root;
    const auto   rich = std::make_shared<RichText>();
    if (!root.AddChild(rich)) {
        return 1;
    }
    std::cout << std::fixed << std::setprecision(3) << count << " rich elements (" << profile
              << "), raster viewport " << viewportWidth << 'x' << viewportHeight << std::endl;
    if (profile == "updates") {
        const auto measure = [&](bool rebuild, bool direct) {
            std::array<double, 20> samples;
            for (std::size_t index = 0; index < samples.size(); ++index) {
                // Move the suffix by changing the text length and hard line count.
                runs[count / 2].text_ = index % 2 == 0 ? "Updated 👩‍💻\n" : "Changed ";
                auto replacement      = direct ? std::vector<RichTextRun>{runs[count / 2]} : runs;
                if (rebuild && !rich->SetRuns({})) {
                    std::abort();
                }
                const auto start   = Clock::now();
                const auto updated = direct
                                         ? rich->ReplaceRuns(count / 2, 1, std::move(replacement))
                                         : rich->SetRuns(std::move(replacement));
                if (!updated) {
                    std::abort();
                }
                root.Layout(SkSize::Make(viewportWidth, 10000000));
                auto& canvas = *surface->getCanvas();
                canvas.clear(SK_ColorWHITE);
                SkAutoCanvasRestore restore(&canvas, true);
                canvas.translate(0, -rich->GetBounds().height() / 2);
                rich->Paint(canvas);
                samples[index] = Elapsed(start);
            }
            return samples;
        };
        if (!rich->SetRuns(runs)) {
            return 1;
        }
        root.Layout(SkSize::Make(viewportWidth, 10000000));
        Report("ReplaceRuns local edit, layout and paint", measure(false, true));
        Report("SetRuns local edit, layout and paint", measure(false, false));
        Report("full rebuild, layout and paint", measure(true, false));
        return 0;
    }
    auto start = Clock::now();
    if (!rich->SetRuns(std::move(runs))) {
        return 1;
    }
    std::cout << "set document=" << Elapsed(start) << " ms" << std::endl;
    start = Clock::now();
    root.Layout(SkSize::Make(viewportWidth, 10000000));
    std::cout << "initial layout=" << Elapsed(start) << " ms" << std::endl;
    const auto height = rich->GetBounds().height();
    if (height <= viewportHeight) {
        return 1;
    }

    auto&      canvas = *surface->getCanvas();
    const auto frame  = [&](float y) {
        canvas.clear(SK_ColorWHITE);
        SkAutoCanvasRestore restore(&canvas, true);
        canvas.translate(0, -y);
        rich->Paint(canvas);
    };
    start = Clock::now();
    frame(0);
    std::cout << "first paint=" << Elapsed(start) << " ms" << std::endl;
    frame(height / 2);
    std::array<double, 120> scroll;
    std::array<double, 120> selected;
    for (std::size_t index = 0; index < scroll.size(); ++index) {
        const auto y = (height - viewportHeight) * index / (scroll.size() - 1);
        start        = Clock::now();
        frame(y);
        scroll[index] = Elapsed(start);
    }
    rich->SetSelection(0, rich->GetText().size());
    for (std::size_t index = 0; index < selected.size(); ++index) {
        const auto y = (height - viewportHeight) * index / (selected.size() - 1);
        start        = Clock::now();
        frame(y);
        selected[index] = Elapsed(start);
    }
    Report("scroll paint", scroll);
    Report("scroll with selection", selected);
    std::array<double, 10> layout;
    std::array<double, 10> paint;
    std::array<double, 10> resize;
    for (std::size_t index = 0; index < layout.size(); ++index) {
        start = Clock::now();
        root.Layout(SkSize::Make(viewportWidth - 12 * (index + 1), 10000000));
        layout[index] = Elapsed(start);
        start         = Clock::now();
        frame(0);
        paint[index]  = Elapsed(start);
        resize[index] = layout[index] + paint[index];
    }
    Report("resize layout", layout);
    Report("paint after resize", paint);
    Report("resize and paint", resize);
    return 0;
}

/**
 * @brief Exercise recycling and width-dependent layout with many independent RichText rows.
 * @param count Number of logical rows in the list.
 * @return Zero when only viewport-sized allocations were needed.
 */
int BenchmarkList(std::size_t count) {
    constexpr int width   = 720;
    constexpr int height  = 480;
    auto          icon    = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(24, 18));
    auto          surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(width, height));
    if (!icon || !surface) {
        return 1;
    }
    icon->getCanvas()->clear(SkColorSetRGB(235, 120, 30));
    const auto  image = icon->makeImageSnapshot();
    ListView    list;
    std::size_t allocated = 0;
    if (!list.SetMeasuredItems(
            count,
            34,
            [&] {
                ++allocated;
                return std::make_shared<RichText>();
            },
            [&](Element& element, std::size_t index) {
                auto&      row   = static_cast<RichText&>(element);
                const auto valid = row.SetRuns({
                    {.text_ = "Row " + std::to_string(index) + " ", .bold_ = true},
                    {.text_ = "[image]", .image_ = image},
                    {.text_  = index % 3 == 0 ? "\nTwo lines of mixed text" : " Mixed text",
                     .color_ = SkColorSetRGB(30, 56, 96)}
                });
                if (!valid) {
                    std::abort();
                }
            })) {
        return 1;
    }
    list.Layout(SkSize::Make(width, height));
    std::array<double, 120> frames;
    std::size_t             peak = 0;
    for (std::size_t index = 0; index < frames.size(); ++index) {
        const auto start = Clock::now();
        const auto row   = (static_cast<std::uint64_t>(count) - 1) * index / (frames.size() - 1);
        list.ScrollToIndex(static_cast<std::size_t>(row));
        list.Layout(SkSize::Make(width, height));
        surface->getCanvas()->clear(SK_ColorWHITE);
        list.Paint(*surface->getCanvas());
        frames[index] = Elapsed(start);
        peak          = std::max(peak, list.GetRealizedCount());
    }
    std::cout << std::fixed << std::setprecision(3) << count << " logical RichText rows, " << peak
              << " peak realized and " << allocated << " allocated views" << std::endl;
    Report("rebind, layout and paint", frames);
    return peak > 0 && peak <= 128 && allocated <= 128 ? 0 : 1;
}

}
}

/**
 * @brief Run a repeatable benchmark with an optional source element count.
 * @param argc Argument count.
 * @param argv Executable, optional count and optional document profile.
 * @return Benchmark or usage result.
 */
int main(int argc, char** argv) {
    std::size_t count = 50000;
    if (argc >= 2) {
        const std::string_view value(argv[1]);
        const auto*            end    = value.data() + value.size();
        const auto             result = std::from_chars(value.data(), end, count);
        if (result.ec != std::errc{} || result.ptr != end || count == 0) {
            return 1;
        }
    }
    const std::string_view profile = argc >= 3 ? argv[2] : "mixed";
    if (argc > 3 || (profile != "mixed" && profile != "unique" && profile != "continuous" &&
                     profile != "list" && profile != "updates")) {
        return 1;
    }
    return profile == "list" ? XOS::UI::BenchmarkList(count) : XOS::UI::Benchmark(count, profile);
}
