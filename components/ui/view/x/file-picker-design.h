/**
 * @file file-picker-design.h
 * @brief Defines the file picker's layout, color palettes and built-in captions.
 */

#ifndef NXR_UI_VIEW_X_FILE_PICKER_DESIGN_H
#define NXR_UI_VIEW_X_FILE_PICKER_DESIGN_H

#include "view/attr/desktop-theme.h"
#include "view/attr/theme.h"

#include <array>
#include <cstdio>
#include <string_view>
#include <utility>

namespace XOS::UI::Detail {

inline constexpr float kPickerRowHeight = 36;

inline constexpr auto kPickerLayout = R"xml(
<Flex background="@color/stage" width="100%" height="100%" clip-to-outline="true" corner-radius="12">
  <Flex id="titlebar" window-drag="true" background="@color/chrome" height="40" flex-direction="row"
        align-items="center" padding-left="12" padding-right="13">
    <Button id="caption" style="PickerQuiet" enabled="false" text-align="left"
            disabled-text-color="@color/ink" font-size="14" font-weight="600" height="32" icon-size="17" />
    <Flex flex-grow="1" />
    <Button id="close" style="PickerIcon" width="30" height="30" on-click="cancel" />
  </Flex>
  <Element id="titlebar-divider" height="1" background="@color/line" />
  <Flex flex-direction="row" flex-basis="0" flex-grow="1" min-height="0">
    <Flex width="168" flex-shrink="0" background="@color/shell" padding="10" gap="8">
      <ScrollView id="sidebar-scroll" flex-basis="0" flex-grow="1" min-height="0">
        <Flex gap="3">
          <Label id="locations-label" style="PickerSection" text="Locations" margin-top="3" />
          <Button id="recent-toggle" style="PickerPlace" on-click="recent-toggle" />
          <Flex id="recent" gap="2" />
          <Flex id="locations" gap="2" />
          <Flex flex-direction="row" align-items="center" height="26" margin-top="12">
            <Label id="bookmarks-label" style="PickerSection" text="Bookmarks" flex-grow="1" />
            <Button id="bookmark" style="PickerIcon" width="26" height="25" on-click="bookmark" />
          </Flex>
          <Flex id="bookmarks" gap="2" />
        </Flex>
      </ScrollView>
      <Element height="1" background="@color/line" />
      <ScrollView id="volume-scroll" height="64" flex-shrink="0">
        <Flex id="volumes" gap="2" />
      </ScrollView>
    </Flex>
    <Element width="1" background="@color/line" />
    <Flex flex-basis="0" flex-grow="1" min-width="0">
      <Flex flex-direction="row" height="52" padding-horizontal="12" gap="9" align-items="center"
            background="@color/toolbar">
        <Flex flex-direction="row" align-items="center" gap="1" height="32">
          <Button id="back" style="PickerIcon" width="28" on-click="back" />
          <Button id="forward" style="PickerIcon" width="28" on-click="forward" />
          <Element width="1" height="18" margin-horizontal="3" background="@color/line" />
          <Button id="parent" style="PickerIcon" width="28" on-click="parent" />
          <Button id="reload" style="PickerIcon" width="28" on-click="reload" />
        </Flex>
        <Flex id="address" flex-direction="row" flex-basis="0" flex-grow="1" min-width="0" height="33"
              background="@color/field" border-color="@color/field-line" border-width="hairline"
              corner-radius="6" align-items="center" padding-horizontal="4">
          <Flex id="breadcrumbs" flex-direction="row" flex-basis="0" flex-grow="1" min-width="0"
                align-items="center" height="30" clip-to-outline="true" />
          <TextField id="location" flex-basis="0" flex-grow="1" min-width="0" height="29"
                     background="transparent" border-width="0" outline-width="0" corner-radius="4"
                     on-key-command="location" />
          <Button id="edit-path" style="PickerIcon" width="26" height="26" on-click="edit-path" />
        </Flex>
        <Flex id="search-field" flex-direction="row" width="145" height="33" align-items="center" corner-radius="6"
              border-width="hairline" border-color="@color/field-line" background="@color/field">
          <Button id="search-icon" style="PickerIcon" width="26" height="26" on-click="focus-query" />
          <TextField id="query" flex-basis="0" flex-grow="1" min-width="0" height="29"
                     padding-left="0" background="transparent" border-width="0" outline-width="0"
                     corner-radius="4"
                     on-text-changed="query" />
        </Flex>
        <Button id="new-folder" style="PickerButton" height="33" on-click="new-folder" />
      </Flex>
      <Element height="1" background="@color/line" />
      <Flex id="folder-form" flex-direction="row" height="43" padding-horizontal="12" gap="6"
            align-items="center" background="@color/toolbar">
        <TextField id="folder-name" height="32" flex-basis="0" flex-grow="1" min-width="0"
                   on-key-command="create-folder" />
        <Button id="cancel-folder" style="PickerButton" on-click="hide-folder-form" width="72" height="32"/>
        <Button id="create-folder" style="PickerPrimary" on-click="create-folder" width="111" height="32"/>
      </Flex>
      <Flex flex-direction="row" flex-basis="0" flex-grow="1" min-height="0">
        <Flex flex-basis="0" flex-grow="1" min-width="0">
          <Flex id="columns" flex-direction="row" background="@color/panel" height="34">
            <Button id="sort-name" style="PickerColumn" text-align="left" padding-left="19"
                    flex-basis="0" flex-grow="1" min-width="0" on-click="sort-name" />
            <Button id="sort-date" style="PickerColumn" width="129" text-align="left"
                    on-click="sort-date" />
            <Button id="sort-size" style="PickerColumn" width="76" text-align="right"
                    on-click="sort-size" />
          </Flex>
          <Element height="1" background="@color/line" />
          <Flex flex-basis="0" flex-grow="1" min-height="0" padding-top="5" padding-horizontal="8">
            <ListView id="entries" flex-basis="0" flex-grow="1" min-height="0" row-height="36"
                      scrollbar-gutter="stable" scrollbar-track-color="transparent" scrollbar-thumb-color="@color/scroll-thumb"
                      scrollbar-thumb-hover-color="@color/thumb" />
            <Label id="empty" flex-basis="0" flex-grow="1" text-align="center" text-color="@color/muted" />
          </Flex>
          <Element height="1" background="@color/line" />
          <Flex flex-direction="row" height="31" padding-horizontal="18" gap="6" align-items="center">
            <Label id="status" min-width="0" flex-basis="0" flex-grow="1" text-color="@color/muted"
                   font-size="11" />
            <CheckBox id="hidden" font-size="11" on-click="hidden" />
          </Flex>
        </Flex>
        <Element width="1" background="@color/line" />
        <Flex id="preview" width="223" flex-shrink="0" background="@color/panel" padding="13" gap="8">
          <Label id="preview-label" style="PickerSection" padding-left="0" />
          <Label id="preview-empty" text-color="@color/muted" wrap="true" font-size="12" margin-top="5" />
          <ImageView id="thumbnail" width="100%" height="104" object-fit="cover" corner-radius="6"
                     clip-to-outline="true" />
          <Flex id="preview-details" gap="3">
            <Label id="preview-name" font-size="15" font-weight="600" min-width="0" />
            <Label id="preview-kind" font-size="11" text-color="@color/muted" />
            <Element height="1" background="@color/line" margin-vertical="8" />
            <Flex id="preview-dimensions" style="PickerDetail">
              <Label id="dimensions-label" style="PickerMeta" flex-grow="1" />
              <Label id="dimensions-value" style="PickerMetaValue" />
            </Flex>
            <Flex id="preview-size" style="PickerDetail">
              <Label id="size-label" style="PickerMeta" flex-grow="1" />
              <Label id="size-value" style="PickerMetaValue" />
            </Flex>
            <Flex id="preview-modified" style="PickerDetail">
              <Label id="modified-label" style="PickerMeta" flex-grow="1" />
              <Label id="modified-value" style="PickerMetaValue" />
            </Flex>
          </Flex>
        </Flex>
      </Flex>
    </Flex>
  </Flex>
  <Element height="1" background="@color/line" />
  <Flex flex-direction="row" height="56" padding-horizontal="14" gap="11" align-items="center"
        background="@color/chrome">
    <ComboBox id="filter" height="34" width="140" icon-size="15" icon-gap="7" icon-position="leading"
              text-align="left" padding-right="25" />
    <Label id="filename-label" text-color="@color/muted" font-size="12" />
    <TextField id="filename" flex-basis="0" flex-grow="1" min-width="0" height="34"
               on-text-changed="filename" on-key-command="confirm" />
    <Label id="selection-summary" flex-basis="0" flex-grow="1" min-width="0" text-color="@color/muted" />
    <Button id="cancel" style="PickerButton" width="84" height="32" icon-size="14" icon-gap="6" on-click="cancel" />
    <Button id="confirm" style="PickerPrimary" width="112" height="32" icon-size="15" icon-gap="6" on-click="confirm" />
  </Flex>
</Flex>)xml";

