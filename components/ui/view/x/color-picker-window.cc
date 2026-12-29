/**
 * @file color-picker-window.cc
 * @brief Connects color channels, text input, presets and native window completion.
 */

#include "color-picker-window.h"

#include "color-picker-surface.h"
#include "dialog.h"
#include "dialog-theme.h"

#include "../../backend/application.h"
#include "../../backend/text-input-event.h"
#include "../../backend/window.h"
#include "../../builder/layout-builder.h"
#include "../../intl/localization-manager.h"
#include "../attr/attributes.h"
#include "../attr/theme-session.h"
#include "../base/element-group.h"
#include "../base/element-host.h"
#include "../controller/basic/button.h"
#include "../controller/basic/text-field.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <limits>
#include <utility>

namespace XOS::UI {
namespace {

using Detail::ColorPickerSurface;
using Kind = ColorPickerSurface::Kind;

constexpr std::array<std::string_view, 4> kChannels{"red", "green", "blue", "alpha"};
constexpr std::size_t                     kHex         = kChannels.size();
constexpr std::size_t                     kFieldCount  = kHex + 1;
constexpr int                             kTitleHeight = 34;
constexpr int                             kBodyInset   = 6;

/*
 * The plane absorbs variations in available height. Neither invalid input nor changing
 * the number of digits in a value can move a track under the pointer.
 */
constexpr auto kLayout = R"xml(
<Flex width="100%" height="100%" background="@color/stage" padding-horizontal="14">
  <Flex id="picker-titlebar" window-drag="true" margin-horizontal="-14" background="@color/stage"
        padding-horizontal="14" justify-content="center">
    <Label id="picker-title" height="22" font-size="13" font-weight="600"
           text-align="center" text-color="@color/ink"/>
  </Flex>
  <Flex id="plane" flex-basis="0" flex-grow="1" min-height="72" margin-horizontal="-8"/>
  <Flex id="channels" height="48">
    <Flex id="preview" position="absolute" top="2" width="44" height="44"/>
    <Flex id="hue-row" height="24" flex-direction="row" align-items="center">
      <Element width="49" />
      <Flex id="hue" height="24" flex-grow="1"/>
      <Label id="hue-value" style="ChannelValue"/>
    </Flex>
    <Flex id="opacity-row" height="24" flex-direction="row" align-items="center">
      <Element width="49" />
      <Flex id="opacity" height="24" flex-grow="1"/>
      <Label id="opacity-value" style="ChannelValue"/>
    </Flex>
  </Flex>
  <Flex id="value-group" style="ColorEntry" flex-grow="0" height="32" margin-top="9" padding-left="10" padding-right="3">
    <Label id="hex-label" font-size="11" font-weight="600" text-color="@color/muted" max-width="58"/>
    <TextField id="hex" style="DialogInlineInput" height="30" font-size="13" direction="ltr" max-length="64"/>
    <Button id="copy" style="DialogIcon" width="27" height="26" min-height="0" icon-size="14"/>
  </Flex>
  <Flex id="rgba" flex-direction="row" direction="ltr" gap="6" margin-top="7" height="30">
    <Flex style="ColorEntry">
      <Label style="ChannelLetter" text="R"/>
      <TextField id="red" style="ChannelInput"/>
    </Flex>
    <Flex style="ColorEntry">
      <Label style="ChannelLetter" text="G"/>
      <TextField id="green" style="ChannelInput"/>
    </Flex>
    <Flex style="ColorEntry">
      <Label style="ChannelLetter" text="B"/>
      <TextField id="blue" style="ChannelInput"/>
    </Flex>
    <Flex style="ColorEntry">
      <Label style="ChannelLetter" text="A"/>
      <TextField id="alpha" style="ChannelInput"/>
    </Flex>
  </Flex>
  <Flex flex-direction="row" height="28" margin-top="6" align-items="center">
    <Label id="presets-label" font-size="12" text-color="@color/muted" font-weight="500"
           flex-grow="1" min-width="0"/>
    <Label id="hex-hint" wrap="true" font-size="11" text-color="@color/error"
           flex-grow="1" flex-basis="0" min-width="0" height="28"/>
    <Button id="reset" style="DialogQuiet" font-size="12" height="25" min-height="0"
            padding-vertical="0" padding-horizontal="5" icon-size="11" icon-gap="4"
            text-color="@color/mark" margin-horizontal="-4" />
  </Flex>
  <Flex id="presets" height="22" margin-top="2" flex-direction="row" align-items="center"
        justify-content="space-between" />
  <Element height="1" background="@color/rule" margin-top="13" margin-horizontal="-14"/>
  <Flex height="56" flex-direction="row" align-items="center" padding-horizontal="14"
        margin-horizontal="-14" background="@color/chrome" gap="9">
    <Button id="cancel" style="DialogButton" flex-basis="0" flex-grow="1" min-width="0"
            icon="close" icon-size="12" icon-gap="5"/>
    <Button id="apply" style="DialogPrimary" flex-basis="0" flex-grow="1" min-width="0"
            icon="check" icon-size="12" icon-gap="5" disabled-border-color="@color/field-line"/>
  </Flex>
</Flex>)xml";

/**
 * @brief Derive the picker palette for the current appearance.
 * @param appearance Active system or application appearance.
 * @return Shared theme session, or null if unavailable.
 */
std::shared_ptr<ThemeSession> MakeTheme(WindowAppearance appearance) {
    Theme theme;
    Detail::InstallDialogTheme(theme, appearance);
    const bool rtl = LocalizationManager::GetInstance().GetDirection() == "rtl";
    theme.SetStyle(
        "ChannelValue",
        {
            {     "width",                   "36"},
            { "font-size",                   "12"},
            {"text-align", rtl ? "left" : "right"},
            {"text-color",           "@color/ink"}
    });
    theme.SetStyle(
        "ColorEntry",
        {
            {"flex-direction",               "row"},
            {   "align-items",            "center"},
            {     "flex-grow",                 "1"},
            {     "min-width",                 "0"},
            {    "background",     "@color/recess"},
            { "corner-radius",                 "8"},
            {  "border-width",          "hairline"},
            {  "border-color", "@color/field-line"}
    });
    theme.SetStyle(
        "ChannelLetter",
        {
            {      "width",           "16"},
            { "text-align",        "right"},
            {  "font-size",           "11"},
            {"font-weight",          "600"},
            { "text-color", "@color/muted"}
    });
    theme.SetStyle(
        "ChannelInput",
        {
            {            "height",  "28"},
            {         "font-size",  "12"},
            {        "max-length",   "8"},
            {       "margin-left",  "-2"},
            {"padding-horizontal",   "0"},
            {         "direction", "ltr"}
    },
        "DialogInlineInput");
    return std::make_shared<ThemeSession>(std::move(theme));
}

constexpr std::array<SkColor, 10> kPresets{
    0xFF191919,
    0xFFFFFFFF,
    0xFFEB4D57,
    0xFFFA873E,
    0xFFF6BE34,
    0xFF35B677,
    0xFF28B9C6,
    0xFF3265E8,
    0xFF825AEA,
    0xFFA05C9F,
};

/**
 * @brief Format the caption shown on the color picker.
 * @param id Stable identifier for the target.
 * @param fallback Fallback.
 * @return Display caption for the picker window.
 */
std::string Caption(std::string_view id, std::string_view fallback) {
    const auto& language = LocalizationManager::GetInstance();
    return language.Format(id).value_or(std::string(fallback));
}

/**
 * @brief Encode RGB or CSS-style RGBA for the entry field.
 * @param color Resolved color to show.
 * @return Hexadecimal color with alpha last when it is translucent.
 */
std::string FormatEntry(SkColor color) {
    const auto argb = ColorPickerWindow::FormatHex(color);
    if (argb.size() == 9) {
        return "#" + argb.substr(3) + argb.substr(1, 2);
    }
    return argb;
}

/**
 * @brief Parse an exact CSS-style color entry.
 * @param text Six RGB or eight RGBA digits, optionally preceded by a hash.
 * @param alpha Current opacity, kept when the entry contains six digits.
 * @return Parsed ARGB color on success.
 */
std::optional<SkColor> ParseEntry(std::string_view text, U8CPU alpha) noexcept {
    const auto first = text.find_first_not_of(" \t");
    if (first == text.npos) {
        return {};
    }
    text = text.substr(first, text.find_last_not_of(" \t") - first + 1);
    if (text.starts_with('#')) {
        text.remove_prefix(1);
    }
    if (text.size() != 6 && text.size() != 8) {
        return {};
    }
    std::uint32_t value      = 0;
    const auto    end        = text.data() + text.size();
    const auto [stop, error] = std::from_chars(text.data(), end, value, 16);
    if (error != std::errc{} || stop != end) {
        return {};
    }
    return text.size() == 6 ? SkColorSetA(value, alpha) : (value >> 8) | (value << 24);
}

/**
 * @brief Select black or white ink using relative sRGB luminance.
 * @param color Opaque control fill.
 * @return The ink with the higher contrast ratio.
 */
SkColor ContrastingInk(SkColor color) {
    const auto linear = [](U8CPU channel) {
        const auto value = channel / 255.;
        return value <= .04045 ? value / 12.92 : std::pow((value + .055) / 1.055, 2.4);
    };
    const auto luminance = .2126 * linear(SkColorGetR(color)) + .7152 * linear(SkColorGetG(color)) +
                           .0722 * linear(SkColorGetB(color));
    return luminance > .179 ? SK_ColorBLACK : SK_ColorWHITE;
}

/**
 * @brief Shared vector artwork so the two small actions also work in builds without SVG.
 */
class PickerIcon final : public Element {
public:

