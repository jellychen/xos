/** Small, resolution-independent landscape thumbnails for the virtual asset browser. */
#include "grid-specimen.h"

#include "ui/intl/localization-manager.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#if __has_include("include/effects/SkGradient.h")
#include "include/effects/SkGradient.h"
#else
#include "include/effects/SkGradientShader.h"
#endif
#include <array>

namespace XOS::UI::Sample {
namespace {
struct Scene {
    const char* title;
    const char* zh;
    SkColor     zenith, horizon, far, near, foreground;
    float       sun, altitude;
};

constexpr Scene scenes[] = {
    {"Blue hour",
     "蓝调时刻", 0xff677fe0,
     0xffefc9cd, 0xff7884be,
     0xff485899, 0xff203469,
     .72f, .30f                                                                                     },
    {  "Saffron", "金色沙丘", 0xffec8664, 0xffffde9e, 0xffdc8a5b, 0xffac5641, 0xff663634, .31f, .37f},
    {  "Glacier", "冰川来信", 0xff70aec8, 0xffe7f1ed, 0xff82a9bf, 0xff427895, 0xff16465e, .44f, .24f},
    {"Afterglow",     "晚霞", 0xff996b9a, 0xffffb499, 0xffa35c81, 0xff713e68, 0xff38274e, .69f, .39f},
    {"Pine mist",
     "松林薄雾", 0xff70a39d,
     0xfff8ebbc, 0xff67958c,
     0xff376d68, 0xff1c4043,
     .64f, .27f                                                                                     },
    { "Low tide",     "潮汐", 0xff407bdd, 0xffa0dbff, 0xff427db4, 0xff2b609b, 0xff143767, .29f, .28f},
    {"Rose dusk",
     "暮色玫瑰", 0xffe9919c,
     0xffffdec7, 0xffc07385,
     0xff9a5265, 0xff623950,
     .50f, .35f                                                                                     },
    { "Solstice",     "夏至", 0xffb7a381, 0xffffe6a9, 0xffc99a63, 0xff906642, 0xff533d33, .29f, .36f},
    { "Moonrise",     "月出", 0xff28376f, 0xffa399d3, 0xff545a9a, 0xff393d76, 0xff192346, .61f, .24f},
    {  "Juniper", "山间青柏", 0xff86b2b8, 0xffe7dabc, 0xff70908d, 0xff496970, 0xff243f48, .36f, .33f},
    { "Red rock",     "赤岩", 0xffd2725c, 0xffffd08b, 0xffc56543, 0xff8a4533, 0xff512f35, .63f, .30f},
    {"Highlands",     "远山", 0xff8d93ce, 0xffeedee9, 0xff8a88b1, 0xff5e5d8b, 0xff32335d, .45f, .30f}
};

struct Artwork {
    sk_sp<SkShader>       sky;
    std::array<SkPath, 3> ridges;

    explicit Artwork(std::size_t id) {
        const auto&   scene  = scenes[id];
        const SkPoint axis[] = {
            {0,    0},
            {0, .65f}
        };
#if __has_include("include/effects/SkGradient.h")
        const SkColor4f colors[] = {
            SkColor4f::FromColor(scene.zenith), SkColor4f::FromColor(scene.horizon)};
        const SkGradient gradient(SkGradient::Colors(colors, SkTileMode::kClamp), {});
        sky = SkShaders::LinearGradient(axis, gradient);
#else
        const SkColor colors[] = {scene.zenith, scene.horizon};
        sky = SkGradientShader::MakeLinear(axis, colors, nullptr, 2, SkTileMode::kClamp);
#endif
        for (unsigned i = 0; i < 3; ++i) {
            const float   base = .46f + i * .14f;
            SkPathBuilder path;
            path.moveTo(0, base);
            for (int j = 1; j <= 8; ++j) {
                const float peak =
                    base + .04f - .018f * ((id * 17 + j * (13 + i * 3) + j * j * 7) % 12);
                if ((id + i) % 3 == 0) {
                    path.lineTo(j / 8.f, peak);
                } else {
                    path.quadTo((j - .5f) / 8.f, peak - .02f, j / 8.f, (base + peak) * .5f);
                }
            }
            path.lineTo(1, 1).lineTo(0, 1).close();
            ridges[i] = path.detach();
        }
    }
};

class Tile final : public Label {
public:

    Tile() {
        SetTextColor(SK_ColorWHITE);
        SetFontSize(12);
        SetTextEllipsis(true);
        SetAttribute("font-weight", "550");
    }

    void Bind(RowId id, std::string_view title) {
        index_ = id % std::size(scenes);
        SetText(title);
    }

private:

    void OnDraw(SkCanvas& canvas, const SkRect& rect) override {
        // Each reusable view draws a single artwork. No image-sized cache per record.
        static const auto art = [] {
            return []<std::size_t... I>(std::index_sequence<I...>) {
                return std::array{Artwork(I)...};
            }(std::make_index_sequence<std::size(scenes)>{});
        }();
        const auto& scene     = scenes[index_];
        const auto& landscape = art[index_];
        const bool  selected  = GetStates().Has(ElementState::SELECTED);
        const auto  box       = rect.makeInset(3, 3);
        if (box.isEmpty()) {
            return;
        }
        SkPaint paint;
        paint.setAntiAlias(true);
        if (selected || GetStates().Has(ElementState::HOVER)) {
            paint.setColor(selected ? 0xff3478f6 : 0x803478f6);
            paint.setStyle(SkPaint::kStroke_Style);
            paint.setStrokeWidth(selected ? 2.f : 1.f);
            canvas.drawRoundRect(rect.makeInset(1, 1), 10, 10, paint);
            paint.setStyle(SkPaint::kFill_Style);
        }
        {
            SkAutoCanvasRestore restore(&canvas, true);
            canvas.clipRRect(SkRRect::MakeRectXY(box, 7, 7), true);
            canvas.translate(box.left(), box.top());
            canvas.scale(box.width(), box.height());
            paint.setShader(landscape.sky);
            canvas.drawPaint(paint);
            paint.setShader(nullptr);
            paint.setColor(0xffffefd0);
            const float radius = .105f * box.height() / box.width();
            canvas.drawOval(
                SkRect::MakeLTRB(
                    scene.sun - radius,
                    scene.altitude - .105f,
                    scene.sun + radius,
                    scene.altitude + .105f),
                paint);
            const SkColor colors[] = {scene.far, scene.near, scene.foreground};
            for (unsigned i = 0; i < 3; ++i) {
                paint.setColor(colors[i]);
                canvas.drawPath(landscape.ridges[i], paint);
            }
        }
        DrawText(
            canvas,
            SkRect::MakeLTRB(box.left() + 9, box.bottom() - 26, box.right() - 7, box.bottom() - 2),
            false);
        if (selected) {
            const float x = box.right() - 14, y = box.top() + 14;
            paint.setColor(0xff3478f6);
            canvas.drawCircle(x, y, 9, paint);
            paint.setColor(SK_ColorWHITE);
            paint.setStyle(SkPaint::kStroke_Style);
            paint.setStrokeWidth(1.7f);
            paint.setStrokeCap(SkPaint::kRound_Cap);
            canvas.drawCircle(x, y, 9, paint);
            canvas.drawLine(x - 3.5f, y, x - 1, y + 2.5f, paint);
            canvas.drawLine(x - 1, y + 2.5f, x + 3.8f, y - 2.7f, paint);
        }
    }

    std::size_t index_ = 0;
};
}

std::shared_ptr<Bindings> MakeGridBindings() {
    const bool zh       = LocalizationManager::GetInstance().GetLocale().starts_with("zh");
    auto       bindings = std::make_shared<Bindings>();
    auto       data     = std::make_shared<DataModel>([zh](RowId id, std::size_t) {
        const auto& scene = scenes[id % std::size(scenes)];
        std::string title = zh ? scene.zh : scene.title;
        if (id >= std::size(scenes)) {
            title += " " + std::to_string(1 + id / std::size(scenes));
        }
        return title;
    });
    data->ResetRange(1'000'000);
    data->Selection().Select(2);
    bindings->AddModel("art", data);
    bindings->AddItemTemplate(
        "landscape",
        [] { return std::make_shared<Tile>(); },
        [data](Element& item, std::size_t index) {
            static_cast<Tile&>(item).Bind(*data->IdAt(index), data->TextAt(index));
        });
    return bindings;
}

void AttachGridDemo(ElementGroup& group) {
    const auto grid   = std::dynamic_pointer_cast<GridView>(group.FindViewById("sample"));
    const auto size   = std::dynamic_pointer_cast<SegmentedControl>(group.FindViewById("density"));
    const auto status = std::dynamic_pointer_cast<Label>(group.FindViewById("art-count"));
    const bool zh     = LocalizationManager::GetInstance().GetLocale().starts_with("zh");
    if (zh) {
        group.FindViewById("art-title")->SetAttribute("text", "风景素材");
        grid->SetAttribute("accessibility-label", "风景素材");
        size->SetAttribute("items", "紧凑|大图");
        size->SetAttribute("accessibility-label", "缩略图大小");
    }
    size->SetOnSelectionChanged([weak = std::weak_ptr(grid)](std::size_t index) {
        if (auto view = weak.lock()) {
            view->SetItemSize(index ? 154 : 116, index ? 139 : 90);
        }
    });
    const auto update = [zh, data = grid->GetDataModel(), weak = std::weak_ptr(status)] {
        if (auto label = weak.lock()) {
            const auto count = std::to_string(data->Selection().Count());
            label->SetText(zh ? "已选 " + count + " 项" : count + " selected");
        }
    };
    grid->AddEventListener("selection-set-changed", [update](ViewEvent&) { update(); });
    update();
}
}