inline constexpr auto kPickerPlace = R"(<Button style="PickerPlace" />)";
inline constexpr auto kPickerBreadcrumb =
    R"(<Button style="PickerQuiet" text-align="left" height="27" min-width="0"
               max-width="128" padding-horizontal="5" />)";
inline constexpr auto kPickerSeparator =
    R"(<Button style="PickerIcon" enabled="false" icon-size="11" width="14" flex-shrink="0" height="25" />)";

inline constexpr auto kPickerCaptions =
    std::to_array<std::pair<std::string_view, std::string_view>>({
        {                                    "Open Files",                       "打开文件"},
        {                                     "Open File",                       "打开文件"},
        {                                     "Save File",                       "保存文件"},
        {                                 "Choose Folder",                     "选择文件夹"},
        {                                          "Open",                           "打开"},
        {                                          "Save",                           "保存"},
        {                                 "Choose folder",                     "选择文件夹"},
        {                                        "Cancel",                           "取消"},
        {                                         "Close",                           "关闭"},
        {                                     "Locations",                           "位置"},
        {                                     "Bookmarks",                           "书签"},
        {                                        "Recent",                       "最近使用"},
        {                               "Previous folder",                           "后退"},
        {                                   "Next folder",                           "前进"},
        {                                 "Parent folder",                         "上一级"},
        {                                       "Refresh",                           "刷新"},
        {                                   "Folder path",                     "文件夹路径"},
        {                                 "Edit location",                       "编辑路径"},
        {                            "Search this folder",                   "搜索当前目录"},
        {                                    "New folder",                     "新建文件夹"},
        {                                   "Folder name",                     "文件夹名称"},
        {                                 "Create folder",                     "创建文件夹"},
        {                          "Bookmark this folder",           "添加当前文件夹到书签"},
        {                               "Remove bookmark",                   "移除当前书签"},
        {                                          "Name",                           "名称"},
        {                                      "Modified",                       "修改日期"},
        {                                          "Size",                           "大小"},
        {                                  "Hidden files",                       "隐藏文件"},
        {                                     "File name",                         "文件名"},
        {                                     "File type",                       "文件类型"},
        {                                     "All files",                       "所有文件"},
        {                                 "Allowed files",                       "可选文件"},
        {                                       "Preview",                           "预览"},
        {              "Select a file to see its details",             "选择文件以查看预览"},
        {                                    "Dimensions",                           "尺寸"},
        {                                     "File size",                       "文件大小"},
        {                                        "Folder",                         "文件夹"},
        {                                          "File",                           "文件"},
        {                                        " image",                          " 图像"},
        {                                          "Home",                       "个人目录"},
        {                                       "Desktop",                           "桌面"},
        {                                     "Documents",                           "文档"},
        {                                     "Downloads",                           "下载"},
        {                                    "Filesystem",                       "文件系统"},
        {                          "This folder is empty",                   "此文件夹为空"},
        {            "No items match the current filters",         "没有符合筛选条件的文件"},
        {                     "Could not open the folder",               "无法打开此文件夹"},
        {                               "Reading folder…",                "正在读取文件夹…"},
        {                       "Choose an existing file",             "请选择一个已有文件"},
        {             "Enter a valid file or folder name",   "请输入有效的文件或文件夹名称"},
        {                   "Could not create the folder",                 "无法创建文件夹"},
        {                                       "Replace",                           "替换"},
        { "This file exists. Choose Replace to continue.", "文件已存在。点击「替换」继续。"},
        {"The name does not match the selected file type",       "文件名与所选文件类型不符"},
        {                      "Select one or more files",             "选择一个或多个文件"},
        {                            "Use current folder",                 "使用当前文件夹"},
});