    /**
     * @brief User action to dispatch for the current interaction.
     */
    enum class Action {
        /**
         * @brief Copy action for the color picker window.
         */
        COPY,

        /**
         * @brief Reset action for the color picker window.
         */
        RESET
    };

    /**
     * @brief Initialize the picker icon.
     * @param action Action to perform.
     * @param ink Foreground color for drawing.
     */
    PickerIcon(Action action, SkColor ink) : action_(action), ink_(ink) {
    }

private:

    /**
     * @brief Paint the visible content in local coordinates using the current interaction state.
     * @param canvas Canvas borrowed for the drawing operation.
     * @param bounds Rectangle delimiting the operation.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
        SkPaint pen;
        pen.setColor(ink_);
        pen.setAntiAlias(true);
        pen.setStyle(SkPaint::kStroke_Style);
        pen.setStrokeWidth(1.4f);
        pen.setStrokeJoin(SkPaint::kRound_Join);
        pen.setStrokeCap(SkPaint::kRound_Cap);
        canvas.scale(bounds.width() / 16.f, bounds.height() / 16.f);
        if (action_ == Action::COPY) {
            canvas.drawRoundRect(SkRect::MakeXYWH(5.5f, 5.5f, 9, 9), 2, 2, pen);
            canvas.drawLine(10.5f, 3, 10.5f, 3.5f, pen);
            canvas.drawArc(SkRect::MakeXYWH(7.5f, 1.5f, 3, 3), -90, 90, false, pen);
            canvas.drawLine(9, 1.5f, 3.5f, 1.5f, pen);
            canvas.drawArc(SkRect::MakeXYWH(1.5f, 1.5f, 4, 4), 180, 90, false, pen);
            canvas.drawLine(1.5f, 3.5f, 1.5f, 9, pen);
            canvas.drawArc(SkRect::MakeXYWH(1.5f, 7.5f, 3, 3), 90, 90, false, pen);
            canvas.drawLine(3, 10.5f, 3.5f, 10.5f, pen);
        } else {
            canvas.drawArc(SkRect::MakeXYWH(2.5f, 2.5f, 11, 11), -155, 295, false, pen);
            canvas.drawLine(2.6f, 2, 2.6f, 6, pen);
            canvas.drawLine(2.6f, 6, 6.6f, 6, pen);
        }
    }

    /**
     * @brief Action associated with user activation.
     */
    Action action_;

