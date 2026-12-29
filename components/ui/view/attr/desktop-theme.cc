/**
 * @file desktop-theme.cc
 * @brief Shares neutral drawing roles and state colors across desktop components.
 */

#include "desktop-theme.h"

#include <cmath>
#include <initializer_list>

namespace XOS::UI {
namespace {

/*
 * Logical pixels. Keep workbench geometry identical across renderers and DPI scales.
 */
constexpr char kControlRadius[] = "8";
constexpr char kControlHeight[] = "24";
constexpr char kIconGap[]       = "6";
constexpr char kControlInset[]  = "8";
constexpr char kDesktopMotion[] = "desktop";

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
 * @brief Retain the system accent hue and darken it only as needed for white captions.
 * @param accent Accent.
 * @return The current desktop white caption fill.
 */
SkColor GetDesktopWhiteCaptionFill(SkColor accent) {
    const auto darken = [](unsigned channel) { return (7 * channel + 4) / 8; };
    while (AccentInk(accent) != SK_ColorWHITE) {
        accent = SkColorSetRGB(
            darken(SkColorGetR(accent)), darken(SkColorGetG(accent)), darken(SkColorGetB(accent)));
    }
    return accent;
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
    set("color/shell", "#F1F2F4", "#181818");
    set("color/panel", "#FFFFFF", "#222222");
    set("color/stage", "#FAFAFC", "#141414");
    set("color/ink", "#202229", "#F3F3F3");
    set("color/muted", "#595D69", "#B9B9B9");
    set("color/line", "#D9DBE2", "#444444");
    if (appearance.increased_contrast_) {
        set("color/line", "#777B87", "#A5A8B2");
    }
    set("color/hover", "#F0F2F6", "#313131");
    set("color/pressed", "#E3E6EC", "#404040");
    set("color/disabled", "#E8EAF0", "#353535");
    set("color/disabled-ink", "#616673", "#AAAAAA");
    set("color/track", "#DCE0E8", "#484848");
    set("color/thumb", "#727986", "#B1B1B1");
    set("color/scroll-thumb", "#9B677483", "#9BB1B1B1");
    set("color/highlight", "#DFE9FA", "#253859");
    set("color/error", "#A9273D", "#FFA5AF");
    set("color/success", "#27624E", "#96DBBD");
    set("color/code", "#F8F9FB", "#1A1A1A");
    set("color/code-string", "#795011", "#EBCB84");
    set("color/code-number", "#7943AF", "#C1A4F3");
    set("color/code-keyword", "#9E3166", "#F098BC");
    set("color/code-symbol", "#154F92", "#A8CCFF");
    set("color/link", "#2059B4", "#91BCFF");
    set("color/markdown-link", "#245E86", "#92C9F2");
    set("color/chart-series",
        "#326AB5|#11796C|#B45A22|#BC4459|#7255B5|#406778|#876424",
        "#77B4FF|#57D1BD|#FFAC68|#FF8095|#B49AF7|#8FC0CD|#E8C568");
    set("color/markdown-code-ink", "#6B471B", "#EAC388");
    set("color/markdown-code-fill", "#F2EFEB", "#37322C");
    theme.SetResource("color/field", "@color/panel");
    if (appearance.increased_contrast_) {
        set("color/menu-hover", "#9CC9FF", "#375D91");
    } else {
        set("color/menu-hover", "#E7EFFF", "#323D54");
    }
    theme.SetResource("color/popup", "@color/panel");
    theme.SetResource("color/field-line", "@color/line");
    theme.SetResource("color/accent", HexColor(appearance.accent_));
    theme.SetResource("color/action", "@color/accent");
    theme.SetResource("color/focus", "@color/accent");
    if (preset == DesktopThemePreset::WORKBENCH) {
        set("color/shell", "#F8F8FA", "#222222");
        set("color/sidebar", "#EDEEF2", "#191919");
        set("color/stage", "#F5F5F7", "#141414");
        set("color/panel", "#FFFFFF", "#202020");
        set("color/field", "#FBFCFE", "#292929");
        set("color/popup", "#FFFFFF", "#222222");
        set("color/ink", "#1D1D1F", "#F3F3F3");
        set("color/muted", "#686872", "#B9B9B9");
        set("color/hover", "#E8EBF1", "#303030");
        set("color/pressed", "#E3E8F1", "#393939");
        set("color/disabled", "#EEEFF0", "#282828");
        set("color/disabled-ink", "#686D6F", "#A0A0A0");
        set("color/track", "#E3E6EC", "#444444");
        set("color/thumb", "#737B7E", "#A2A2A2");
        set("color/scroll-thumb", "#66737B7E", "#66A2A2A2");
        set("color/scroll-hover", "#737B7E", "#A2A2A2");
        set("color/scroll-drag", "#0869D9", "#D1D1D1");
        set("color/switch-off", "#BABEC7", "#616161");
        set("color/switch-on", "#106BDD", "#258AFF");
        set("color/highlight", "#D9E9FF", "#26395B");
        set("color/code", "#F8F8F8", "#181818");
        set("color/code-number", "#945C22", "#E0B27C");
        set("color/code-keyword", "#A93840", "#F18E94");
        appearance.accent_ = dark ? 0xFF8BC0FF : 0xFF0869D9;
        theme.SetResource("color/accent", HexColor(appearance.accent_));

        /*
         * Keep the editing accent independent of the quieter perimeter colours.
         */
        set("color/focus", "#0869D9", "#64ACFF");
        set("color/hover-edge", "#A9ABB5", "#767676");
        set("color/panel-hover-edge", "#CDD0D8", "#505050");
        if (appearance.increased_contrast_) {
            set("color/focus-edge", "#004EA8", "#94CCFF");
            set("color/action-focus-edge", "#102849", "#FFFFFF");
        } else {
            set("color/focus-edge", "#3169CA", "#8DB7FF");
            set("color/action-focus-edge", "#113D8A", "#ABCDEE");
        }
        set("color/button", "#FFFFFF", "#353535");
        set("color/field-hover", "#F6F8FC", "#303030");
        set("color/button-hover", "#F4F7FC", "#414141");
        set("color/action", "#245FE0", "#2865E6");
        set("color/action-hover", "#2B6AEC", "#306BEA");
        set("color/action-pressed", "#194CB6", "#1A4FC1");
        if (!appearance.increased_contrast_) {
            set("color/line", "#DFDFE5", "#3A3A3A");
            set("color/field-line", "#CFD2DC", "#505050");
        } else {
            set("color/line", "#777B7D", "#AAAAAA");
        }
    }
    theme.SetResource("color/mark", HexColor(GetDesktopMarkColor(appearance)));
    theme.SetResource(
        "color/action-text",
        preset == DesktopThemePreset::WORKBENCH ? "#FFFFFF"
                                                : HexColor(AccentInk(appearance.accent_)));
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
            if (name == "DesktopStepper" || name == "DesktopDate" || name == "DesktopCalendar" ||
                name == "DesktopCodeEditor" || name == "DesktopConsole") {
                attributes.try_emplace("border-width", "1px");
                attributes.try_emplace("border-color", "@color/field-line");
                attributes.try_emplace("corner-radius", "6");
                attributes.try_emplace("hover-border-color", "@color/hover-edge");
                if (name == "DesktopStepper" || name == "DesktopDate") {
                    attributes.insert_or_assign("focus-ring-color", "@color/focus-edge");
                }
                attributes.try_emplace("pressed-border-color", "@color/focus-edge");
                attributes.try_emplace("focus-border-color", "@color/focus-edge");
                attributes.try_emplace("disabled-opacity", "0.56");
            }
            if (name == "DesktopInput" || name == "DesktopChoice" || name == "DesktopProgress" ||
                name == "DesktopScrollBar" || attributes.contains("focus-border-color")) {
                attributes.try_emplace("transition", kDesktopMotion);
            }
            if (attributes.contains("border-width") && attributes.at("border-width") == "1") {
                attributes.insert_or_assign("border-width", "1px");
            }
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
        {"RichText"});
    style(
        "DesktopSegments",
        {
            {         "background",       "@color/hover"},
            {         "text-color",       "@color/muted"},
            {     "selected-color",      "@color/action"},
            {"selected-text-color", "@color/action-text"}
    },
        {"SegmentedControl"});
    style(
        "DesktopCommandBar",
        {
            {    "text-color",        "@color/ink"},
            {  "button-color",      "@color/panel"},
            {    "line-color", "@color/field-line"},
            {"selected-color",  "@color/highlight"},
            {  "accent-color",      "@color/focus"}
    },
        {"ToolBar", "MenuBar"});
    style(
        "DesktopBreadcrumb",
        {
            {   "text-color", "@color/muted"},
            {"current-color",   "@color/ink"}
    },
        {"Breadcrumb"});
    style(
        "DesktopToast",
        {
            {"surface-color", "@color/panel"}
    },
        {"Toast"});
    style(
        "DesktopLabel",
        {
            {"link-color", "@color/link"}
    },
        {"Label", "TextView"},
        "DesktopText");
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
            {   "focus-ring-width",                      workbench ? "1" : "2"},
            {     "disabled-color",                          "@color/disabled"},
            {"disabled-text-color",                      "@color/disabled-ink"},
    },
        {"Button", "ImageButton"},
        "DesktopText",
        {
            {"raised", "true"},
            {"shadow", "0 0.5 0.75 #12000000"},
            {"button-color", "@color/button"},
            {"loading-opacity", "0.7"},
            {"icon-gap", kIconGap},
            {"hover-border-color", "@color/hover-edge"},
            {"pressed-border-color", "@color/focus-edge"},
            {"disabled-border-color", "@color/line"},
            {"hover-background", "@color/button-hover"},
            {"focus-border-color", "@color/focus-edge"},
            {"transition", kDesktopMotion},
            {"min-height", kControlHeight},
            {"padding-horizontal", kControlInset},
            {"padding-vertical", "3"},
            {"corner-radius", kControlRadius},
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
        {{"focus-ring-width", "1"},
         {"focus-ring-color", "@color/focus-edge"},
         {"raised", "false"}});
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
            {"pressed-border-color", "@color/action-pressed"},
            {"focus-border-color", "@color/action-focus-edge"},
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
            {"min-height", kControlHeight},
            {"padding-vertical", "2"},
            {"button-color", "@color/switch-on"},
            {"raised", "true"},
            {"hover-opacity", "1"},
            {"pressed-opacity", "1"},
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
            {      "button-color",      "@color/field"},
            { "popup-hover-color", "@color/menu-hover"},
            { "popup-check-color",       "@color/mark"},
            {   "indicator-color",        "@color/ink"},
            {  "popup-background",      "@color/popup"},
            {  "popup-text-color",        "@color/ink"},
            {   "popup-highlight",  "@color/highlight"},
            {"popup-border-color",       "@color/line"},
    },
        {"ComboBox"},
        "DesktopButton",
        {
            {"popup-gap", "3"},

            /*
             * A selector reads as a field, including in compact toolbars.
             */
            {"raised", "false"},
            {"shadow", "none"},
            {"indicator-color", "@color/muted"},
            {"hover-background", "@color/field-hover"},
            {"popup-row-height", "28"},
        });
    style(
        "DesktopInput",
        {
            {           "background",        "@color/field"},
            {         "border-color",   "@color/field-line"},
            {         "border-width",                   "1"},
            {        "corner-radius",                   "7"},
            {         "accent-color",        "@color/focus"},

            /*
             * The workbench uses the physical border for focus, leaving the caret vivid.
             */
            {        "outline-width", workbench ? "0" : "1"},
            {    "placeholder-color",        "@color/muted"},
            {"scrollbar-thumb-color", "@color/scroll-thumb"},
            {"scrollbar-track-color",         "transparent"},
    },
        {"TextField", "EditText", "RichEditor"},
        "DesktopText",
        {
            {"disabled-background", "@color/disabled"},
            {"disabled-opacity", "0.62"},
            {"error-border-color", "@color/error"},
            {"readonly-background", "@color/shell"},
            {"disabled-border-color", "@color/line"},
            {"box-shadow", "inset 0 1px 1px rgba(0,0,0,.045)"},
            {"hover-border-color", "@color/hover-edge"},
            {"pressed-border-color", "@color/focus-edge"},
            {"focus-border-color", "@color/focus-edge"},
            {"corner-radius", kControlRadius},
        });
    style(
        "DesktopMarkdownView",
        {
            {     "markdown-link-color",      "@color/markdown-link"},
            {     "markdown-code-color",  "@color/markdown-code-ink"},
            {"markdown-code-background", "@color/markdown-code-fill"},
            {   "markdown-marker-color",              "@color/muted"},
            {     "markdown-rule-color",               "@color/line"},
    },
        {"MarkdownView"},
        "DesktopText");
    style(
        "DesktopMarkdownEditor",
        {
            {           "background",              "@color/code"},
            {    "gutter-background",             "@color/shell"},
            {         "gutter-color",             "@color/muted"},
            {"markdown-syntax-color",     "@color/markdown-link"},
            {  "markdown-code-color", "@color/markdown-code-ink"},
    },
        {"MarkdownEditor"},
        "DesktopInput");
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
            {"corner-radius", kControlRadius},
            {"min-height", kControlHeight},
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
            {"min-height", kControlHeight},
            {"corner-radius", kControlRadius},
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
            {"corner-radius", kControlRadius},
        });
    style(
        "DesktopProgress",
        {
            {"progress-color", "@color/accent"},
            {   "track-color",  "@color/track"},
    },
        {"ProgressBar"},
        {},
        {{"raised", "true"},
         {"progress-color", "@color/switch-on"},
         {"track-height", "4"},
         {"hover-opacity", "1"},
         {"pressed-opacity", "1"},
         {"disabled-opacity", "0.45"}});
    style(
        "DesktopSlider",
        {
            {     "thumb-color",      "#FAFBFD"},
            {"focus-ring-color", "@color/focus"},
    },
        {"Slider", "SeekBar"},
        "DesktopProgress",
        {{"disabled-opacity", "0.58"}});
    style(
        "DesktopScrollBar",
        {
            {"thumb-color", "@color/scroll-thumb"},
            {"track-color",         "transparent"},
    },
        {"ScrollBar"},
        {},
        {
            {"pressed-opacity", "1"},
            {"thumb-hover-color", "@color/scroll-hover"},
            {"thumb-drag-color", "@color/scroll-drag"},
        });
    style(
        "DesktopScroller",
        {
            {"scrollbar-thumb-color", "@color/scroll-thumb"},
            {"scrollbar-track-color",         "transparent"},
    },
        {"ScrollView"},
        {},
        {
            {"scrollbar-thumb-hover-color", "@color/scroll-hover"},
            {"scrollbar-thumb-drag-color", "@color/scroll-drag"},
        });
    style(
        "DesktopTable",
        {
            {           "background",        "@color/panel"},
            {           "text-color",          "@color/ink"},
            {    "header-background",        "@color/field"},
            {    "header-text-color",        "@color/muted"},
            {      "row-hover-color",        "@color/hover"},
            {  "row-selection-color",    "@color/highlight"},
            {           "grid-color",         "@color/line"},
            {         "accent-color",        "@color/focus"},
            {"scrollbar-thumb-color", "@color/scroll-thumb"}
    },
        {"TableView", "TreeTableView"});
    style(
        "DesktopList",
        {
            {     "row-text-color",       "@color/ink"},
            {    "row-hover-color",     "@color/hover"},
            {"row-selection-color", "@color/highlight"}
    },
        {"ListView", "RecyclerView"},
        "DesktopScroller");
    style(
        "DesktopGrid",
        {
            {  "item-background",      "@color/field"},
            {"item-border-color", "@color/field-line"},
            {     "accent-color",      "@color/focus"}
    },
        {"GridView"},
        "DesktopList");
    style(
        "DesktopDivider",
        {
            {"background", "@color/line"}
    },
        {"Divider"},
        {},
        {{"hover-background", "@color/thumb"},
         {"pressed-background", "@color/focus"},
         {"disabled-opacity", "0.45"}});
    style(
        "DesktopActivity",
        {
            {"color", "@color/accent"}
    },
        {"ActivityIndicator"},
        {},
        {{"hover-opacity", "0.86"}, {"pressed-opacity", "0.7"}, {"disabled-opacity", "0.4"}});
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
        {{"tab-font-size", textSize}, {"raised-tabs", "true"}, {"tab-color", "@color/button"}});
    style(
        "DesktopCharts",
        {
            {   "chart-text-color",          "@color/ink"},
            {   "chart-grid-color",         "@color/line"},
            {"chart-tooltip-color",        "@color/popup"},
            {      "chart-palette", "@color/chart-series"},
    },
        {"Charts", "charts"});
    style(
        "DesktopTree",
        {
            {         "row-text-color",          "@color/ink"},
            {"row-disabled-text-color", "@color/disabled-ink"},
            {        "row-hover-color",        "@color/hover"},
            {    "row-selection-color",    "@color/highlight"},
            {        "row-focus-color",        "@color/focus"},
            {  "scrollbar-thumb-color",        "@color/thumb"},
    },
        {"TreeView", "tree-view"},
        {},
        {{"font-size", textSize}});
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
