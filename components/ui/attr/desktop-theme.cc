/**
 * @file desktop-theme.cc
 * @brief Shares neutral drawing roles and state colors across desktop components.
 */

#include "desktop-theme.h"

#include <cmath>
#include <initializer_list>

namespace XOS::UI {
namespace {

/**
 * @brief Convert a desktop palette color to the XML attribute representation.
 * @param color ARGB color value.
 * @return Hexadecimal value, including alpha for translucent colors.
 */
std::string HexColor(SkColor color) {
    constexpr std::string_view kDigits = "0123456789ABCDEF";
    std::string                result(SkColorGetA(color) == 255 ? 7 : 9, '#');
    for (auto index = result.size() - 1; index > 0; --index) {
        result[index] = kDigits[color & 15];
        color >>= 4;
    }
    return result;
}

/**
 * @brief Choose the text color with the higher contrast against the system tint.
 * @param accent Opaque sRGB fill.
 * @return Opaque black or white.
 */
SkColor AccentInk(SkColor accent) {
    const auto linear = [](U8CPU channel) {
        const auto value = channel / 255.;
        return value <= .04045 ? value / 12.92 : std::pow((value + .055) / 1.055, 2.4);
    };
    const auto luminance = .2126 * linear(SkColorGetR(accent)) +
                           .7152 * linear(SkColorGetG(accent)) +
                           .0722 * linear(SkColorGetB(accent));
    return luminance > .179 ? SK_ColorBLACK : SK_ColorWHITE;
}

}

/**
 * @brief Mix the system tint with a contrasting neutral for thin control marks.
 * @param appearance Current desktop appearance.
 * @return Tint for a checkmark, disclosure or small focus indicator.
 */
SkColor GetDesktopMarkColor(WindowAppearance appearance) noexcept {
    const unsigned target = appearance.dark_ ? 255 : 0;
    const unsigned weight = appearance.dark_ ? 3 : 1;
    const auto     adapt  = [target, weight](unsigned channel) {
        return (channel * (10 - weight) + target * weight + 5) / 10;
    };
    return SkColorSetRGB(
        adapt(SkColorGetR(appearance.accent_)),
        adapt(SkColorGetG(appearance.accent_)),
        adapt(SkColorGetB(appearance.accent_)));
}

/**
 * @brief Update shared semantic resources from the active system appearance.
 * @param theme Theme receiving the palette.
 * @param appearance Active window appearance.
 * @param preset Visual variant to update.
 */
void UpdateDesktopColors(Theme& theme, WindowAppearance appearance, DesktopThemePreset preset) {
    const bool dark = appearance.dark_;
    const auto set  = [&](std::string name, const char* light, const char* dim) {
        theme.SetResource(std::move(name), dark ? dim : light);
    };
    set("color/shell", "#F1F2F4", "#27282C");
    set("color/panel", "#FFFFFF", "#303136");
    set("color/stage", "#FAFAFC", "#202124");
    set("color/ink", "#202229", "#F2F2F6");
    set("color/muted", "#595D69", "#C1C3CC");
    set("color/line", "#D9DBE2", "#494B54");
    if (appearance.increased_contrast_) {
        set("color/line", "#777B87", "#A5A8B2");
    }
    set("color/hover", "#F0F2F6", "#3B3D44");
    set("color/pressed", "#E3E6EC", "#484A55");
    set("color/disabled", "#E8EAF0", "#42444B");
    set("color/disabled-ink", "#616673", "#B5B7C2");
    set("color/track", "#DCE0E8", "#4B4D58");
    set("color/thumb", "#727986", "#AEB2C2");
    set("color/scroll-thumb", "#9B677483", "#9BAEB2C2");
    set("color/highlight", "#DFE9FA", "#38445A");
    set("color/error", "#A9273D", "#FFA5AF");
    set("color/success", "#27624E", "#96DBBD");
    set("color/code", "#F8F9FB", "#212227");
    set("color/code-string", "#795011", "#EBCB84");
    set("color/code-number", "#7943AF", "#C1A4F3");
    set("color/code-keyword", "#9E3166", "#F098BC");
    set("color/code-symbol", "#154F92", "#A8CCFF");
    set("color/markdown-link", "#245E86", "#92C9F2");
    set("color/markdown-code-ink", "#6B471B", "#EAC388");
    set("color/markdown-code-fill", "#F2EFEB", "#37322C");
    theme.SetResource("color/field", "@color/panel");
    theme.SetResource("color/popup", "@color/panel");
    theme.SetResource("color/field-line", "@color/line");
    theme.SetResource("color/accent", HexColor(appearance.accent_));
    theme.SetResource("color/action", "@color/accent");
    theme.SetResource("color/focus", "@color/accent");
    if (preset == DesktopThemePreset::WORKBENCH) {
        set("color/shell", "#F8F8F8", "#212222");
        set("color/stage", "#F1F2F2", "#181818");
        set("color/panel", "#FFFFFF", "#262626");
        set("color/field", "#FDFDFD", "#303030");
        set("color/popup", "#FFFFFF", "#2D2D2D");
        set("color/ink", "#252727", "#F3F3F3");
        set("color/muted", "#5E6264", "#B9B9B9");
        set("color/hover", "#EBEDEE", "#323232");
        set("color/pressed", "#E0E4E5", "#3D3D3D");
        set("color/disabled", "#EEEFF0", "#2D2D2D");
        set("color/disabled-ink", "#686D6F", "#A0A0A0");
        set("color/track", "#DDE1E2", "#484848");
        set("color/thumb", "#737B7E", "#A2A2A2");
        set("color/scroll-thumb", "#66737B7E", "#66A2A2A2");
        set("color/scroll-hover", "#737B7E", "#A2A2A2");
        set("color/scroll-drag", "#3B5D70", "#D1D1D1");
        set("color/switch-off", "#A5AAAC", "#474747");
        set("color/switch-on", "#3B5D70", "#727D82");
        set("color/highlight", "#E4EBEE", "#363637");
        set("color/code", "#F8F8F8", "#1D1D1D");
        set("color/code-number", "#945C22", "#E0B27C");
        set("color/code-keyword", "#A93840", "#F18E94");
        appearance.accent_ = dark ? 0xFFE8E8E8 : 0xFF3B5D70;
        theme.SetResource("color/accent", HexColor(appearance.accent_));
        set("color/focus", "#3B5D70", "#ADADAD");
        set("color/action-hover", "#304E60", "#F6F6F6");
        set("color/action-pressed", "#294553", "#CECECE");
        if (!appearance.increased_contrast_) {
            set("color/line", "#DFE1E2", "#3A3A3A");
            set("color/field-line", "#C4C9CB", "#535353");
        } else {
            set("color/line", "#777B7D", "#AAAAAA");
        }
    }
    theme.SetResource("color/mark", HexColor(GetDesktopMarkColor(appearance)));
    theme.SetResource("color/action-text", HexColor(AccentInk(appearance.accent_)));
}

/**
 * @brief Install reusable control styling while leaving layout and behavior to each view.
 * @param theme Theme receiving styles and defaults.
 * @param appearance Initial window palette.
 * @param preset Built-in visual variant.
 */
void InstallDesktopTheme(Theme& theme, WindowAppearance appearance, DesktopThemePreset preset) {
    UpdateDesktopColors(theme, appearance, preset);
    const bool  workbench = preset == DesktopThemePreset::WORKBENCH;
    const char* textSize  = workbench ? "12" : "13";
    const auto  style     = [&](std::string                        name,
                           Theme::Attributes                  attributes,
                           std::initializer_list<const char*> components,
                           std::string                        base               = {},
                           Theme::Attributes                  workbenchOverrides = {}) {
        for (const auto component : components) {
            theme.SetDefault(component, name);
        }
        if (workbench) {
            for (auto& [property, value] : workbenchOverrides) {
                attributes.insert_or_assign(property, std::move(value));
            }
        }
        theme.SetStyle(std::move(name), std::move(attributes), std::move(base));
    };
    style(
        "DesktopText",
        {
            {"text-color", "@color/ink"},
            { "font-size",     textSize}
    },
        {"Label", "TextView", "RichText"});
    style(
        "DesktopButton",
        {
            {             "shadow", workbench ? "none" : "0 0.5 0.6 #19000000"},
            {       "button-color",                             "@color/panel"},
            {       "border-color",                        "@color/field-line"},
            {       "border-width",                                        "1"},
            {      "corner-radius",                                        "7"},
            {      "pressed-color",                           "@color/pressed"},
            { "hover-border-color",                             "@color/thumb"},
            {   "focus-ring-color",                             "@color/focus"},
            {   "focus-ring-width",                      workbench ? "0" : "2"},
            {     "disabled-color",                          "@color/disabled"},
            {"disabled-text-color",                      "@color/disabled-ink"},
    },
        {"Button", "ImageButton"},
        "DesktopText",
        {
            {"hover-background", "@color/hover"},
            {"focus-border-color", "@color/focus"},
            {"transition", "105ms ease-out"},
            {"min-height", "24"},
            {"padding-horizontal", "8"},
            {"padding-vertical", "3"},
            {"corner-radius", "6"},
        });
    style(
        "DesktopQuiet",
        {
            {    "button-color",  "transparent"},
            {    "border-width",            "0"},
            {          "shadow",         "none"},
            {"hover-background", "@color/hover"},
    },
        {},
        "DesktopButton",
        {{"focus-ring-width", "1.25"}});
    style(
        "DesktopPrimary",
        {
            {      "button-color",                                          "@color/action"},
            {        "text-color",                                     "@color/action-text"},
            {  "focus-ring-color",                                     "@color/action-text"},
            {     "pressed-color",          workbench ? "@color/action-pressed" : "inherit"},
            {      "border-color",                                          "@color/action"},
            {"hover-border-color", workbench ? "@color/action-hover" : "@color/action-text"},
    },
        {},
        "DesktopButton",
        {
            {"hover-background", "@color/action-hover"},
            {"focus-border-color", "@color/action-text"},
        });
    style(
        "DesktopChoice",
        {
            {          "button-color",       "@color/action"},
            {       "indicator-color",        "@color/panel"},
            {"indicator-border-color",        "@color/thumb"},
            {  "indicator-mark-color",  "@color/action-text"},
            {      "focus-ring-color",        "@color/focus"},
            {   "disabled-text-color", "@color/disabled-ink"},
    },
        {"CheckBox", "RadioButton", "Switch"},
        "DesktopText",
        {
            {"min-height", "24"},
            {"padding-vertical", "2"},
        });
    if (workbench) {
        style(
            "DesktopSwitch",
            {
                {   "button-color",  "@color/switch-on"},
                {"off-track-color", "@color/switch-off"},
        },
            {"Switch"},
            "DesktopChoice");
    }
    style(
        "DesktopCombo",
        {
            {      "button-color",     "@color/field"},
            { "popup-hover-color",     "@color/hover"},
            { "popup-check-color",      "@color/mark"},
            {   "indicator-color",       "@color/ink"},
            {  "popup-background",     "@color/popup"},
            {  "popup-text-color",       "@color/ink"},
            {   "popup-highlight", "@color/highlight"},
            {"popup-border-color",      "@color/line"},
    },
        {"ComboBox"},
        "DesktopButton",
        {
            {"popup-gap", "3"},
            {"popup-row-height", "24"},
        });
    style(
        "DesktopInput",
        {
            {           "background",           "@color/field"},
            {         "border-color",      "@color/field-line"},
            {         "border-width",                      "1"},
            {        "corner-radius",                      "7"},
            {         "accent-color",           "@color/focus"},
            {        "outline-width", workbench ? "1.25" : "1"},
            {    "placeholder-color",           "@color/muted"},
            {"scrollbar-thumb-color",    "@color/scroll-thumb"},
            {"scrollbar-track-color",            "transparent"},
    },
        {"TextField", "EditText", "RichEditor"},
        "DesktopText",
        {
            {"disabled-background", "@color/disabled"},
            {"disabled-border-color", "@color/line"},
            {"corner-radius", "6"},
        });
    style(
        "DesktopMarkdownView",
        {
            {"markdown-link-color", "@color/markdown-link"},
            {"markdown-code-color", "@color/markdown-code-ink"},
            {"markdown-code-background", "@color/markdown-code-fill"},
            {"markdown-marker-color", "@color/muted"},
            {"markdown-rule-color", "@color/line"},
        },
        {"MarkdownView"},
        "DesktopText");
    style(
        "DesktopMarkdownEditor",
        {
            {"background", "@color/code"},
            {"gutter-background", "@color/shell"},
            {"gutter-color", "@color/muted"},
            {"markdown-syntax-color", "@color/markdown-link"},
            {"markdown-code-color", "@color/markdown-code-ink"},
        },
        {"MarkdownEditor"},
        "DesktopInput");
    style(
        "DesktopMarkdownWorkspace",
        {
            {"gap", "10"},
            {"editor-background", "@color/code"},
            {"editor-border-color", "@color/line"},
            {"editor-corner-radius", "7"},
            {"editor-text-color", "@color/ink"},
            {"editor-accent-color", "@color/focus"},
            {"editor-scrollbar-thumb-color", "@color/scroll-thumb"},
            {"editor-gutter-background", "@color/shell"},
            {"editor-gutter-color", "@color/muted"},
            {"editor-markdown-syntax-color", "@color/markdown-link"},
            {"editor-markdown-code-color", "@color/markdown-code-ink"},
            {"preview-background", "@color/panel"},
            {"preview-text-color", "@color/ink"},
            {"preview-markdown-link-color", "@color/markdown-link"},
            {"preview-markdown-code-color", "@color/markdown-code-ink"},
            {"preview-markdown-code-background", "@color/markdown-code-fill"},
            {"preview-markdown-marker-color", "@color/muted"},
            {"preview-markdown-rule-color", "@color/line"},
        },
        {"MarkdownWorkspace"});
    style(
        "DesktopStepper",
        {
            {      "background",      "@color/field"},
            {    "border-color", "@color/field-line"},
            {    "border-width",                 "1"},
            {   "corner-radius",                 "7"},
            {    "accent-color",      "@color/focus"},
            {"focus-ring-color",      "@color/focus"},
            {      "rail-color",      "@color/hover"},
            {     "arrow-color",        "@color/ink"},
            {   "pressed-color",    "@color/pressed"},
    },
        {"SpinBox", "DoubleSpinBox"},
        "DesktopText",
        {
            {"corner-radius", "6"},
            {"min-height", "24"},
            {"disabled-background", "@color/disabled"},
        });
    style(
        "DesktopDate",
        {
            {"calendar-selected-text-color", "@color/action-text"},
            {                  "background",       "@color/field"},
            {                "border-color",  "@color/field-line"},
            {               "corner-radius",                  "7"},
            {           "placeholder-color",       "@color/muted"},
            {                 "clear-color",       "@color/muted"},
            {                 "error-color",       "@color/error"},
            {            "focus-ring-color",       "@color/focus"},
            {             "indicator-color",       "@color/muted"},
            {         "calendar-background",       "@color/popup"},
            {       "calendar-border-color",        "@color/line"},
            {         "calendar-text-color",         "@color/ink"},
            {        "calendar-muted-color",       "@color/muted"},
            {       "calendar-accent-color",      "@color/action"},
            {        "calendar-range-color",   "@color/highlight"},
    },
        {"DatePicker", "DateRangePicker"},
        "DesktopText",
        {
            {"min-height", "24"},
            {"corner-radius", "6"},
            {"calendar-width", "258"},
            {"calendar-height", "242"},
            {"calendar-gap", "3"},
            {"calendar-font-size", textSize},
        });
    style(
        "DesktopCalendar",
        {
            {"selected-text-color", "@color/action-text"},
            {         "background",       "@color/panel"},
            {       "border-color",        "@color/line"},
            {       "border-width",                  "1"},
            {      "corner-radius",                  "9"},
            {        "muted-color",       "@color/muted"},
            {       "accent-color",      "@color/action"},
            {        "range-color",   "@color/highlight"},
    },
        {"CalendarView"},
        "DesktopText",
        {
            {"width", "258"},
            {"height", "242"},
            {"corner-radius", "8"},
        });
    style(
        "DesktopProgress",
        {
            {"progress-color", "@color/accent"},
            {   "track-color",  "@color/track"},
    },
        {"ProgressBar"});
    style(
        "DesktopSlider",
        {
            {     "thumb-color",      "#FAFBFD"},
            {"focus-ring-color", "@color/focus"},
    },
        {"Slider", "SeekBar"},
        "DesktopProgress");
    style(
        "DesktopScrollBar",
        {
            {"thumb-color", "@color/scroll-thumb"},
            {"track-color",         "transparent"},
    },
        {"ScrollBar"},
        {},
        {
            {"thumb-hover-color", "@color/scroll-hover"},
            {"thumb-drag-color", "@color/scroll-drag"},
        });
    style(
        "DesktopScroller",
        {
            {"scrollbar-thumb-color", "@color/scroll-thumb"},
            {"scrollbar-track-color",         "transparent"},
    },
        {"ScrollView", "ListView", "RecyclerView"},
        {},
        {
            {"scrollbar-thumb-hover-color", "@color/scroll-hover"},
            {"scrollbar-thumb-drag-color", "@color/scroll-drag"},
        });
    style(
        "DesktopDivider",
        {
            {"background", "@color/line"}
    },
        {"Divider"});
    style(
        "DesktopActivity",
        {
            {"color", "@color/accent"}
    },
        {"ActivityIndicator"});
    style(
        "DesktopSplit",
        {
            {       "divider-color",   "@color/line"},
            {"active-divider-color", "@color/accent"},
    },
        {"SplitView"});
    style(
        "DesktopTabs",
        {
            {        "tab-track-color", "@color/hover"},
            {              "tab-color", "@color/panel"},
            {         "tab-text-color", "@color/muted"},
            {"selected-tab-text-color",   "@color/ink"},
            {        "tab-focus-color", "@color/focus"},
            {       "tab-border-color",  "@color/line"},
    },
        {"TabView"},
        {},
        {{"tab-font-size", textSize}});
    style(
        "DesktopCodeEditor",
        {
            {         "gutter-color",        "@color/muted"},
            {    "gutter-background",         "@color/code"},
            {         "string-color",  "@color/code-string"},
            {         "number-color",  "@color/code-number"},
            {        "literal-color",  "@color/code-number"},
            {        "keyword-color", "@color/code-keyword"},
            {           "type-color",  "@color/code-symbol"},
            {       "function-color",  "@color/code-symbol"},
            {        "comment-color",        "@color/muted"},
            {           "background",         "@color/code"},
            {         "border-color",         "@color/line"},
            {         "accent-color",        "@color/focus"},
            {           "text-color",          "@color/ink"},
            {"scrollbar-thumb-color",        "@color/thumb"},
            {"scrollbar-track-color",         "transparent"},
    },
        {"sublime-editor"},
        {},
        {{"font-size", textSize}});
    style(
        "DesktopConsole",
        {
            {           "background",    "@color/code"},
            {         "output-color",     "@color/ink"},
            {          "input-color",     "@color/ink"},
            {         "prompt-color", "@color/success"},
            {    "placeholder-color",   "@color/muted"},
            {         "accent-color",   "@color/focus"},
            {"scrollbar-thumb-color",   "@color/thumb"},
            {"scrollbar-track-color",    "transparent"},
    },
        {"Console", "ConsoleView"},
        {},
        {{"font-size", textSize}});
}

}
