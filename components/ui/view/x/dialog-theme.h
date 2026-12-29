/**
 * @file dialog-theme.h
 * @brief Shared surfaces, focus colors and raised controls for stock desktop dialogs.
 */

#ifndef NXR_UI_VIEW_X_DIALOG_THEME_H
#define NXR_UI_VIEW_X_DIALOG_THEME_H

#include "../attr/desktop-theme.h"
#include "../attr/theme.h"

#include <array>
#include <cstdio>
#include <string>

namespace XOS::UI::Detail {

/**
 * @brief Serialize an sRGB color as the theme's ARGB token.
 * @param color Color to apply.
 * @return Text representation of the dialog color.
 */
inline std::string DialogColor(SkColor color) {
    std::array<char, 10> hex{};
    if (SkColorGetA(color) == 255) {
        std::snprintf(hex.data(), hex.size(), "#%06X", static_cast<unsigned int>(color & 0xFFFFFF));
    } else {
        std::snprintf(hex.data(), hex.size(), "#%08X", static_cast<unsigned int>(color));
    }
    return hex.data();
}

/**
 * @brief Restrict translucency to the rail over a real desktop material.
 * @param theme Palette and metrics for the current appearance.
 * @param appearance Active system or application appearance.
 * @param material Material for dialog colors.
 */
inline void SetDialogColors(Theme& theme, WindowAppearance appearance, bool material = false) {
    UpdateDesktopColors(theme, appearance);
    const bool dark     = appearance.dark_;
    const bool contrast = appearance.increased_contrast_;
    const auto stage    = dark ? 0xFF121212 : SK_ColorWHITE;
    const auto shell    = dark ? 0xFF0A0A0A : 0xFFF2F4F8;
    const auto layer    = material && !contrast && !appearance.reduced_transparency_
                              ? SkColorSetA(shell, dark ? 178 : 190)
                              : shell;
    const auto set      = [&](const char* name, SkColor color) {
        theme.SetResource(std::string("color/") + name, DialogColor(color));
    };
    const auto ink      = dark ? 0xFFF3F3F3 : 0xFF20242D;
    const auto muted    = contrast ? ink : dark ? 0xFFA6A6A6 : 0xFF626977;
    const auto accent   = contrast ? ink : dark ? 0xFF2865E6 : 0xFF245FE0;
    const auto onAccent = dark && contrast ? SK_ColorBLACK : SK_ColorWHITE;
    const auto mark     = dark || contrast ? ink : 0xFF2455B4;
    set("ink", ink);
    set("muted", muted);
    set("chrome", dark ? 0xFF151515 : 0xFFF8F9FB);
    set("shell", layer);
    set("stage", stage);
    set("panel", dark ? 0xFF242424 : SK_ColorWHITE);
    set("popup", dark ? 0xFF202020 : SK_ColorWHITE);
    set("line", contrast ? ink : dark ? 0xFF343434 : 0xFFDDE1E9);
    set("field", dark ? 0xFF232323 : SK_ColorWHITE);
    set("recess", dark ? 0xFF1C1C1C : 0xFFF5F6F9);
    set("field-line", contrast ? muted : dark ? 0xFF323232 : 0xFFD9DEE7);
    set("rule", contrast ? muted : dark ? 0xFF282828 : 0xFFE8EBF0);
    set("sidebar-line", contrast ? muted : dark ? 0xFF212121 : 0xFFDFE3EB);
    set("hover", dark ? 0xFF202020 : 0xFFEDEFF5);
    set("pressed", dark ? 0xFF333333 : 0xFFE0E5ED);
    set("disabled", dark ? 0xFF2B2B2B : 0xFFE9ECF2);
    set("disabled-ink", dark ? 0xFF9C9C9C : 0xFF666D7A);
    set("menu-hover", dark ? 0xFF373737 : 0xFFE9F0FF);
    set("thumb", dark ? 0xFF969696 : 0xFF778197);
    set("scroll-thumb", dark ? 0x669E9E9E : 0x6677839A);
    set("place", dark ? 0xFF252525 : 0xFFE0E9FC);
    set("highlight", dark ? 0xFF292929 : 0xFFE8F0FF);
    set("picked-ink", dark ? 0xFFFFFFFF : 0xFF193B79);
    set("picked-line", contrast ? ink : dark ? 0xFF454545 : 0xFFBFD3FC);
    set("focus", dark && !contrast ? 0xFF8CB4FF : mark);
    set("button", dark ? 0xFF303030 : SK_ColorWHITE);
    set("button-hover", dark ? 0xFF3A3A3A : 0xFFF6F8FE);
    set("button-pressed", dark ? 0xFF252525 : 0xFFE3E8F2);
    set("button-edge", contrast ? ink : dark ? 0xFF505050 : 0xFFCFD5E0);
    set("action-edge", contrast ? ink : dark ? 0xFF5789F1 : 0xFF1E55CB);
    set("accent", accent);
    set("action", accent);
    set("action-text", onAccent);
    set("action-hover", contrast ? accent : 0xFF306BEA);
    set("action-pressed", contrast ? accent : 0xFF194EC1);
    set("mark", mark);
    set("glyph", dark ? 0xFFBFBFBF : 0xFF545D6F);
    set("inactive-glyph", dark ? 0xFF999999 : 0xFF9098A7);
    theme.SetResource(
        "shadow/dialog-action",
        contrast ? "none"
        : dark   ? "0 1.5 1.3 #88000000"
                 : "0 1.25 1.35 #27132340");
}

/**
 * @brief Use the same geometry on both palettes and retain the desktop focus states.
 * @param theme Palette and metrics for the current appearance.
 * @param appearance Active system or application appearance.
 */
inline void InstallDialogTheme(Theme& theme, WindowAppearance appearance) {
    InstallDesktopTheme(theme, appearance);
    SetDialogColors(theme, appearance);

    /*
     * One light direction for all actions. Relief follows hover and press without moving text.
     */
    theme.SetStyle(
        "DialogButton",
        {
            {         "button-color",         "@color/button"},
            {        "corner-radius",                     "8"},
            {               "height",                    "32"},
            {         "border-width",              "hairline"},
            {   "padding-horizontal",                     "9"},
            {            "font-size",                    "13"},
            {"disabled-border-color",     "@color/field-line"},
            {         "border-color",    "@color/button-edge"},
            {   "hover-border-color",    "@color/button-edge"},
            {               "raised",                  "true"},
            {               "shadow", "@shadow/dialog-action"},
            {     "focus-ring-width",                     "1"},
            {     "hover-background",   "@color/button-hover"},
            {        "pressed-color", "@color/button-pressed"}
    },
        "DesktopButton");
    theme.SetStyle(
        "DialogPrimary",
        {
            {       "font-weight",                   "600"},
            {      "button-color",         "@color/action"},
            {        "text-color",    "@color/action-text"},
            {      "border-color",    "@color/action-edge"},
            {"hover-border-color",    "@color/action-edge"},
            {  "focus-ring-color",    "@color/action-text"},
            {     "pressed-color", "@color/action-pressed"},
            {  "hover-background",   "@color/action-hover"}
    },
        "DialogButton");
    theme.SetStyle(
        "DialogQuiet",
        {
            {    "button-color", "transparent"},
            {   "corner-radius",           "8"},
            {       "font-size",          "13"},
            {  "disabled-color", "transparent"},
            {"focus-ring-width",           "1"}
    },
        "DesktopQuiet");
    theme.SetStyle(
        "DialogIcon",
        {
            {         "icon-size", "17"},
            {             "width", "29"},
            {            "height", "28"},
            {     "corner-radius",  "8"},
            {"padding-horizontal",  "0"},
            {  "padding-vertical",  "0"}
    },
        "DialogQuiet");
    theme.SetStyle(
        "DialogInput",
        {
            {            "height",       "32"},
            {         "font-size",       "13"},
            {        "flex-basis",        "0"},
            {         "flex-grow",        "1"},
            {         "min-width",        "0"},
            {     "corner-radius",        "8"},
            {      "border-width", "hairline"},
            {"padding-horizontal",       "10"}
    },
        "DesktopInput");
    theme.SetStyle(
        "DialogInlineInput",
        {
            {            "height",          "27"},
            {        "background", "transparent"},
            {"padding-horizontal",           "6"},
            {      "border-width",           "0"},
            {     "outline-width",           "0"},
            {     "corner-radius",           "5"}
    },
        "DialogInput");
}

}

#endif