    /**
     * @brief Foreground color used for text and vector marks.
     */
    SkColor ink_;
};

/**
 * @brief A single source of truth for sRGB bytes. Keep continuous HSV positions between edits.
 */
struct PickerState {
    /**
     * @brief Origin of the change used to prevent feedback loops.
     */
    enum class Source {
        /**
         * @brief Surface source for the color picker window.
         */
        SURFACE,

        /**
         * @brief Hex source for the color picker window.
         */
        HEX,

        /**
         * @brief Rgba source for the color picker window.
         */
        RGBA
    };

    /**
     * @brief Feedback shown after copying the current value.
     */
    enum class CopyStatus {
        /**
         * @brief No operation is pending.
         */
        IDLE,

        /**
         * @brief Copied copy status for the color picker window.
         */
        COPIED,

        /**
         * @brief Failed copy status for the color picker window.
         */
        FAILED
    };

    /**
     * @brief Initial color restored by reset.
     */
    SkColor original_ = SK_ColorBLACK;

    /**
     * @brief Color used when painting the current content.
     */
    SkColor color_ = SK_ColorBLACK;

    /**
     * @brief Hue, saturation and value of the current selection.
     */
    std::array<float, 3> hsv_{};

    /**
     * @brief Initial color in HSV coordinates for reset and comparison.
     */
    std::array<float, 3> original_hsv_{};

    /**
     * @brief Hue angle in degrees for the current color.
     */
    int hue_degrees_ = -1;

    /**
     * @brief Opacity displayed as a percentage from zero to one hundred.
     */
    int opacity_percent_ = -1;

    /**
     * @brief Invalid input state used for field validation feedback.
     */
    unsigned invalid_ = 0;

    /**
     * @brief Input field currently receiving keyboard events.
     */
    std::size_t focused_ = kFieldCount;

    /**
     * @brief Whether the current choice differs from the initial color.
     */
    bool can_reset_ = false;

    /**
     * @brief Feedback for the latest copy operation.
     */
    CopyStatus copy_status_ = CopyStatus::IDLE;

    /**
     * @brief Task runner used to schedule picker updates.
     */
    Common::SequencedTaskRunner runner_;

    /**
     * @brief Temporary success or error indication.
     */
    Common::TaskTicket feedback_;

    /**
     * @brief Shared theme retained while the color picker window needs it.
     */
    std::shared_ptr<ThemeSession> theme_;

    /**
     * @brief Temporary feedback shown before committing a change.
     */
    ColorPickerWindow::Preview preview_;

    /**
     * @brief Editable channel values synchronized with the color surface.
     */
    std::array<std::weak_ptr<TextField>, kFieldCount> fields_;

    /**
     * @brief Interactive color selection surfaces.
     */
    std::array<std::weak_ptr<ColorPickerSurface>, 4> surfaces_;

    /**
     * @brief Available color swatches.
     */
    std::array<std::weak_ptr<Button>, kPresets.size()> presets_;

    /**
     * @brief Label showing the current hue.
     */
    std::weak_ptr<Label> hue_;

    /**
     * @brief Label showing the alpha channel.
     */
    std::weak_ptr<Label> opacity_;

    /**
     * @brief Heading associated with the active color representation.
     */
    std::weak_ptr<Label> heading_;

    /**
     * @brief Short help or validation message for the color input.
     */
    std::weak_ptr<Label> hint_;

    /**
     * @brief Button that copies the current color to the clipboard.
     */
    std::weak_ptr<Button> copy_;

    /**
     * @brief Button that restores the initial color.
     */
    std::weak_ptr<Button> reset_;

    /**
     * @brief Button that confirms the selected color.
     */
    std::weak_ptr<Button> apply_;

    /**
     * @brief Release the resources retained by the picker state instance.
     */
    ~PickerState() {
        feedback_.Cancel();
    }

