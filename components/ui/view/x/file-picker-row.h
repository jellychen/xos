/**
 * @file file-picker-row.h
 * @brief Paints the recyclable rows of the file picker.
 */

#ifndef NXR_UI_VIEW_X_FILE_PICKER_ROW_H
#define NXR_UI_VIEW_X_FILE_PICKER_ROW_H

#include "file-picker-art.h"
#include "../attr/attributes.h"
#include "../attr/theme.h"
#include "../base/element-group.h"
#include "../controller/basic/label.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <array>
#include <ctime>
#include <utility>

namespace XOS::UI::Detail {

namespace FS = std::filesystem;

/**
 * @brief Format the most significant size units without allocating a locale facet.
 * @param size Requested dimensions.
 * @return Human-readable file size.
 */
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

/**
 * @brief Format the timestamp in the system time zone.
 * @param time Time at which to evaluate the current state.
 * @param chinese Whether to use Chinese interface labels.
 * @return Display text for the modification time.
 */
inline std::string ModifiedText(std::optional<FS::file_time_type> time, bool chinese) {
    if (!time) {
        return {};
    }
#if defined(_MSVC_STL_VERSION)
    /*
     * MSVC's file clock converts through UTC instead of exposing to_sys.
     */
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

/**
 * @brief A reusable details row with separate name, modification and size columns.
 */
class FilePickerRow final : public ElementGroup {
public:

    /**
     * @brief Create a row whose visible cells share the same layout as the details header.
     * @param activate Activate.
     */
    explicit FilePickerRow(std::function<void(std::size_t, bool, bool)> activate)
        : activate_(std::move(activate)) {
        EditLayout([](auto node) {
            YGNodeStyleSetFlexDirection(node, YGFlexDirectionRow);
            YGNodeStyleSetPadding(node, YGEdgeLeft, 36);
            YGNodeStyleSetPadding(node, YGEdgeRight, 12);
        });
        SetCornerRadius(7);
        SetDesktopTransition();
        name_->SetTextOverflow(Label::TextOverflow::FILENAME);
        name_->EditLayout([](auto node) {
            YGNodeStyleSetFlexBasis(node, 0);
            YGNodeStyleSetFlexGrow(node, 1);
            YGNodeStyleSetPadding(node, YGEdgeRight, 8);
        });
        modified_->SetAttribute("width", "122");
        size_->SetAttribute("width", "69");
        size_->SetAttribute("text-align", "right");
        for (const auto& label : {name_, modified_, size_}) {
            label->SetAttribute("padding-left", "4");
            AddChild(label);
        }
        name_->SetFontSize(13);
        modified_->SetFontSize(12);
        size_->SetFontSize(12);
    }

    /**
     * @brief Bind one projected entry to this physical row.
     * @param index Zero-based position in the collection.
     * @param entry Directory item being examined.
     * @param selected Selected.
     * @param cursor Cursor.
     * @param theme Palette and metrics for the current appearance.
     * @param chinese Whether to use Chinese interface labels.
     * @param dark Whether the dark appearance is active.
     */
    void Bind(
        std::size_t        index,
        const PickerEntry& entry,
        bool               selected,
        bool               cursor,
        const Theme&       theme,
        bool               chinese,
        bool               dark) {
        if (index_ != index || name_->GetText() != entry.name_) {
            pressed_ = false;
        }
        index_            = index;
        const auto symbol = PickerEntrySymbol(entry);
        picture_          = PickerPicture(symbol, dark);
        thumbnail_.reset();
        awaiting_thumbnail_ = symbol == PickerSymbol::PHOTO && entry.bytes_ && *entry.bytes_ > 0 &&
                              *entry.bytes_ <= thumbnail_byte_limit_;
        cursor_          = cursor;
        selected_        = selected;
        const auto color = [&](std::string_view key, SkColor fallback) {
            const auto resolved = theme.Resolve(key);
            return resolved ? ParseColor(*resolved).value_or(fallback) : fallback;
        };
        name_->SetText(entry.name_);
        name_->SetTextColor(color(selected ? "@color/picked-ink" : "@color/ink", SK_ColorBLACK));
        modified_->SetText(ModifiedText(entry.modified_, chinese));
        size_->SetText(entry.directory_ ? "—" : SizeText(entry.bytes_));
        const auto muted = color(selected ? "@color/picked-ink" : "@color/muted", SK_ColorGRAY);
        modified_->SetTextColor(muted);
        size_->SetTextColor(muted);
        focus_ = color("@color/focus", muted);
        SetPhysicalBorder(selected ? 1 : 0, color("@color/picked-line", muted));
        SetBackground(selected ? color("@color/highlight", SK_ColorLTGRAY) : SK_ColorTRANSPARENT);
        SetStateStyle(
            ElementState::HOVER,
            {.background_ = color(selected ? "@color/highlight" : "@color/hover", SK_ColorLTGRAY)});
        SetStateStyle(
            ElementState::PRESSED,
            {.background_ =
                 color(selected ? "@color/highlight" : "@color/pressed", SK_ColorLTGRAY)});
        Invalidate();
    }

    /**
     * @brief Larger files are read only after explicit selection for the inspector.
     */
    static constexpr std::size_t thumbnail_byte_limit_ = 2 * 1024 * 1024;

    /**
     * @brief The current projection index, only while a small image is needed.
     * @return The matching position, or no value if unavailable.
     */
    [[nodiscard]] std::optional<std::size_t> PendingThumbnail() const noexcept {
        return awaiting_thumbnail_ ? std::optional(index_) : std::nullopt;
    }

    /**
     * @brief Replace only the artwork. An unavailable preview keeps the file type symbol.
     * @param image Image available to the renderer.
     */
    void SetThumbnail(sk_sp<SkImage> image) {
        awaiting_thumbnail_ = false;
        if (image) {
            thumbnail_ = std::move(image);
            Invalidate();
        }
    }

protected:

    /**
     * @brief Paint a cropped miniature or a vector symbol without changing the row geometry.
     * @param canvas Canvas borrowed for the drawing operation.
     * @param bounds Rectangle delimiting the operation.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
        if (thumbnail_) {
            const auto          tile    = SkRect::MakeXYWH(10, bounds.centerY() - 10, 20, 20);
            const auto          outline = SkRRect::MakeRectXY(tile, 4, 4);
            SkAutoCanvasRestore restore(&canvas, true);
            canvas.clipRRect(outline, true);
            const auto fit = FitRect(SkSize::Make(thumbnail_->dimensions()), tile, true);
            canvas.drawImageRect(thumbnail_, fit, SkSamplingOptions(SkFilterMode::kLinear));
            SkPaint edge;
            edge.setAntiAlias(true);
            edge.setColor(0x28000000);
            edge.setStyle(SkPaint::kStroke_Style);
            edge.setStrokeWidth(0);
            canvas.drawRRect(outline, edge);
        } else {
            DrawPickerSymbol(canvas, picture_, {20, bounds.centerY()}, 20);
        }
        if (cursor_ && !selected_) {
            SkPaint paint;
            paint.setAntiAlias(true);
            paint.setColor(focus_);
            paint.setStyle(SkPaint::kStroke_Style);
            paint.setStrokeWidth(1.25f);
            canvas.drawRoundRect(bounds.makeInset(1, 1), 7, 7, paint);
        }
    }

    /**
     * @brief Activate only when a primary click is released on the same recycled row.
     * @param event Input or control event being dispatched.
     * @return True if the control handled the pointer event.
     */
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

    /**
     * @brief Flexible filename cell.
     */
    std::shared_ptr<Label> name_ = std::make_shared<Label>();

    /**
     * @brief Fixed-width modification cell.
     */
    std::shared_ptr<Label> modified_ = std::make_shared<Label>();

    /**
     * @brief Fixed-width size cell.
     */
    std::shared_ptr<Label> size_ = std::make_shared<Label>();

    /**
     * @brief Receiver of a completed primary click.
     */
    std::function<void(std::size_t, bool, bool)> activate_;

    /**
     * @brief Projection index of the current binding.
     */
    std::size_t index_ = 0;

    /**
     * @brief Immutable file mark shared with the inspector.
     */
    const SkPicture* picture_ = nullptr;

    /**
     * @brief A recycled row never retains the previous file's photograph.
     */
    sk_sp<SkImage> thumbnail_;

    /**
     * @brief Whether the current row is waiting for its asynchronous preview.
     */
    bool awaiting_thumbnail_ = false;

    /**
     * @brief Outline color for the keyboard row.
     */
    SkColor focus_ = SK_ColorGRAY;

    /**
     * @brief True for the keyboard cursor.
     */
    bool cursor_ = false;

    /**
     * @brief True when included in the selection.
     */
    bool selected_ = false;

    /**
     * @brief Tracks the current primary pointer press.
     */
    bool pressed_ = false;

    /**
     * @brief True when Shift was held at press time.
     */
    bool extend_ = false;

    /**
     * @brief True when Command or Control was held at press time.
     */
    bool toggle_ = false;
};

}

#endif
