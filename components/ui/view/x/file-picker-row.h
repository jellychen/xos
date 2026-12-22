/**
 * @file file-picker-row.h
 * @brief Paints the recyclable rows of the file picker.
 */

#ifndef NXR_UI_VIEW_X_FILE_PICKER_ROW_H
#define NXR_UI_VIEW_X_FILE_PICKER_ROW_H

#include "file-picker-model.h"
#include "view/attr/attributes.h"
#include "view/attr/theme.h"
#include "view/base/element-group.h"
#include "view/controller/basic/label.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"

#include <array>
#include <ctime>
#include <utility>

namespace XOS::UI::Detail {

namespace FS = std::filesystem;

/** @brief Format the most significant size units without allocating a locale facet. */
inline std::string SizeText(std::optional<std::uintmax_t> size) {
    if (!size) {
        return {};
    }
    constexpr std::array units{" B", " KB", " MB", " GB", " TB", " PB", " EB"};
    double               value = static_cast<double>(*size);
    std::size_t          unit  = 0;
    while (value >= 1024 && unit + 1 < units.size()) {
        value /= 1024;
        ++unit;
    }
    if (unit >= 2 && value < 10) {
        const auto tenths = static_cast<unsigned>(value * 10 + .5);
        return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + units[unit];
    }
    return std::to_string(static_cast<std::uintmax_t>(value + .5)) + units[unit];
}

/** @brief Format the timestamp in the system time zone. */
inline std::string ModifiedText(std::optional<FS::file_time_type> time, bool chinese) {
    if (!time) {
        return {};
    }
#if defined(_MSVC_STL_VERSION)
    // MSVC's file clock converts through UTC instead of exposing to_sys.
    const auto systemTime = std::chrono::clock_cast<std::chrono::system_clock>(*time);
#else
    const auto systemTime = FS::file_time_type::clock::to_sys(*time);
#endif
    const auto stamp = std::chrono::system_clock::to_time_t(
        std::chrono::time_point_cast<std::chrono::system_clock::duration>(systemTime));
    std::tm local{};
#if defined(_WIN32)
    if (localtime_s(&local, &stamp) != 0) {
        return {};
    }
#else
    if (!localtime_r(&stamp, &local)) {
        return {};
    }
#endif
    std::array<char, 24> text{};
    const auto           count = std::strftime(
        text.data(), text.size(), chinese ? "%m月%d日 %H:%M" : "%Y-%m-%d %H:%M", &local);
    return {text.data(), count};
}

/** @brief A reusable details row with separate name, modification and size columns. */
class FilePickerRow final : public ElementGroup {
public:

    /** @brief Create a row whose visible cells share the same layout as the details header. */
    explicit FilePickerRow(std::function<void(std::size_t, bool, bool)> activate)
        : activate_(std::move(activate)) {
        EditLayout([](auto node) {
            YGNodeStyleSetFlexDirection(node, YGFlexDirectionRow);
            YGNodeStyleSetPadding(node, YGEdgeLeft, 35);
            YGNodeStyleSetPadding(node, YGEdgeRight, 10);
        });
        SetCornerRadius(6);
        name_->SetTextEllipsis(true);
        name_->EditLayout([](auto node) {
            YGNodeStyleSetFlexBasis(node, 0);
            YGNodeStyleSetFlexGrow(node, 1);
            YGNodeStyleSetPadding(node, YGEdgeRight, 8);
        });
        modified_->SetAttribute("width", "129");
        size_->SetAttribute("width", "76");
        size_->SetAttribute("text-align", "right");
        for (const auto& label : {name_, modified_, size_}) {
            label->SetAttribute("padding-left", "4");
            label->SetTextEllipsis(true);
            AddChild(label);
        }
        name_->SetFontSize(13);
        modified_->SetFontSize(11.5);
        size_->SetFontSize(11.5);
    }

    /** @brief Bind one projected entry to this physical row. */
    void Bind(
        std::size_t        index,
        const PickerEntry& entry,
        bool               selected,
        bool               cursor,
        const Theme&       theme,
        bool               chinese) {
        if (index_ != index || name_->GetText() != entry.name_) {
            pressed_ = false;
        }
        index_           = index;
        folder_          = entry.directory_;
        image_           = !entry.directory_ && !PickerImageKind(entry.filename_).empty();
        cursor_          = cursor;
        selected_        = selected;
        const auto color = [&](std::string_view key, SkColor fallback) {
            const auto resolved = theme.Resolve(key);
            return resolved ? ParseColor(*resolved).value_or(fallback) : fallback;
        };
        name_->SetText(entry.name_);
        name_->SetTextColor(color(selected ? "@color/picked-ink" : "@color/ink", SK_ColorBLACK));
        modified_->SetText(ModifiedText(entry.modified_, chinese));
        size_->SetText(SizeText(entry.bytes_));
        const auto muted = color("@color/muted", SK_ColorGRAY);
        modified_->SetTextColor(muted);
        size_->SetTextColor(muted);
        ink_   = folder_ || image_ ? color("@color/mark", muted) : muted;
        line_  = color("@color/line", SK_ColorGRAY);
        focus_ = color("@color/focus", muted);
        SetPhysicalBorder(selected ? 1 : 0, color("@color/picked-line", muted));
        SetBackground(selected ? color("@color/highlight", SK_ColorLTGRAY) : SK_ColorTRANSPARENT);
        if (!selected) {
            SetStateStyle(
                ElementState::HOVER, {.background_ = color("@color/hover", SK_ColorLTGRAY)});
        } else {
            SetStateStyle(
                ElementState::HOVER, {.background_ = color("@color/highlight", SK_ColorLTGRAY)});
        }
        Invalidate();
    }

protected:

    /** @brief Draw the file/folder mark and the keyboard cursor. */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
        const auto mid = bounds.centerY();
        SkPaint    paint;
        paint.setAntiAlias(true);
        paint.setColor(ink_);
        paint.setStyle(SkPaint::kStroke_Style);
        paint.setStrokeWidth(1.2f);
        paint.setStrokeJoin(SkPaint::kRound_Join);
        SkPathBuilder icon;
        if (folder_) {
            icon.moveTo(11, mid - 5)
                .lineTo(16, mid - 5)
                .lineTo(18, mid - 3)
                .lineTo(25, mid - 3)
                .lineTo(25, mid + 5)
                .lineTo(11, mid + 5)
                .close();
        } else if (image_) {
            icon.moveTo(11, mid - 6)
                .lineTo(24, mid - 6)
                .lineTo(24, mid + 6)
                .lineTo(11, mid + 6)
                .close();
            icon.moveTo(11, mid + 4)
                .lineTo(16, mid)
                .lineTo(19, mid + 3)
                .lineTo(21, mid + 1)
                .lineTo(24, mid + 4);
            icon.moveTo(20, mid - 3).lineTo(20.2f, mid - 3);
        } else {
            icon.moveTo(13, mid - 6)
                .lineTo(20, mid - 6)
                .lineTo(23, mid - 3)
                .lineTo(23, mid + 6)
                .lineTo(13, mid + 6)
                .close();
            icon.moveTo(20, mid - 6).lineTo(20, mid - 3).lineTo(23, mid - 3);
        }
        canvas.drawPath(icon.detach(), paint);
        if (!selected_) {
            paint.setColor(line_);
            paint.setStrokeWidth(0.5f);
            canvas.drawLine(35, bounds.bottom(), bounds.right() - 10, bounds.bottom(), paint);
        }
        if (cursor_ && !selected_) {
            paint.setColor(focus_);
            canvas.drawRoundRect(bounds.makeInset(2, 2), 3, 3, paint);
        }
    }

    /** @brief Activate only when a primary click is released on the same recycled row. */
    bool OnPointer(const PointerEvent& event) override {
        if (event.type_ == PointerEvent::Type::DOWN) {
            pressed_ = true;
            extend_  = event.extend_selection_;
            toggle_  = event.toggle_selection_;
            return true;
        }
        if (event.type_ == PointerEvent::Type::CANCEL) {
            return std::exchange(pressed_, false);
        }
        if (event.type_ == PointerEvent::Type::UP && std::exchange(pressed_, false)) {
            if (ContainsLocalPoint(SkPoint::Make(event.x_, event.y_))) {
                activate_(index_, extend_, toggle_);
            }
            return true;
        }
        return false;
    }

private:

    /** @brief Flexible filename cell. */
    std::shared_ptr<Label> name_ = std::make_shared<Label>();
    /** @brief Fixed-width modification cell. */
    std::shared_ptr<Label> modified_ = std::make_shared<Label>();
    /** @brief Fixed-width size cell. */
    std::shared_ptr<Label> size_ = std::make_shared<Label>();
    /** @brief Receiver of a completed primary click. */
    std::function<void(std::size_t, bool, bool)> activate_;
    /** @brief Projection index of the current binding. */
    std::size_t index_ = 0;
    /** @brief File or folder icon color. */
    SkColor ink_ = SK_ColorGRAY;
    /** @brief Outline color for the keyboard row. */
    SkColor focus_ = SK_ColorGRAY;
    /** @brief Subtle divider beneath ordinary rows. */
    SkColor line_ = SK_ColorGRAY;
    /** @brief True for a folder. */
    bool folder_ = false;
    /** @brief True for a supported raster image. */
    bool image_ = false;
    /** @brief True for the keyboard cursor. */
    bool cursor_ = false;
    /** @brief True when included in the selection. */
    bool selected_ = false;
    /** @brief Tracks the current primary pointer press. */
    bool pressed_ = false;
    /** @brief True when Shift was held at press time. */
    bool extend_ = false;
    /** @brief True when Command or Control was held at press time. */
    bool toggle_ = false;
};

}

#endif
