/**
 * @file color-picker-window.cc
 * @brief Connects color channels, text input, presets and native window completion.
 */

#include "color-picker-window.h"

#include "color-picker-surface.h"

#include "builder/layout-builder.h"
#include "platform/text-input-event.h"
#include "platform/window.h"
#include "view/base/element-group.h"
#include "view/container/dialog.h"
#include "view/controller/basic/button.h"
#include "view/controller/basic/text-field.h"

#include <array>
#include <charconv>
#include <cmath>
#include <utility>

namespace XOS::UI {
namespace {

using Detail::ColorPickerSurface;

/**
 * @brief Picker layout in logical coordinates.
 */
constexpr auto kLayout = R"xml(
<Flex width="100%" height="100%" padding="14" gap="9">
  <Flex id="plane" height="152" margin-horizontal="-8" />
  <Flex id="channels" gap="1">
    <Flex height="24" flex-direction="row" align-items="center" gap="4">
      <Label id="hue-label" width="72" wrap="true" font-size="12" />
      <Flex id="hue" height="24" flex-grow="1" />
      <Label id="hue-value" width="40" font-size="12" />
    </Flex>
    <Flex id="opacity-row" height="24" flex-direction="row" align-items="center" gap="4">
      <Label id="opacity-label" width="72" wrap="true" font-size="12" />
      <Flex id="opacity" height="24" flex-grow="1" />
      <Label id="opacity-value" width="40" font-size="12" />
    </Flex>
  </Flex>
  <Flex gap="4">
    <Flex id="value-group" height="34" flex-direction="row" align-items="center"
      padding-horizontal="5" gap="7" corner-radius="8">
      <Flex id="preview" width="44" height="22" />
      <Label id="hex-label" max-width="62" font-size="11" font-weight="600" />
      <TextField id="hex" height="26" flex-grow="1" min-width="136" max-length="9" direction="ltr"
        font-size="13" corner-radius="5" background="transparent"
        outline-color="transparent" outline-width="1" />
    </Flex>
    <Label id="hex-hint" height="24" wrap="true" font-size="11" />
  </Flex>
  <Flex id="presets" height="26" flex-direction="row" align-items="center" gap="6">
    <Label id="presets-label" width="66" wrap="true" font-size="12" />
  </Flex>
  <Flex gap="9">
    <Flex id="separator" height="1" />
    <Flex height="32" flex-direction="row" align-items="center" justify-content="end" gap="8">
      <Button id="cancel" min-width="74" height="32" corner-radius="8" font-size="13" />
      <Button id="apply" min-width="80" height="32" corner-radius="8" font-size="13"
        font-weight="600" />
    </Flex>
  </Flex>
</Flex>)xml";

/**
 * @brief Preset colors in display order.
 */
constexpr std::array<SkColor, 10> kPresets{
    0xFF18303D,
    0xFFFFFFFF,
    0xFFBC434B,
    0xFFF17447,
    0xFFF5D274,
    0xFF409567,
    0xFF37A9A9,
    0xFF326F96,
    0xFF555DC3,
    0xFFA05C9F,
};

/**
 * @brief Resolve a picker caption from the active language catalog.
 * @param id Localization key.
 * @param fallback Display text for apps without this key.
 * @return Localized label with a built-in fallback.
 */
std::string Caption(std::string_view id, std::string_view fallback) {
    return LocalizationManager::GetInstance().Format(id).value_or(std::string(fallback));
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
 * @brief Apply a small contrasting tint to a pressed primary button.
 * @param color Base accent.
 * @param ink Button text color, used to preserve contrast.
 * @return Pressed fill.
 */
SkColor PressedAccent(SkColor color, SkColor ink) noexcept {
    const int  target  = ink == SK_ColorWHITE ? 0 : 255;
    const auto channel = [target](int value) { return (7 * value + target + 4) / 8; };
    return SkColorSetRGB(
        channel(SkColorGetR(color)), channel(SkColorGetG(color)), channel(SkColorGetB(color)));
}

/**
 * @brief Maintains unclamped picker positions and synchronized views without owning the tree.
 */
struct PickerState {
    /**
     * @brief Publish a selected color and synchronize its dependent controls.
     * @param color New color including alpha.
     * @param rewriteEntry True when the change originates outside the text field.
     */
    void Update(SkColor color, bool rewriteEntry) {
        const auto previous = color_;
        const bool changed  = previous != color;
        color_              = color;
        if (rewriteEntry) {
            if (const auto entry = entry_.lock()) {
                const auto desired = FormatEntry(color_);
                if (entry->GetText() != desired) {
                    static_cast<void>(entry->SetText(desired));
                }
            }
        }
        SetValid(true);
        const int degrees = static_cast<int>(std::lround(hsv_[0]));
        if (degrees != hue_degrees_) {
            hue_degrees_ = degrees;
            if (const auto hue = hue_.lock()) {
                const auto label = LocalizationManager::GetInstance().Format(
                    "ui.color_picker.hue_value",
                    {
                        {"value", static_cast<std::int64_t>(degrees)}
                });
                hue->SetText(label.value_or(std::to_string(degrees) + "°"));
            }
        }
        const int percent = (SkColorGetA(color_) * 100 + 127) / 255;
        if (percent != opacity_percent_) {
            opacity_percent_ = percent;
            if (const auto opacity = opacity_.lock()) {
                const auto label = LocalizationManager::GetInstance().Format(
                    "ui.color_picker.opacity_value",
                    {
                        {"value", static_cast<std::int64_t>(percent)}
                });
                opacity->SetText(label.value_or(std::to_string(percent) + "%"));
            }
        }
        for (const auto& weak : surfaces_) {
            if (const auto surface = weak.lock()) {
                surface->SetChannels(hsv_, color_);
            }
        }
        if (changed) {
            for (std::size_t index = 0; index < kPresets.size(); ++index) {
                const auto preset = kPresets[index];
                if (preset == previous || preset == color) {
                    if (const auto swatch = presets_[index].lock()) {
                        swatch->SetText(preset == color ? "✓" : "");
                    }
                }
            }
            if (preview_) {
                preview_(color_);
            }
        }
    }

    /**
     * @brief Resolve RGB edits while retaining the last hue for achromatic colors.
     * @param color New color from text or a preset.
     * @param rewriteEntry True when the edit comes from a preset.
     */
    void SetRgb(SkColor color, bool rewriteEntry) {
        std::array<float, 3> next;
        SkColorToHSV(color, next.data());
        if (next[2] == 0) {
            next[1] = hsv_[1];
        }
        if (next[1] == 0 || next[2] == 0) {
            next[0] = hsv_[0];
        }
        hsv_ = next;
        Update(color, rewriteEntry);
    }

    /**
     * @brief Change the apply state and inline validation message.
     * @param valid True if the entry can be committed.
     */
    void SetValid(bool valid) {
        if (valid_ == valid) {
            return;
        }
        valid_ = valid;
        RefreshEntryTone();
        if (const auto apply = apply_.lock()) {
            apply->SetEnabled(valid);
            apply->SetTextColor(
                valid               ? ContrastingInk(appearance_.accent_)
                : appearance_.dark_ ? 0xFFC1C2C9
                                    : 0xFF515562);
        }
    }

    /**
     * @brief Resolve the normal or error treatment without rebuilding the text editor.
     */
    void RefreshEntryTone() const {
        const bool dark      = appearance_.dark_;
        const auto secondary = dark ? 0xFFC1C2C9 : 0xFF515562;
        const auto error     = dark ? 0xFFFFA2A6 : 0xFFAF2539;
        if (const auto hint = hint_.lock()) {
            hint->SetText(valid_ ? entry_hint_ : entry_error_);
            hint->SetTextColor(valid_ ? secondary : error);
        }
        if (const auto entry = entry_.lock()) {
            entry->SetAttribute(
                "accent-color", ColorPickerWindow::FormatHex(valid_ ? appearance_.accent_ : error));
            entry->SetAttribute(
                "outline-color", valid_ ? "transparent" : ColorPickerWindow::FormatHex(error));
        }
    }

    /**
     * @brief Restyle the existing controls so an appearance change preserves editing state.
     * @param root Outer picker layout.
     * @param appearance Effective system appearance.
     */
    void SetAppearance(ElementGroup& root, WindowAppearance appearance) {
        appearance_          = appearance;
        const bool dark      = appearance.dark_;
        const bool contrast  = appearance.increased_contrast_;
        const auto panel     = dark ? 0xFF252629 : 0xFFF5F6F8;
        const auto control   = dark ? 0xFF34353A : SK_ColorWHITE;
        const auto ink       = dark ? 0xFFF1F1F5 : 0xFF22242C;
        const auto secondary = dark ? 0xFFC1C2C9 : 0xFF515562;
        const auto border =
            dark ? (contrast ? 0xFFA7A8B0 : 0xFF515259) : (contrast ? 0xFF747784 : 0xFFD3D5DD);
        const auto pressed  = dark ? 0xFF494B52 : 0xFFE5E7ED;
        const auto disabled = dark ? 0xFF414249 : 0xFFE0E2E8;
        const auto hex      = ColorPickerWindow::FormatHex;
        root.SetBackground(panel);
        for (const auto id :
             {"hue-label",
              "hue-value",
              "opacity-label",
              "opacity-value",
              "hex-label",
              "presets-label"}) {
            root.FindViewById(id)->SetAttribute("text-color", hex(secondary));
        }
        root.FindViewById("separator")->SetBackground(border);
        const auto valueGroup = root.FindViewById("value-group");
        valueGroup->SetBackground(control);
        valueGroup->SetBorder(1, border);
        if (const auto entry = entry_.lock()) {
            entry->SetAttribute("text-color", hex(ink));
        }
        RefreshEntryTone();

        const auto cancel = root.FindViewById("cancel");
        cancel->SetAttribute("button-color", hex(control));
        cancel->SetAttribute("pressed-color", hex(pressed));
        cancel->SetAttribute("focus-ring-color", hex(appearance.accent_));
        cancel->SetAttribute("text-color", hex(ink));
        cancel->SetBorder(1, border);
        cancel->SetAttribute("hover-border-color", hex(secondary));

        const auto apply      = root.FindViewById("apply");
        const auto primaryInk = ContrastingInk(appearance.accent_);
        apply->SetAttribute("button-color", hex(appearance.accent_));
        apply->SetAttribute("pressed-color", hex(PressedAccent(appearance.accent_, primaryInk)));
        apply->SetAttribute("disabled-color", hex(disabled));
        apply->SetAttribute("focus-ring-color", hex(primaryInk));
        apply->SetAttribute("text-color", hex(valid_ ? primaryInk : secondary));
        apply->SetBorder(1, dark ? 0x32FFFFFF : 0x22000000);
        apply->SetAttribute("hover-border-color", dark ? "#72FFFFFF" : "#55000000");

        for (const auto& weak : surfaces_) {
            if (const auto surface = weak.lock()) {
                surface->SetAppearance(appearance);
            }
        }
        for (const auto& weak : presets_) {
            if (const auto swatch = weak.lock()) {
                swatch->SetBorder(1, dark ? 0x52FFFFFF : 0x360B1427);
                swatch->SetAttribute("hover-border-color", hex(secondary));
            }
        }
    }

    /**
     * @brief Current window appearance, also used while validating the entry.
     */
    WindowAppearance appearance_;

    /**
     * @brief Current selection in hue, saturation and brightness coordinates.
     */
    std::array<float, 3> hsv_{};

    /**
     * @brief Current resolved ARGB color.
     */
    SkColor color_ = SK_ColorBLACK;

    /**
     * @brief Last displayed hue angle in degrees, or -1 before the first update.
     */
    int hue_degrees_ = -1;

    /**
     * @brief Last displayed opacity percentage, or -1 before the first update.
     */
    int opacity_percent_ = -1;

    /**
     * @brief Current validity of the hexadecimal entry.
     */
    bool valid_ = true;

    /**
     * @brief Optional live receiver owned by the content tree.
     */
    ColorPickerWindow::Preview preview_;

    /**
     * @brief Localized hint shown while the entry is valid.
     */
    std::string entry_hint_;

    /**
     * @brief Localized message shown for invalid hex input.
     */
    std::string entry_error_;

    /**
     * @brief Hexadecimal entry field.
     */
    std::weak_ptr<TextField> entry_;

    /**
     * @brief Entry hint and validation message.
     */
    std::weak_ptr<Label> hint_;

    /**
     * @brief Visible hue angle label.
     */
    std::weak_ptr<Label> hue_;

    /**
     * @brief Visible percentage label.
     */
    std::weak_ptr<Label> opacity_;

    /**
     * @brief Commit control disabled during an invalid edit.
     */
    std::weak_ptr<Button> apply_;

    /**
     * @brief Channel artwork and current-color swatch.
     */
    std::array<std::weak_ptr<ColorPickerSurface>, 4> surfaces_;

    /**
     * @brief Preset buttons in palette order for the current-color check mark.
     */
    std::array<std::weak_ptr<Button>, kPresets.size()> presets_;
};

}

/**
 * @brief Return the tool window's content size.
 * @return Width and height in logical pixels.
 */
SkISize ColorPickerWindow::GetContentSize() noexcept {
    return SkISize::Make(376, 396);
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
 * @brief Build the picker content using stock controls and Skia color surfaces.
 * @param initial Initial ARGB color.
 * @param completed Receiver for apply and cancel actions.
 * @param preview Receiver for live changes.
 * @return Detached color picker content and appearance state.
 */
std::pair<std::shared_ptr<ElementGroup>, std::shared_ptr<PickerState>> BuildPicker(
    SkColor                       initial,
    ColorPickerWindow::Completion completed,
    ColorPickerWindow::Preview    preview) {
    std::string error;
    const auto  root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(kLayout, {}, error));
    if (!root) {
        return {};
    }

    const auto entry   = std::dynamic_pointer_cast<TextField>(root->FindViewById("hex"));
    const auto hint    = std::dynamic_pointer_cast<Label>(root->FindViewById("hex-hint"));
    const auto opacity = std::dynamic_pointer_cast<Label>(root->FindViewById("opacity-value"));
    const auto apply   = std::dynamic_pointer_cast<Button>(root->FindViewById("apply"));
    const auto cancel  = std::dynamic_pointer_cast<Button>(root->FindViewById("cancel"));
    const auto presets = std::dynamic_pointer_cast<ElementGroup>(root->FindViewById("presets"));
    if (!entry || !hint || !opacity || !apply || !cancel || !presets) {
        return {};
    }

    root->FindViewById("hue-label")->SetAttribute("text", Caption("ui.color_picker.hue", "Hue"));
    root->FindViewById("opacity-label")
        ->SetAttribute("text", Caption("ui.color_picker.opacity", "Opacity"));
    root->FindViewById("presets-label")
        ->SetAttribute("text", Caption("ui.color_picker.presets", "Presets"));
    root->FindViewById("hex-label")
        ->SetAttribute("text", Caption("ui.color_picker.hex_short", "HEX"));
    entry->SetAttribute("accessibility-label", Caption("ui.color_picker.hex", "Hexadecimal color"));
    apply->SetText(Caption("ui.color_picker.apply", "Apply"));
    cancel->SetText(Caption("ui.color_picker.cancel", "Cancel"));

    const auto state    = std::make_shared<PickerState>();
    state->entry_hint_  = Caption("ui.color_picker.hex_hint", "Six RGB or eight RGBA hex digits");
    state->entry_error_ = Caption(
        "ui.color_picker.hex_error", "Enter a valid six-digit RGB or eight-digit RGBA color.");
    hint->SetText(state->entry_hint_);
    state->entry_     = entry;
    state->hint_      = hint;
    state->hue_       = std::dynamic_pointer_cast<Label>(root->FindViewById("hue-value"));
    state->opacity_   = opacity;
    state->apply_     = apply;
    using Kind        = ColorPickerSurface::Kind;
    const auto attach = [&](std::size_t                       index,
                            std::string_view                  id,
                            Kind                              kind,
                            ColorPickerSurface::ChangeHandler change = {}) {
        const auto slot    = std::dynamic_pointer_cast<ElementGroup>(root->FindViewById(id));
        const auto surface = std::make_shared<ColorPickerSurface>(kind, std::move(change));
        surface->SetSize("100%", "100%");
        if (kind == Kind::PREVIEW) {
            surface->SetOriginalColor(initial);
        }
        state->surfaces_[index] = surface;
        return slot && slot->AddChild(surface);
    };

    const auto updateHsv = [state] {
        auto hsv = state->hsv_;
        if (hsv[0] == 360.f) {
            hsv[0] = 0;
        }
        state->Update(SkHSVToColor(SkColorGetA(state->color_), hsv.data()), true);
    };
    if (!attach(
            0,
            "plane",
            Kind::PLANE,
            [state, updateHsv](float saturation, float value) {
                state->hsv_[1] = saturation;
                state->hsv_[2] = value;
                updateHsv();
            }) ||
        !attach(
            1,
            "hue",
            Kind::HUE,
            [state, updateHsv](float hue, float) {
                state->hsv_[0] = hue * 360;
                updateHsv();
            }) ||
        !attach(
            2,
            "opacity",
            Kind::OPACITY,
            [state](float alpha, float) {
                state->Update(SkColorSetA(state->color_, std::lround(alpha * 255)), true);
            }) ||
        !attach(3, "preview", Kind::PREVIEW)) {
        return {};
    }

    for (std::size_t index = 0; index < kPresets.size(); ++index) {
        const auto color  = kPresets[index];
        const auto swatch = std::make_shared<Button>();
        const auto hex    = ColorPickerWindow::FormatHex(color);
        swatch->SetSize(SkSize::Make(21, 21));
        swatch->SetAttribute("min-height", "21");
        swatch->SetAttribute("padding-horizontal", "0");
        swatch->SetAttribute("padding-vertical", "0");
        swatch->SetAttribute("button-color", hex);
        swatch->SetAttribute("corner-radius", "6");
        swatch->SetAttribute("font-size", "12");
        const auto ink = ContrastingInk(color);
        swatch->SetTextColor(ink);
        swatch->SetAttribute("focus-ring-color", ColorPickerWindow::FormatHex(ink));
        swatch->SetAttribute("focus-ring-width", "1");
        state->presets_[index] = swatch;
        swatch->SetAttribute("accessibility-label", hex);
        swatch->SetOnClick([state, color] { state->SetRgb(color, true); });
        if (!presets->AddChild(swatch)) {
            return {};
        }
    }

    state->SetRgb(initial, true);
    state->preview_ = std::move(preview);
    entry->SetOnTextChanged([state](TextField& field) {
        if (const auto parsed = ParseEntry(field.GetText(), SkColorGetA(state->color_))) {
            state->SetRgb(*parsed, false);
        } else {
            state->SetValid(false);
        }
    });

    const auto finish = [completed = std::move(completed)](std::optional<SkColor> color) {
        if (completed) {
            completed(color);
        }
    };
    apply->SetOnClick([state, finish] {
        if (state->valid_) {
            finish(state->color_);
        }
    });
    cancel->SetOnClick([finish] { finish(std::nullopt); });
    const auto handleKeys = [state, finish](ViewEvent& event) {
        const auto* command = std::get_if<TextCommand>(&event.GetValue());
        if (const auto entry = state->entry_.lock();
            entry && &event.GetTarget() == entry.get() && entry->HasMarkedText()) {
            return;
        }
        if (command && *command == TextCommand::ESCAPE) {
            event.PreventDefault();
            finish(std::nullopt);
        } else if (
            command && *command == TextCommand::ENTER &&
            !dynamic_cast<Button*>(&event.GetTarget())) {
            event.PreventDefault();
            if (state->valid_) {
                finish(state->color_);
            }
        }
    };
    root->AddEventListener("key-command", EventPhase::CAPTURE, handleKeys);
    root->AddEventListener("key-command", EventPhase::TARGET, handleKeys);
    return {root, state};
}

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
    auto [content, state] = BuildPicker(initial, std::move(completed), std::move(preview));
    if (content) {
        state->SetAppearance(*content, appearance);
    }
    return content;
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
        std::move(preview));
    if (!content) {
        return {};
    }
    const auto size      = GetContentSize();
    options.width_       = size.width();
    options.height_      = size.height();
    options.resizable_   = false;
    options.tool_window_ = true;
    if (options.title_.empty() || options.title_ == WindowOptions{}.title_) {
        options.title_ = Caption("ui.color_picker.title", "Choose color");
    }
    auto window = Dialog::Open(app, options, content, [result, completed = std::move(completed)] {
        if (completed) {
            completed(*result);
        }
    });
    if (window) {
        *dialog = window;
        window->SetAppearanceCallback([root   = std::weak_ptr(content),
                                       picker = std::weak_ptr(state)](WindowAppearance appearance) {
            if (const auto tree = root.lock()) {
                if (const auto model = picker.lock()) {
                    model->SetAppearance(*tree, appearance);
                }
            }
        });
        content->Layout(SkSize::Make(size.width(), size.height()));
        if (const auto entry = content->FindViewById("hex")) {
            static_cast<void>(entry->RequestFocus());
        }
    }
    return window;
}

}
