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
<Flex width="100%" height="100%" padding="16" gap="12" background="#F8FAFA">
  <Flex id="plane" height="154" margin-horizontal="-4" />
  <Flex id="channels" gap="2">
    <Flex height="26" flex-direction="row" align-items="center" gap="6">
      <Label id="hue-label" width="82" wrap="true" font-size="12" text-color="#344F5C" />
      <Flex id="hue" height="24" flex-grow="1" />
      <Flex width="44" />
    </Flex>
    <Flex id="opacity-row" height="26" flex-direction="row" align-items="center" gap="6">
      <Label id="opacity-label" width="82" wrap="true" font-size="12" text-color="#344F5C" />
      <Flex id="opacity" height="24" flex-grow="1" />
      <Label id="opacity-value" width="44" font-size="12" text-color="#344F5C" />
    </Flex>
  </Flex>
  <Flex gap="4">
    <Flex height="36" flex-direction="row" align-items="center" padding-horizontal="6" gap="8"
      background="#FFFFFF" border-color="#D4E0E1" border-width="1" corner-radius="8">
      <Flex id="preview" width="24" height="24" />
      <Label id="hex-label" max-width="62" font-size="11" font-weight="700" text-color="#526C78" />
      <TextField id="hex" height="28" flex-grow="1" min-width="136" max-length="9" direction="ltr"
        font-size="14" text-color="#18303D" corner-radius="5" accent-color="#285B65"
        outline-color="transparent" outline-width="1" />
    </Flex>
    <Label id="hex-hint" height="22" wrap="true" font-size="11" text-color="#526C78" />
  </Flex>
  <Flex id="presets" height="26" flex-direction="row" align-items="center" gap="6">
    <Label id="presets-label" width="76" wrap="true" font-size="12" text-color="#344F5C" />
  </Flex>
  <Flex gap="8">
    <Flex height="1" background="#DAE3E5" />
    <Flex height="32" flex-direction="row" align-items="center" justify-content="end" gap="8">
      <Button id="cancel" min-width="76" height="32" corner-radius="7" font-size="13"
        button-color="#F8FAFA" hover-background="#EAF0F1" focus-ring-color="#285B65"
        text-color="#344F5C" />
      <Button id="apply" min-width="84" height="32" corner-radius="7" font-size="13"
        button-color="#285B65" hover-background="#214D56" disabled-color="#A7B9BB"
        focus-ring-color="#FFFFFF" text-color="#FFFFFF" font-weight="700" />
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
                    entry->SetText(desired);
                }
            }
        }
        SetValid(true);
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
        if (const auto hint = hint_.lock()) {
            hint->SetText(valid ? entry_hint_ : entry_error_);
            hint->SetTextColor(valid ? 0xFF526C78 : 0xFFA23542);
        }
        if (const auto apply = apply_.lock()) {
            apply->SetEnabled(valid);
        }
    }

    /**
     * @brief Current selection in hue, saturation and brightness coordinates.
     */
    std::array<float, 3> hsv_{};

    /**
     * @brief Current resolved ARGB color.
     */
    SkColor color_ = SK_ColorBLACK;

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
    return SkISize::Make(400, 418);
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

/**
 * @brief Build the picker content using stock controls and Skia color surfaces.
 * @param initial Initial ARGB color.
 * @param completed Receiver for apply and cancel actions.
 * @param preview Receiver for live changes.
 * @return Detached color picker content.
 */
std::shared_ptr<ElementGroup>
ColorPickerWindow::CreateContent(SkColor initial, Completion completed, Preview preview) {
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
        const auto hex    = FormatHex(color);
        swatch->SetSize(SkSize::Make(22, 22));
        swatch->SetAttribute("min-height", "22");
        swatch->SetAttribute("padding-horizontal", "0");
        swatch->SetAttribute("padding-vertical", "0");
        swatch->SetAttribute("button-color", hex);
        swatch->SetAttribute("corner-radius", "6");
        swatch->SetAttribute("font-size", "12");
        const auto luminance =
            2126 * SkColorGetR(color) + 7152 * SkColorGetG(color) + 722 * SkColorGetB(color);
        const auto ink = luminance > 1460000 ? SK_ColorBLACK : SK_ColorWHITE;
        swatch->SetTextColor(ink);
        swatch->SetBorder(1, 0x4030444B);
        swatch->SetAttribute("hover-border-color", "#1A3139");
        swatch->SetAttribute("focus-ring-color", FormatHex(ink));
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
    return root;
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
    const auto result  = std::make_shared<std::optional<SkColor>>();
    const auto dialog  = std::make_shared<std::weak_ptr<Window>>();
    const auto content = CreateContent(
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
        content->Layout(SkSize::Make(size.width(), size.height()));
        if (const auto entry = content->FindViewById("hex")) {
            static_cast<void>(entry->RequestFocus());
        }
    }
    return window;
}

}