inline constexpr auto kPickerIcons = std::to_array<std::pair<std::string_view, std::string_view>>({
    {         "back",                              "m12 5-7 7 7 7M5 12h15"},
    {      "forward",                              "m12 5 7 7-7 7M19 12H4"},
    {       "parent",                              "m6 11 6-6 6 6M12 5v15"},
    {       "reload",                     "M20 10a8 8 0 1 0-1 7M20 5v5h-5"},
    {   "new-folder",             "M3 6h6l2 2h10v11H3zM12 10v7m-3.5-3.5h7"},
    {      "caption",                "M3 7h7l2 2h9v3M3 7v12h15l3-7H7l-4 7"},
    {        "close",                               "m6 6 12 12M18 6 6 18"},
    {    "edit-path",              "m4 16-.5 4.5L8 20l12-12-4-4ZM14 6l4 4"},
    {  "search-icon", "M16 10a6 6 0 1 1-12 0 6 6 0 0 1 12 0Zm-1.8 4.3 5 5"},
    {"recent-toggle",   "M21 12a9 9 0 1 1-18 0 9 9 0 0 1 18 0ZM12 7v5l3 2"},
    {       "folder",                                "M3 6h6l2 2h10v11H3z"},
    {      "chevron",                                       "m9 5 7 7-7 7"},
    {         "disk",               "M5 5h14l3 9v5H2v-5zM2 14h20m-5 2.5h2"},
    {      "desktop",                       "M4 5h16v11H4zM12 16v4m-4 0h8"},
    {    "documents",            "M6 3h8l4 4v14H6zM14 3v5h4M9 12h6m-6 4h6"},
    {    "downloads",                 "M12 3v12m-4-4 4 4 4-4M4 16v4h16v-4"},
    {         "home",                    "m3 10 9-7 9 7v10H3zM9 20v-7h6v7"},
    {         "plus",                                   "M12 5v14M5 12h14"},
    {        "minus",                                           "M5 12h14"},
    {       "filter",                            "M4 5h16l-6 7v5l-4 2v-7z"},
    {         "save",          "M5 3h12l3 3v15H4V4zM8 3v6h8V3M8 21v-8h8v8"},
    {    "open-file",                "M3 7h7l2 2h9v3M3 7v12h15l3-7H7l-4 7"},
});