    /**
     * @brief Keep a single focus ring around the label and editor, even in error states.
     * @param index Zero-based position in the collection.
     */
    void StyleField(std::size_t index) const {
        const auto field = fields_[index].lock();
        if (!field || !field->GetParent()) {
            return;
        }
        const bool error   = invalid_ & (1u << index);
        const bool focused = index == focused_;
        const auto color   = theme_->GetTheme().Resolve(
            error     ? "@color/error"
            : focused ? "@color/focus"
                      : "@color/field-line");
        if (color) {
            field->GetParent()->SetAttribute("border-width", error || focused ? "1" : "hairline");
            field->GetParent()->SetAttribute("border-color", *color);
        }
    }

    /**
     * @brief Update feedback for the current picker state.
     */
    void RefreshStatus() const {
        if (auto heading = heading_.lock()) {
            heading->SetVisible(!invalid_ && copy_status_ != CopyStatus::FAILED);
            heading->SetText(
                copy_status_ == CopyStatus::COPIED ? Caption("ui.color_picker.copied", "Copied")
                                                   : Caption("ui.color_picker.presets", "Presets"));
        }
        if (auto hint = hint_.lock()) {
            hint->SetVisible(invalid_ || copy_status_ == CopyStatus::FAILED);
            if (invalid_ & (1u << kHex)) {
                hint->SetText(Caption("ui.color_picker.hex_error", "Use 6 RGB or 8 RGBA digits"));
            } else if (invalid_) {
                hint->SetText(
                    Caption("ui.color_picker.byte_error", "Enter a number from 0 to 255"));
            } else if (copy_status_ == CopyStatus::FAILED) {
                hint->SetText(Caption("ui.color_picker.copy_error", "Could not copy color"));
            }
        }
    }

    /**
     * @brief Refresh reset feedback against the original color.
     */
    void UpdateReset() {
        const bool enabled = invalid_ || color_ != original_ || hsv_ != original_hsv_;
        if (can_reset_ == enabled) {
            return;
        }
        can_reset_ = enabled;
        if (auto reset = reset_.lock()) {
            reset->SetEnabled(enabled);
        }
    }

    /**
     * @brief Apply the current picker appearance to the confirmation button.
     */
    void StyleApply() const {
        if (auto apply = apply_.lock()) {
            apply->SetEnabled(!invalid_);
            apply->SetAttribute(
                "icon-color",
                invalid_ ? theme_->GetTheme().Resolve("@color/disabled-ink").value_or("original")
                         : "original");
        }
    }

    /**
     * @brief Update the errors.
     * @param mask Mask for errors.
     */
    void SetErrors(unsigned mask) {
        if (invalid_ == mask) {
            return;
        }
        const auto changed = std::exchange(invalid_, mask) ^ mask;
        for (std::size_t i = 0; i < kFieldCount; ++i) {
            if (changed & (1u << i)) {
                StyleField(i);
            }
        }
        StyleApply();
        if (auto copy = copy_.lock()) {
            copy->SetEnabled(!mask);
        }
        RefreshStatus();
        UpdateReset();
    }

    /**
     * @brief Remove transient validation feedback.
     */
    void ClearFeedback() {
        if (copy_status_ != CopyStatus::IDLE) {
            feedback_.Cancel();
            copy_status_ = CopyStatus::IDLE;
            RefreshStatus();
        }
    }

    /**
     * @brief Respond only after a successful clipboard write. Detached hosts may reject writes.
     */
    void Copy() {
        if (invalid_) {
            return;
        }
        const auto field  = fields_[kHex].lock();
        const auto host   = field ? field->GetElementHost() : nullptr;
        const auto window = host ? host->GetWindow() : nullptr;
        const auto text   = FormatEntry(color_);
        const bool ok =
            window && window->SetClipboardText(std::u16string(text.begin(), text.end()));
        feedback_.Cancel();
        copy_status_ = ok ? CopyStatus::COPIED : CopyStatus::FAILED;
        RefreshStatus();
    }

    /**
     * @brief Synchronize the picker inputs with the current color.
     */
    void UpdateValues() {
        const auto show =
            [](const std::weak_ptr<Label>& slot, const char* key, int value, const char* suffix) {
                if (auto label = slot.lock()) {
                    const auto text = LocalizationManager::GetInstance().Format(
                        key,
                        {
                            {"value", static_cast<std::int64_t>(value)}
                    });
                    label->SetText(text ? *text : std::to_string(value) + suffix);
                }
            };
        const int degrees = static_cast<int>(std::lround(hsv_[0]));
        if (degrees != hue_degrees_) {
            hue_degrees_ = degrees;
            show(hue_, "ui.color_picker.hue_value", degrees, "°");
        }
        const int percent = (SkColorGetA(color_) * 100 + 127) / 255;
        if (percent != opacity_percent_) {
            opacity_percent_ = percent;
            show(opacity_, "ui.color_picker.opacity_value", percent, "%");
        }
    }

    /**
     * @brief Convert the current picker channels to byte values.
     * @param color Color to apply.
     * @return Four channels expressed as byte values.
     */
    static std::array<unsigned, 4> Bytes(SkColor color) noexcept {
        return {SkColorGetR(color), SkColorGetG(color), SkColorGetB(color), SkColorGetA(color)};
    }

