/**
 * @file render-parity.cc
 * @brief Exercise one view tree on raster, a native GPU context and raster again.
 */
#include "render-parity.h"
#include "ui/backend/application.h"
#include "ui/backend/window-options.h"
#include "ui/view/base/element-host.h"
#include "ui/view/views.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkImage.h"
#include "include/core/SkPath.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {
using namespace XOS::UI;
using namespace std::chrono_literals;

void Require(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "Render parity failed at line %d\n", line);
        std::abort();
    }
}
#define CHECK_PARITY(expr) Require(static_cast<bool>(expr), __LINE__)

enum class Check { Color, Filter, Edge };

// Measure premultiplied channels directly. The mean is computed against
// the area actually changed by the scene, never against empty padding.
class Comparison {
public:
    Comparison(SkCanvas& device, SkColorType type, int width = 160, int height = 112)
        : info_(SkImageInfo::Make(width, height, type, kPremul_SkAlphaType, SkColorSpace::MakeSRGB())),
          cpu_(SkSurfaces::Raster(info_)), gpu_(device.makeSurface(info_.makeColorType(kRGBA_8888_SkColorType))) {
        CHECK_PARITY(cpu_ && gpu_ && gpu_->recordingContext() == device.recordingContext());
    }

    void Compare(const char* label, Element& scene, Check check = Check::Color, float scale = 1.f,
                 SkSize viewport = {96, 64}) {
        scene.Layout(viewport);
        const auto draw = [&](SkSurface& surface, std::vector<unsigned char>& out, bool paint) {
            auto& canvas = *surface.getCanvas();
            SkAutoCanvasRestore restore(&canvas, true);
            canvas.clear(0xff303868);
            SkPaint bg;
            bg.setColor(0xffc1d8a7);
            canvas.drawRect(SkRect::MakeWH(80, 112), bg);
            if (paint) {
                canvas.translate(16, 12);
                canvas.scale(scale, scale);
                scene.Paint(canvas);
            }
            out.resize(info_.computeMinByteSize());
            CHECK_PARITY(surface.readPixels(info_, out.data(), info_.minRowBytes(), 0, 0));
        };
        if (empty_.empty()) draw(*cpu_, empty_, false);
        draw(*cpu_, expected_, true);
        draw(*gpu_, actual_, true);
        draw(*gpu_, repeat_, true);
        CHECK_PARITY(actual_ == repeat_);
        draw(*cpu_, repeat_, true);
        CHECK_PARITY(expected_ == repeat_);
        int peak = 0, over = 0, active = 0, sum = 0, outside = 0;
        // Preserve the raw count over 3 for all scenes. Filter kernels may
        // differ by 8. For geometric AA also require local edge evidence.
        const int tolerance = check == Check::Color ? 3 : 8;
        for (std::size_t i = 0; i < expected_.size(); i += 4) {
            int error = 0;
            bool changed = false;
            for (auto c = i; c < i + 4; ++c) {
                changed |= expected_[c] != empty_[c] || actual_[c] != empty_[c];
                error = std::max(error, std::abs(expected_[c] - actual_[c]));
            }
            if (!changed) continue;
            ++active;
            peak = std::max(peak, error);
            sum += error;
            over += error > 3;
            if (error > tolerance &&
                (check != Check::Edge || error > 96 || !NearEdge(i, error - tolerance))) {
                ++outside;
            }
        }
        CHECK_PARITY(active);
        const double mean = double(sum) / active;
        std::printf("scene,%s,%s,%d,%d,%.3f,%d,%d\n",
                    info_.colorType() == kBGRA_8888_SkColorType ? "BGRA" : "RGBA",
                    label, active, peak, mean, over, outside);
        std::fflush(stdout);
        if (outside || mean > 3) ++failed_;
    }