/** @brief Serialize an sRGB color as the theme's ARGB token. */
inline std::string PickerColor(SkColor color) {
    std::array<char, 10> hex{};
    if (SkColorGetA(color) == 255) {
        std::snprintf(hex.data(), hex.size(), "#%06X", static_cast<unsigned int>(color & 0xFFFFFF));
    } else {
        std::snprintf(hex.data(), hex.size(), "#%08X", static_cast<unsigned int>(color));
    }
    return hex.data();
}

/** @brief Mix native accent and surface colors to preserve the system selection hue. */
inline SkColor MixPickerColor(SkColor surface, SkColor accent, unsigned weight) {
    const auto mix = [weight](unsigned from, unsigned to) {
        return (from * (100 - weight) + to * weight + 50) / 100;
    };
    return SkColorSetRGB(
        mix(SkColorGetR(surface), SkColorGetR(accent)),
        mix(SkColorGetG(surface), SkColorGetG(accent)),
        mix(SkColorGetB(surface), SkColorGetB(accent)));
}

/** @brief Use system window and content colors when available, with neutral portable fallbacks. */
inline void SetFilePickerColors(Theme& theme, WindowAppearance appearance) {
    UpdateDesktopColors(theme, appearance);
    const auto dark   = appearance.dark_;
    const auto chrome = appearance.window_background_.value_or(dark ? 0xFF252629 : 0xFFF5F6F8);
    const auto stage  = appearance.content_background_.value_or(dark ? 0xFF1E1E20 : SK_ColorWHITE);
    const auto panel  = MixPickerColor(stage, chrome, 54);
    const auto line   = MixPickerColor(
        chrome, dark ? SK_ColorWHITE : SK_ColorBLACK, appearance.increased_contrast_ ? 42 : 11);
    const auto set = [&](const char* name, SkColor color) {
        theme.SetResource(std::string("color/") + name, PickerColor(color));
    };
    set("chrome", chrome);
    set("shell", chrome);
    set("toolbar", chrome);
    set("panel", panel);
    set("stage", stage);
    set("field", dark ? MixPickerColor(chrome, SK_ColorWHITE, 6) : stage);
    set("line", line);
    set("field-line",
        MixPickerColor(
            chrome,
            dark ? SK_ColorWHITE : SK_ColorBLACK,
            appearance.increased_contrast_ ? 48 : 18));
    set("scroll-thumb", dark ? 0x669EA0A7 : 0x66727783);
    set("highlight", MixPickerColor(stage, appearance.accent_, dark ? 30 : 14));
    set("picked-line", MixPickerColor(stage, appearance.accent_, dark ? 54 : 34));
    const auto action = GetDesktopWhiteCaptionFill(appearance.accent_);
    set("action", action);
    set("action-text", SK_ColorWHITE);
    set("action-hover", GetDesktopWhiteCaptionFill(MixPickerColor(action, SK_ColorWHITE, 6)));
    set("action-pressed", MixPickerColor(action, SK_ColorBLACK, 13));
    set("inactive-glyph", dark ? 0xFF767981 : 0xFF88919B);
    theme.SetResource("color/picked-ink", "@color/ink");
    theme.SetResource("color/mark", "@color/muted");
}