    /**
     * @brief Never rewrite the field being typed into, or feed 8-bit rounding back into a drag.
     * @param color Color to apply.
     * @param source Source of the operation.
     */
    void Update(SkColor color, Source source = Source::SURFACE) {
        const auto previous = std::exchange(color_, color);
        const bool first    = hue_degrees_ == -1;
        ClearFeedback();
        if (source != Source::HEX) {
            if (auto field = fields_[kHex].lock()) {
                static_cast<void>(field->SetText(FormatEntry(color)));
            }
        }
        if (source != Source::RGBA) {
            const auto values = Bytes(color);
            const auto old    = Bytes(previous);
            for (std::size_t i = 0; i < values.size(); ++i) {
                if (first || invalid_ || values[i] != old[i]) {
                    if (auto field = fields_[i].lock()) {
                        static_cast<void>(field->SetText(std::to_string(values[i])));
                    }
                }
            }
        }
        SetErrors(0);
        UpdateValues();
        UpdateReset();
        for (const auto& weak : surfaces_) {
            if (auto surface = weak.lock()) {
                surface->SetChannels(hsv_, color);
            }
        }
        if (first || previous != color) {
            for (std::size_t i = 0; i < kPresets.size(); ++i) {
                if (kPresets[i] == previous || kPresets[i] == color) {
                    if (auto button = presets_[i].lock()) {
                        button->SetAttribute("icon", kPresets[i] == color ? "check" : "none");
                    }
                }
            }
            if (!first && preview_) {
                preview_(color);
            }
        }
    }

    /**
     * @brief Update the rgb.
     * @param color Color to apply.
     * @param source Source of the operation.
     */
    void SetRgb(SkColor color, Source source = Source::SURFACE) {
        /*
         * Alpha-only edits must not move the plane marker or jump from 360° to 0°.
         */
        if (SkColorSetA(color_, 255) != SkColorSetA(color, 255)) {
            std::array<float, 3> next;
            SkColorToHSV(color, next.data());
            if (next[2] == 0) {
                next[1] = hsv_[1];
            }
            if (next[1] == 0 || next[2] == 0) {
                next[0] = hsv_[0];
            }
            hsv_ = next;
        }
        Update(color, source);
    }

    /**
     * @brief Recompute the picker state from hue, saturation and value.
     */
    void UpdateHsv() {
        auto hsv = hsv_;
        if (hsv[0] == 360.f) {
            hsv[0] = 0;
        }
        Update(SkHSVToColor(SkColorGetA(color_), hsv.data()));
    }

    /**
     * @brief Validate all four drafts together. A second field cannot silently commit a bad first
     * one.
     */
    void EditChannels() {
        ClearFeedback();
        unsigned                mask = 0;
        std::array<unsigned, 4> rgba{};
        for (std::size_t i = 0; i < rgba.size(); ++i) {
            const auto field = fields_[i].lock();
            if (!field) {
                return;
            }
            const auto text        = field->GetText();
            const auto end         = text.data() + text.size();
            const auto [stop, err] = std::from_chars(text.data(), end, rgba[i]);
            if (err != std::errc{} || stop != end || rgba[i] > 255 || text.size() > 3) {
                mask |= 1u << i;
            }
        }
        if (mask) {
            SetErrors(mask | (invalid_ & (1u << kHex)));
        } else {
            SetRgb(SkColorSetARGB(rgba[3], rgba[0], rgba[1], rgba[2]), Source::RGBA);
        }
    }

    /**
     * @brief Update the appearance.
     * @param appearance Active system or application appearance.
     * @param updateTheme Update theme for appearance.
     */
    void SetAppearance(WindowAppearance appearance, bool updateTheme) {
        if (updateTheme) {
            Theme next = theme_->GetTheme();
            Detail::SetDialogColors(next, appearance);
            static_cast<void>(theme_->SetTheme(std::move(next)));
        }
        StyleApply();
        for (std::size_t i = 0; i < kFieldCount; ++i) {
            StyleField(i);
        }
        for (const auto& weak : surfaces_) {
            if (auto surface = weak.lock()) {
                surface->SetAppearance(appearance);
            }
        }
        for (const auto& weak : presets_) {
            if (auto button = weak.lock()) {
                button->SetPhysicalBorder(1, appearance.dark_ ? 0x48FFFFFF : 0x290B1427);
            }
        }
        const auto ink = [&](std::string_view token) {
            const auto fill = theme_->GetTheme().Resolve(token);
            return Detail::ParseColor(fill.value_or("")).value_or(SK_ColorBLACK);
        };
        if (auto copy = copy_.lock()) {
            copy->SetIconView(
                std::make_unique<PickerIcon>(PickerIcon::Action::COPY, ink("@color/glyph")));
        }
        if (auto reset = reset_.lock()) {
            reset->SetIconView(
                std::make_unique<PickerIcon>(PickerIcon::Action::RESET, ink("@color/mark")));
        }
    }
};

}

/**
 * @brief Return the tool window's content size.
 * @return Width and height in logical pixels.
 */
SkISize ColorPickerWindow::GetContentSize() noexcept {
    return SkISize::Make(263, 396);
}

/**
 * @brief Format a Skia color for framework attributes.
 * @param color Selected ARGB color.
 * @return Hexadecimal RGB or alpha-first ARGB.
 */
std::string ColorPickerWindow::FormatHex(SkColor color) {
    constexpr std::string_view kHexDigits = "0123456789ABCDEF";
    std::string                hex(SkColorGetA(color) == 255 ? 7 : 9, '#');
    for (auto index = hex.size() - 1; index > 0; --index) {
        hex[index] = kHexDigits[color & 0xF];
        color >>= 4;
    }
    return hex;
}