    int failed_ = 0;

private:
    bool NearEdge(std::size_t offset, int difference) const {
        const int x = (offset / 4) % info_.width(), y = offset / info_.minRowBytes();
        for (int row = std::max(y - 1, 0); row <= std::min(y + 1, info_.height() - 1); ++row) {
            for (int col = std::max(x - 1, 0); col <= std::min(x + 1, info_.width() - 1); ++col) {
                const auto neighbor = row * info_.minRowBytes() + col * 4;
                for (int c = 0; c < 4; ++c) {
                    if (std::abs(expected_[offset + c] - expected_[neighbor + c]) >= difference) {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    const SkImageInfo info_;
    sk_sp<SkSurface> cpu_, gpu_;
    std::vector<unsigned char> empty_, expected_, actual_, repeat_;
};

void TestScenes(SkCanvas& device, SkColorType type) {
    using Kind = BackgroundFill::Kind;
    Comparison test(device, type);
    // A rectangular view ending on an exact half pixel must cover the same last
    // scanline on both renderers regardless of whether it uses the plain-fill path.
    Element plain;
    plain.SetBackground(0xff14171e);
    test.Compare("fractional-fill", plain, Check::Color, 1.125f, {92, 76});
    ElementGroup panel;
    panel.SetBackground(0xff14171e);
    test.Compare("fractional-clip", panel, Check::Color, 1.125f, {92, 76});
    auto group = std::make_shared<ElementGroup>();
    auto left = std::make_shared<Element>();
    group->SetBackground(0xff3173d1);
    left->SetBackground(0xffff9c33);
    CHECK_PARITY(group->AddChild(left) && left->SetSize({48, 64}));
    CHECK_PARITY(group->SetClipPath(SkPath::Circle(48, 32, 30)));
    group->SetAlphaMask(SkShaders::Color(0x80ffffff));
    test.Compare("clip-mask", *group, Check::Edge);
    group->ClearClipPath();
    group->SetAlphaMask(nullptr);
    CHECK_PARITY(group->SetLayerBlur(4));
    test.Compare("layer-blur", *group, Check::Filter);
    CHECK_PARITY(group->SetLayerBlur(0) && group->SetOpacity(.6f));
    test.Compare("group-opacity", *group);
    CHECK_PARITY(group->SetOpacity(1));
    for (const auto& [label, mode] : {
             std::pair{"multiply", SkBlendMode::kMultiply}, {"screen", SkBlendMode::kScreen},
             {"overlay", SkBlendMode::kOverlay}, {"soft-light", SkBlendMode::kSoftLight},
             {"darken", SkBlendMode::kDarken}, {"lighten", SkBlendMode::kLighten},
             {"color-burn", SkBlendMode::kColorBurn}, {"color-dodge", SkBlendMode::kColorDodge},
             {"hard-light", SkBlendMode::kHardLight}, {"difference", SkBlendMode::kDifference},
             {"exclusion", SkBlendMode::kExclusion}, {"hue", SkBlendMode::kHue},
             {"saturation", SkBlendMode::kSaturation}, {"color", SkBlendMode::kColor}, {"luminosity", SkBlendMode::kLuminosity}}) {
        CHECK_PARITY(left->SetLayerBlendMode(mode));
        test.Compare(label, *group);
    }
    group->SetBackground(SK_ColorTRANSPARENT);
    group->SetTileCaching(true);
    CHECK_PARITY(left->SetLayerBlendMode(SkBlendMode::kMultiply));
    test.Compare("cached-multiply", *group);
    CHECK_PARITY(left->SetLayerBlendMode(SkBlendMode::kSrcOver));
    CHECK_PARITY(left->SetOutlineStrokes({{
        .width_ = 4, .paint_ = {.color_ = SK_ColorBLUE, .blend_ = SkBlendMode::kMultiply},
        .align_ = OutlineStroke::Align::OUTSIDE}}));
    test.Compare("cached-outline", *group);
    Element rampView;
    BackgroundFill narrow{.kind_ = Kind::LINEAR, .stops_ = {
        {0, SK_ColorGREEN}, {.5f, SK_ColorRED}, {.5f, SK_ColorBLUE}, {1, SK_ColorGREEN}}};
    CHECK_PARITY(rampView.SetBackgroundFills({narrow}));
    test.Compare("hard-stop", rampView);
    narrow.stops_.clear();
    for (int i = 0; i < 16; ++i) {
        const auto t = i / 16.f;
        narrow.stops_.push_back({t, 0x20ffffff});
        narrow.stops_.push_back({t + .001f, 0xff2366dd});
    }
    CHECK_PARITY(rampView.SetBackgroundFills({narrow}));
    test.Compare("dense-gradient", rampView);

    Element card;
    CHECK_PARITY(card.SetBackdropBlur(5));
    test.Compare("backdrop-blur", card, Check::Filter);
    CHECK_PARITY(card.SetBackdropBlur(0));
    CHECK_PARITY(card.SetCornerRadii({4, 9, 15, 20}));
    card.SetBackground(0xff9b89ff);
    CHECK_PARITY(card.SetAttribute("box-shadow", "1px 3px 6px #362279, inset 0 3px 4px #987123"));
    test.Compare("shadows", card, Check::Edge);
    CHECK_PARITY(card.SetAttribute("box-shadow", "none"));
    const BackgroundFill ramp{.kind_ = Kind::LINEAR, .stops_ = {{0, 0xff2312c6}, {1, 0xffffcc99}}};
    CHECK_PARITY(card.SetOutlineStrokes({
        {.width_ = 4, .paint_ = ramp, .align_ = OutlineStroke::Align::OUTSIDE},
        {.width_ = 2, .paint_ = {.color_ = SK_ColorWHITE}, .dashes_ = {4, 4}}}));
    test.Compare("multi-stroke", card, Check::Edge);
    CHECK_PARITY(card.SetTransform(SkMatrix::RotateDeg(6)));
    test.Compare("rotated-stroke", card, Check::Edge);

    ElementGroup strip;
    CHECK_PARITY(strip.SetAttribute("flex-direction", "row"));
    for (int i = 0; i < 24; ++i) {
        auto cell = std::make_shared<Element>();
        cell->SetBackground(i % 2 ? 0xff39c594 : 0xffdf4547);
        CHECK_PARITY(cell->SetSize({4, 64}) && strip.AddChild(cell));
        if (i == 12) CHECK_PARITY(cell->SetOpacity(.5f));
    }
    test.Compare("gpu-batch", strip, Check::Color, 1.25f);
    strip.SetTileCaching(true);
    test.Compare("cached-strip", strip, Check::Color, 1.25f);
#if !defined(XOS_UI_DISABLE_VIEW_IMAGE)
    auto data = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(12, 4));
    CHECK_PARITY(data);
    auto& canvas = *data->getCanvas();
    canvas.clear(0xff1937a5);
    canvas.clipRect(SkRect::MakeXYWH(4, 0, 8, 2));
    canvas.clear(0x88ffff69);
    ImageView image;
    image.SetImage(data->makeImageSnapshot());
    CHECK_PARITY(image.SetObjectPosition({.25f, .75f}));
    for (auto mode : {"tile", "fill", "contain", "cover"}) {
        CHECK_PARITY(image.SetAttribute("object-fit", mode));
        test.Compare(mode, image, Check::Filter);
    }
    image.SetColorFilter(SkColorFilters::Blend(0xffdf8071, SkBlendMode::kSrcIn));
    test.Compare("image-filter", image, Check::Filter);
#endif
#if !defined(XOS_UI_DISABLE_VIEW_LABEL)
    Label label("Aa 123");
    label.SetTextColor(SK_ColorWHITE);
    CHECK_PARITY(label.SetAttribute("letter-spacing", "1.5") &&
                 label.SetAttribute("line-height", "150%"));
    test.Compare("text", label, Check::Edge);
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TABLE_VIEW)
    {
        auto rows = std::make_shared<DataModel>([](RowId id, std::size_t col) {
            return col == 0 ? std::string("北") : std::to_string(id % 100);
        });
        auto view = std::make_shared<TableView>();
        view->SetBackground(0xff171717);
        CHECK_PARITY(rows->ResetRange(1'000'000) && view->SetDataModel(rows) &&
                     view->SetColumns({{"A", 44}, {"B", 44}, {"C", 44}}) &&
                     view->SetFrozenColumns(1) && view->SetRowHeight(24) &&
                     view->SetHeaderHeight(22) && view->SetAttribute("text-color", "#ffffff") &&
                     view->SetAttribute("row-selection-color", "#253859") && view->SelectCell({900000, 0}));
        constexpr SkSize viewport{112, 76};
        view->Layout(viewport);
        view->ScrollTo(12, 21'600'000);
        CHECK_PARITY(view->GetViewport().frozen_ == 1);
        Comparison table(device, type, 256, 180);
        table.Compare("table", *view, Check::Edge, 1.f, viewport);
        table.Compare("table-scaled", *view, Check::Edge, 1.25f, viewport);
        view->ScrollTo(11.75, 21'600'003.5);
        table.Compare("table-fractional", *view, Check::Edge, 1.125f, viewport);
        table.Compare("table-150", *view, Check::Edge, 1.5f, viewport);
        table.Compare("table-retina", *view, Check::Edge, 2.f, viewport);
        CHECK_PARITY(table.failed_ == 0);
    }
#endif
#if !defined(XOS_UI_DISABLE_VIEW_GRID_VIEW)
    {
        auto view = std::make_shared<GridView>();
        auto data = std::make_shared<DataModel>([](RowId id,std::size_t){return std::to_string(id%100);});
        CHECK_PARITY(data->ResetRange(1'000'000) && data->Selection().Select(900000) &&
                     view->SetDataModel(data) && view->SetItemSize(30,28) && view->SetItemGap(4) &&
                     view->SetAttribute("row-text-color","#222225"));
        constexpr SkSize viewport{112,76};
        view->Layout(viewport);
        view->ScrollToIndex(900000);
        Comparison grid(device,type,256,180);
        grid.Compare("grid",*view,Check::Edge,1.f,viewport);
        grid.Compare("grid-fractional",*view,Check::Edge,1.125f,viewport);
        grid.Compare("grid-125",*view,Check::Edge,1.25f,viewport);
        grid.Compare("grid-150",*view,Check::Edge,1.5f,viewport);
        grid.Compare("grid-retina",*view,Check::Edge,2.f,viewport);
        CHECK_PARITY(grid.failed_==0);
    }
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    {
        auto view = std::make_shared<TreeTableView>();
        constexpr TreeNode nodes[] = {{0,0,true}, {1,1,true}, {2,2}, {3,1}, {4,0}, {5,1}};
        CHECK_PARITY(view->SetColumns({{"Name",130},{"Size",68}}) && view->SetNodes(nodes) &&
                     view->SetFrozenColumns(1) && view->SetRowHeight(24) &&
                     view->SetHeaderHeight(22) && view->SelectCell({2,0}));
        constexpr SkSize viewport{184,119};
        view->SetBackground(0xfffafafa);
        view->Layout(viewport);
        Comparison outline(device, type, 400, 270);
        outline.Compare("tree-table", *view, Check::Edge, 1.f, viewport);
        view->ScrollTo(5.5, 13.25);
        outline.Compare("tree-table-fractional", *view, Check::Edge, 1.125f, viewport);
        outline.Compare("tree-table-125", *view, Check::Edge, 1.25f, viewport);
        outline.Compare("tree-table-150", *view, Check::Edge, 1.5f, viewport);
        outline.Compare("tree-table-retina", *view, Check::Edge, 2.f, viewport);
        CHECK_PARITY(outline.failed_ == 0);
    }
#endif
    CHECK_PARITY(test.failed_ == 0);
}

class Probe final : public Element {
public:
    explicit Probe(const std::function<void(SkCanvas&)>& extra) : extra_(extra) {}
    bool ran_ = false;

private:
    void OnDraw(SkCanvas& canvas, const SkRect&) override {
        if (ran_) return;
        ran_ = true;
        CHECK_PARITY(canvas.recordingContext());
        TestScenes(canvas, kBGRA_8888_SkColorType);
        TestScenes(canvas, kRGBA_8888_SkColorType);
        extra_(canvas);
    }
    const std::function<void(SkCanvas&)>& extra_;
};
}

void RunRenderParity(BackendKind kind, const std::function<void(SkCanvas&)>& extra) {
    auto app = Application::Create(kind);
    CHECK_PARITY(app && (kind == BackendKind::AUTOMATIC || app->GetBackend() == kind));
    auto window = app->OpenWindow(
        {.title_ = "UI render parity", .width_ = 320, .height_ = 160, .render_mode_ = RenderMode::GPU});
    CHECK_PARITY(window);
    auto probe = std::make_shared<Probe>(extra);
    auto host = ElementHost::Attach(window, probe);
    CHECK_PARITY(host);
    bool submitted = false;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        CHECK_PARITY(frame.render_mode_ == RenderMode::GPU);
        submitted = true;
    });
    const auto deadline = Window::Clock::now() + 60s;
    while (!submitted) {
        CHECK_PARITY(Window::Clock::now() < deadline && app->Pump(20ms));
    }
    CHECK_PARITY(probe->ran_);
    window->SetFrameSubmissionCallback({});
    window->Close();
    std::puts("PASS native GPU submission");
}