/** @brief Define the geometry and text hierarchy shared by the two palettes. */
inline void InstallFilePickerTheme(Theme& theme, WindowAppearance appearance) {
    InstallDesktopTheme(theme, appearance);
    SetFilePickerColors(theme, appearance);
    theme.SetStyle(
        "PickerButton",
        {
            {      "button-color", "@color/field"},
            {     "corner-radius",            "8"},
            {"padding-horizontal",            "9"},
            {         "font-size",           "12"},
            {            "shadow",         "none"},
            {  "hover-background", "@color/hover"}
    },
        "DesktopButton");
    theme.SetStyle(
        "PickerQuiet",
        {
            {    "button-color", "transparent"},
            {   "corner-radius",           "6"},
            {       "font-size",          "12"},
            {  "disabled-color", "transparent"},
            {          "shadow",        "none"},
            {"focus-ring-width",           "1"}
    },
        "DesktopQuiet");
    theme.SetStyle(
        "PickerIcon",
        {
            {         "icon-size", "16"},
            {"padding-horizontal",  "0"},
            {  "padding-vertical",  "0"}
    },
        "PickerQuiet");
    theme.SetStyle(
        "PickerPlace",
        {
            {             "width", "100%"},
            {            "height",   "32"},
            {         "icon-size",   "16"},
            {          "icon-gap",    "9"},
            {        "text-align", "left"},
            {"padding-horizontal",    "8"}
    },
        "PickerQuiet");
    theme.SetStyle(
        "PickerPrimary",
        {
            {       "font-size",                    "12"},
            {     "font-weight",                   "600"},
            {          "shadow",                  "none"},
            {   "corner-radius",                     "8"},
            {   "pressed-color", "@color/action-pressed"},
            {"hover-background",   "@color/action-hover"}
    },
        "DesktopPrimary");
    theme.SetStyle(
        "PickerColumn",
        {
            {         "icon-size",           "13"},
            {          "icon-gap",            "4"},
            {         "font-size",           "11"},
            {        "text-color", "@color/muted"},
            {       "font-weight",          "600"},
            {     "corner-radius",            "0"},
            {"padding-horizontal",            "0"}
    },
        "PickerQuiet");
    theme.SetStyle(
        "PickerSection",
        {
            {   "font-size",           "11"},
            { "font-weight",          "600"},
            {  "text-color", "@color/muted"},
            {"padding-left",            "8"},
            {      "height",           "23"}
    });
    theme.SetStyle(
        "PickerMeta",
        {
            { "font-size",           "11"},
            {"text-color", "@color/muted"}
    });
    theme.SetStyle(
        "PickerMetaValue",
        {
            { "font-size",         "11"},
            {"text-color", "@color/ink"}
    });
    theme.SetStyle(
        "PickerDetail",
        {
            {        "height",     "20"},
            {"flex-direction",    "row"},
            {   "align-items", "center"}
    });
}

}

#endif