namespace {

/**
 * @brief Build the same controls for an embedded chooser and an owner-modal window.
 * @param initial Initial.
 * @param completed Completion handler for the request.
 * @param preview Preview handler for intermediate changes.
 * @param appearance Active system or application appearance.
 * @return Picker controls and their shared interaction state.
 */
std::pair<std::shared_ptr<ElementGroup>, std::shared_ptr<PickerState>> BuildPicker(
    SkColor                       initial,
    ColorPickerWindow::Completion completed,
    ColorPickerWindow::Preview    preview,
    WindowAppearance              appearance) {
    std::string error;
    auto        state = std::make_shared<PickerState>();
    state->theme_     = MakeTheme(appearance);
    auto root         = std::dynamic_pointer_cast<ElementGroup>(
        BuildLayoutXml(kLayout, {.theme_session_ = state->theme_}, error));
    if (!root) {
        return {};
    }
    root->FindViewById("picker-titlebar")->SetVisible(false);
    root->FindViewById("plane")->SetAttribute("margin-top", std::to_string(kBodyInset));

    const auto button = [&](std::string_view id) {
        return std::dynamic_pointer_cast<Button>(root->FindViewById(id));
    };
    const auto label = [&](std::string_view id) {
        return std::dynamic_pointer_cast<Label>(root->FindViewById(id));
    };
    const auto apply   = button("apply");
    const auto cancel  = button("cancel");
    const auto reset   = button("reset");
    const auto copy    = button("copy");
    const auto presets = std::dynamic_pointer_cast<ElementGroup>(root->FindViewById("presets"));
    if (!apply || !cancel || !reset || !copy || !presets) {
        return {};
    }
    state->apply_    = apply;
    state->reset_    = reset;
    state->copy_     = copy;
    state->heading_  = label("presets-label");
    state->hint_     = label("hex-hint");
    state->hue_      = label("hue-value");
    state->opacity_  = label("opacity-value");
    state->original_ = initial;
    SkColorToHSV(initial, state->original_hsv_.data());
    state->hsv_     = state->original_hsv_;
    state->preview_ = std::move(preview);

    label("hex-label")->SetText(Caption("ui.color_picker.hex_short", "HEX"));
    apply->SetText(Caption("ui.color_picker.apply", "Apply"));
    cancel->SetText(Caption("ui.color_picker.cancel", "Cancel"));
    reset->SetText(Caption("ui.color_picker.reset", "Reset"));
    reset->SetEnabled(false);
    reset->SetOnClick([state] {
        state->hsv_ = state->original_hsv_;
        state->Update(state->original_);
    });
    copy->SetAttribute("accessibility-label", Caption("ui.color_picker.copy", "Copy hex color"));
    copy->SetOnClick([state] {
        state->Copy();
        state->feedback_ = state->runner_.TryPostCancelableAt(
            Common::SequencedTaskRunner::Task([weak = std::weak_ptr(state)] {
                if (auto live = weak.lock()) {
                    live->ClearFeedback();
                }
            }),
            Window::Clock::now() + std::chrono::milliseconds(1500));
    });

    const std::array names{
        Caption("ui.color_picker.red", "Red"),
        Caption("ui.color_picker.green", "Green"),
        Caption("ui.color_picker.blue", "Blue"),
        Caption("ui.color_picker.alpha", "Alpha"),
        Caption("ui.color_picker.hex", "Hexadecimal color")};
    for (std::size_t i = 0; i < kFieldCount; ++i) {
        const auto id    = i == kHex ? std::string_view("hex") : kChannels[i];
        auto       field = std::dynamic_pointer_cast<TextField>(root->FindViewById(id));
        if (!field) {
            return {};
        }
        state->fields_[i] = field;
        field->SetAttribute("accessibility-label", names[i]);

        /*
         * A first click on a small channel or its prefix selects the complete byte.
         * Further clicks inside the editor place the caret as usual.
         */
        field->GetParent()->AddEventListener(
            "pointer-down", EventPhase::CAPTURE, [state, i](ViewEvent& event) {
                if (dynamic_cast<Button*>(&event.GetTarget())) {
                    return;
                }
                const auto input = state->fields_[i].lock();
                if (!input || input->HasMarkedText()) {
                    return;
                }
                if (&event.GetTarget() == input.get() && (state->focused_ == i || i == kHex)) {
                    return;
                }
                if (input->RequestFocus()) {
                    input->SetSelection(0, std::numeric_limits<std::size_t>::max());
                    event.PreventDefault();
                }
            });
        for (bool focused : {false, true}) {
            field->AddEventListener(
                focused ? "focus" : "blur", EventPhase::TARGET, [state, i, focused](ViewEvent&) {
                    if (focused || state->focused_ == i) {
                        state->focused_ = focused ? i : kFieldCount;
                    }
                    if (focused && i < kHex) {
                        if (auto input = state->fields_[i].lock()) {
                            input->SetSelection(0, std::numeric_limits<std::size_t>::max());
                        }
                    }
                    state->StyleField(i);
                });
        }
        if (i == kHex) {
            field->SetOnTextChanged([state](TextField& entry) {
                if (const auto color = ParseEntry(entry.GetText(), SkColorGetA(state->color_))) {
                    state->SetRgb(*color, PickerState::Source::HEX);
                } else {
                    state->ClearFeedback();
                    state->SetErrors(state->invalid_ | (1u << kHex));
                }
            });
        } else {
            field->SetOnTextChanged([state](TextField&) { state->EditChannels(); });
        }
    }

    const auto attach = [&](std::size_t                       index,
                            std::string_view                  id,
                            Kind                              kind,
                            ColorPickerSurface::ChangeHandler change = {}) {
        const auto slot    = std::dynamic_pointer_cast<ElementGroup>(root->FindViewById(id));
        auto       surface = std::make_shared<ColorPickerSurface>(kind, std::move(change));
        surface->SetSize("100%", "100%");
        if (kind == Kind::PREVIEW) {
            surface->SetOriginalColor(initial);
        } else if (kind == Kind::HUE) {
            surface->SetAttribute("accessibility-label", Caption("ui.color_picker.hue", "Hue"));
        } else if (kind == Kind::OPACITY) {
            surface->SetAttribute(
                "accessibility-label", Caption("ui.color_picker.opacity", "Opacity"));
        }
        state->surfaces_[index] = surface;
        return slot && slot->AddChild(surface);
    };
    if (!attach(
            0,
            "plane",
            Kind::PLANE,
            [state](float saturation, float value) {
                state->hsv_[1] = saturation;
                state->hsv_[2] = value;
                state->UpdateHsv();
            }) ||
        !attach(
            1,
            "hue",
            Kind::HUE,
            [state](float hue, float) {
                state->hsv_[0] = hue * 360;
                state->UpdateHsv();
            }) ||
        !attach(
            2,
            "opacity",
            Kind::OPACITY,
            [state](float alpha, float) {
                state->Update(SkColorSetA(state->color_, std::lround(alpha * 255)));
            }) ||
        !attach(3, "preview", Kind::PREVIEW)) {
        return {};
    }

    for (std::size_t i = 0; i < kPresets.size(); ++i) {
        const auto color  = kPresets[i];
        const auto hex    = ColorPickerWindow::FormatHex(color);
        const auto ink    = ContrastingInk(color);
        auto       swatch = std::make_shared<Button>();
        swatch->SetSize(SkSize::Make(20, 20));
        swatch->SetAttribute("min-height", "20");
        swatch->SetAttribute("padding-horizontal", "0");
        swatch->SetAttribute("padding-vertical", "0");
        swatch->SetAttribute("button-color", hex);
        swatch->SetCornerRadius(10);
        swatch->SetAttribute("icon-size", "14");
        swatch->SetTextColor(ink);
        swatch->SetAttribute("focus-ring-color", ColorPickerWindow::FormatHex(ink));
        swatch->SetAttribute("focus-ring-width", "1");
        swatch->SetAttribute("hover-border-color", ColorPickerWindow::FormatHex(ink));
        swatch->SetAttribute("accessibility-label", hex);
        swatch->SetOnClick([state, color] { state->SetRgb(color); });
        state->presets_[i] = swatch;
        if (!presets->AddChild(swatch)) {
            return {};
        }
    }

    state->RefreshStatus();
    state->SetAppearance(appearance, false);
    state->Update(initial);

    const auto finish = [completed = std::move(completed)](std::optional<SkColor> color) {
        if (completed) {
            completed(color);
        }
    };
    apply->SetOnClick([state, finish] {
        if (!state->invalid_) {
            finish(state->color_);
        }
    });
    cancel->SetOnClick([finish] { finish(std::nullopt); });
    const auto handleKeys = [state, finish](ViewEvent& event) {
        const auto* command = std::get_if<TextCommand>(&event.GetValue());
        if (!command) {
            return;
        }
        auto* field = dynamic_cast<TextField*>(&event.GetTarget());
        if (field && field->HasMarkedText()) {
            return;
        }
        if (*command == TextCommand::ESCAPE) {
            event.PreventDefault();
            finish(std::nullopt);
        } else if (*command == TextCommand::ENTER && !dynamic_cast<Button*>(&event.GetTarget())) {
            event.PreventDefault();
            if (!state->invalid_) {
                finish(state->color_);
            }
        } else if (field && (*command == TextCommand::UP || *command == TextCommand::DOWN)) {
            for (std::size_t i = 0; i < kChannels.size(); ++i) {
                if (state->fields_[i].lock().get() != field) {
                    continue;
                }
                event.PreventDefault();
                if (state->invalid_) {
                    return;
                }
                const int  current = PickerState::Bytes(state->color_)[i];
                const auto next =
                    std::clamp(current + (*command == TextCommand::UP ? 1 : -1), 0, 255);
                const auto text = std::to_string(next);
                static_cast<void>(field->SetText(text));
                field->SetSelection(0, text.size());
                state->EditChannels();
                break;
            }
        }
    };
    root->AddEventListener("key-command", EventPhase::CAPTURE, handleKeys);
    root->AddEventListener("key-command", EventPhase::TARGET, handleKeys);
    return {root, state};
}

}

/**
 * @brief Embed a fresh picker with an application callback.
 * @param completed Completion handler for the request.
 * @param preview Preview handler for intermediate changes.
 * @param appearance Active system or application appearance.
 * @return Shared element group, or null if unavailable.
 */
std::shared_ptr<ElementGroup> ColorPickerWindow::CreateContent(
    Completion       completed,
    Preview          preview,
    WindowAppearance appearance) {
    return CreateContent(default_color_, std::move(completed), std::move(preview), appearance);
}

/**
 * @brief Open with the default color and an optional live preview.
 * @param app Application responsible for dispatching window events.
 * @param options Configuration for this request.
 * @param completed Completion handler for the request.
 * @param preview Preview handler for intermediate changes.
 * @return Shared window, or null if unavailable.
 */
std::shared_ptr<Window> ColorPickerWindow::Open(
    Application&  app,
    WindowOptions options,
    Completion    completed,
    Preview       preview) {
    return Open(app, std::move(options), default_color_, std::move(completed), std::move(preview));
}

/**
 * @brief Build and style an embeddable picker.
 * @param initial Initial ARGB value.
 * @param completed Apply or cancel receiver.
 * @param preview Live preview receiver.
 * @param appearance Appearance of the embedding surface.
 * @return Detached content, or null on construction failure.
 */
std::shared_ptr<ElementGroup> ColorPickerWindow::CreateContent(
    SkColor          initial,
    Completion       completed,
    Preview          preview,
    WindowAppearance appearance) {
    return BuildPicker(initial, std::move(completed), std::move(preview), appearance).first;
}

/**
 * @brief Open a native modal tool window with deferred completion.
 * @param app Application that owns the window.
 * @param options Requested native appearance, owner and renderer.
 * @param initial Initial color including alpha.
 * @param completed Receiver invoked after closing.
 * @param preview Optional receiver for live changes.
 * @return The open native window or null on failure.
 */
std::shared_ptr<Window> ColorPickerWindow::Open(
    Application&  app,
    WindowOptions options,
    SkColor       initial,
    Completion    completed,
    Preview       preview) {
    if (!options.owner_ || options.owner_->IsClosed()) {
        return {};
    }
    auto initialAppearance = options.owner_->GetAppearance();
    if (options.frame_dark_ && !initialAppearance.increased_contrast_) {
        initialAppearance.dark_ = *options.frame_dark_;
    }
    const auto result           = std::make_shared<std::optional<SkColor>>();
    const auto dialog           = std::make_shared<std::weak_ptr<Window>>();
    const auto [content, state] = BuildPicker(
        initial,
        [dialog, result](std::optional<SkColor> color) {
            if (const auto window = dialog->lock(); window && !window->IsClosed()) {
                *result = color;
                window->Close();
            }
        },
        std::move(preview),
        initialAppearance);
    if (!content) {
        return {};
    }
    state->runner_ = app.GetTaskRunner();

    /*
     * Keep the AppKit window mask for system corners and shadow. All platforms draw
     * the same draggable heading, including before the first appearance notification.
     */
    const bool mac    = app.GetBackend() == BackendKind::APPKIT;
    const bool titled = mac && !options.borderless_ && !options.layered_;
    const bool nativeButtons =
        titled && options.custom_title_bar_ && !options.hide_titlebar_buttons_ && options.closable_;
    options.custom_title_bar_             = nativeButtons;
    options.extend_content_into_titlebar_ = titled;
    options.hide_titlebar_buttons_        = !nativeButtons;
    options.borderless_                   = !titled;
    options.tool_window_                  = false;  // Dialog supplies the modal tool role.
    if (nativeButtons && options.titlebar_button_center_ <= 0) {
        options.titlebar_button_center_ = kTitleHeight * .5f;
    }
    const auto size    = GetContentSize();
    options.width_     = size.width();
    options.height_    = size.height() + kTitleHeight - kBodyInset;
    options.resizable_ = false;
    if (options.title_.empty() || options.title_ == WindowOptions{}.title_) {
        options.title_ = Caption("ui.color_picker.title", "Choose color");
    }
    const auto title = std::static_pointer_cast<Label>(content->FindViewById("picker-title"));
    title->SetText(options.title_);
    title->SetTextEllipsis(true);
    const auto bar = content->FindViewById("picker-titlebar");
    bar->SetAttribute("height", std::to_string(kTitleHeight));
    bar->SetVisible(true);
    content->FindViewById("plane")->SetAttribute("margin-top", "0");
    auto window = Dialog::Open(app, options, content, [result, completed = std::move(completed)] {
        if (completed) {
            completed(*result);
        }
    });
    if (window) {
        *dialog = window;
        window->SetAppearanceCallback([heading = std::weak_ptr(bar),
                                       picker  = std::weak_ptr(state),
                                       dialog,
                                       nativeButtons,
                                       dark = options.frame_dark_](WindowAppearance appearance) {
            const auto model = picker.lock();
            const auto host  = dialog->lock();
            if (!model || !host) {
                return;
            }
            if (dark && !appearance.increased_contrast_) {
                appearance.dark_ = *dark;
            }
            if (nativeButtons) {
                const auto controls = host->GetTitleBarButtonsBounds();
                const int  inset = controls.isEmpty() ? 14 : int(std::ceil(controls.right())) + 8;
                if (auto strip = heading.lock()) {
                    strip->SetAttribute("padding-horizontal", std::to_string(inset));
                }
            }
            model->SetAppearance(appearance, true);
        });
        content->Layout(SkSize::Make(options.width_, options.height_));
        if (const auto entry = state->fields_[kHex].lock()) {
            if (entry->RequestFocus()) {
                entry->SetSelection(0, entry->GetText().size());
            }
        }
    }
    return window;
}

}
