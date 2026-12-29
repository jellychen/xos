/**
 * @file file-picker-design.h
 * @brief Defines the file picker's layout, color palettes and built-in captions.
 */

#ifndef NXR_UI_VIEW_X_FILE_PICKER_DESIGN_H
#define NXR_UI_VIEW_X_FILE_PICKER_DESIGN_H

#include "dialog-theme.h"

#include <array>
#include <string_view>
#include <utility>

namespace XOS::UI::Detail {

inline constexpr float kPickerRowHeight = 32;

inline constexpr auto kPickerLayout = R"xml(
<Flex width="100%" height="100%" clip-to-outline="true" corner-radius="16" flex-direction="row">
  <Flex id="sidebar" width="18.5%" min-width="164" max-width="216" flex-shrink="0"
        background="@color/shell" padding-left="11">
    <Flex id="titlebar" window-drag="true" height="52" flex-direction="row" align-items="center"
          padding-left="8" padding-right="12" gap="8">
      <Flex id="caption-art" width="23" height="23" />
      <Label id="caption" font-size="15" font-weight="600" height="34" min-width="0" flex-shrink="1"/>
    </Flex>
    <ScrollView id="sidebar-scroll" flex-basis="0" flex-grow="1" min-height="0"
                scrollbar-thumb-color="@color/scroll-thumb" scrollbar-track-color="transparent">
      <Flex padding-top="3" padding-right="11" padding-bottom="4">
        <Label id="locations-label" style="PickerSection" />
        <Button id="recent-toggle" style="PickerPlace" on-click="recent-toggle" />
        <Flex id="recent" padding-left="10" />
        <Label id="no-recent" style="PickerMeta" height="24" padding-left="21" />
        <Flex id="locations" />
        <Flex flex-direction="row" align-items="center" margin-top="12">
          <Label id="bookmarks-label" style="PickerSection" flex-grow="1" />
          <Button id="bookmark" style="DialogIcon" width="26" height="26" on-click="bookmark" />
        </Flex>
        <Flex id="bookmarks" />
        <Flex id="volumes-section" margin-top="12">
          <Label id="volumes-label" style="PickerSection" />
          <Flex id="volumes" />
        </Flex>
      </Flex>
    </ScrollView>
    <Element height="1" margin-right="11" background="@color/rule"/>
    <Flex height="59" justify-content="center" padding-right="11">
      <Button id="new-folder" style="DialogButton" icon-size="12" icon-gap="5"
              width="100%" on-click="new-folder" />
    </Flex>
  </Flex>
  <Element width="1" background="@color/sidebar-line"/>
  <Flex flex-basis="0" flex-grow="1" min-width="0" background="@color/stage">
    <Flex id="toolbar" window-drag="true" flex-direction="row" height="52" padding-horizontal="13"
          gap="7" align-items="center">
      <Flex flex-direction="row" align-items="center">
        <Button id="back" style="DialogIcon" on-click="back" />
        <Button id="forward" style="DialogIcon" on-click="forward" />
        <Button id="parent" style="DialogIcon" on-click="parent" />
      </Flex>
      <Flex id="address" min-width="0" flex-basis="0" flex-grow="1" height="31" flex-direction="row"
            corner-radius="9" align-items="center" padding-horizontal="3"
            background="@color/recess" border-color="@color/field-line" border-width="hairline">
        <Flex id="breadcrumbs" flex-direction="row" flex-basis="0" flex-grow="1" min-width="0"
              align-items="center" height="32" clip-to-outline="true" />
        <TextField id="location" style="DialogInlineInput" on-key-command="location" />
        <Button id="edit-path" style="DialogIcon" width="26" height="26" icon-size="15" on-click="edit-path" />
      </Flex>
      <Flex flex-direction="row" align-items="center">
        <Button id="reload" style="DialogIcon" on-click="reload" />
        <Button id="toggle-preview" style="DialogIcon" icon-size="19" on-click="toggle-preview" />
      </Flex>
      <Flex id="search-field" flex-direction="row" width="22%" min-width="130" max-width="228"
            height="31" align-items="center" corner-radius="8" padding-horizontal="4"
            border-width="hairline" border-color="@color/field-line" background="@color/recess">
        <Button id="search-icon" style="DialogIcon" width="28" height="26" on-click="focus-query" />
        <TextField id="query" style="DialogInlineInput" padding-left="0" on-text-changed="query" />
        <Button id="clear-query" style="DialogIcon" width="23" height="24" icon-size="16" on-click="clear-query" />
      </Flex>
      <Button id="close" style="DialogIcon" width="28" height="28" on-click="cancel" />
    </Flex>
    <Flex id="folder-form" flex-direction="row" height="48" padding-horizontal="17" gap="9"
          align-items="center">
      <TextField id="folder-name" style="DialogInput" on-key-command="create-folder" />
      <Button id="cancel-folder" icon="close" icon-size="12" icon-gap="5" style="DialogButton" on-click="hide-folder-form" width="84" />
      <Button id="create-folder" icon="check" icon-size="12" icon-gap="5" style="DialogPrimary" on-click="create-folder" width="118" />
    </Flex>
    <Flex flex-direction="row" flex-basis="0" flex-grow="1" min-height="0">
      <Flex flex-basis="0" flex-grow="1" min-width="0">
        <Flex id="columns" flex-direction="row" height="28" align-items="center">
          <Button id="sort-name" style="PickerColumn" text-align="left" padding-left="23"
                  flex-basis="0" flex-grow="1" min-width="0" on-click="sort-name" />
          <Button id="sort-date" style="PickerColumn" width="122" padding-left="4" text-align="left" on-click="sort-date" />
          <Button id="sort-size" style="PickerColumn" width="69" text-align="right" on-click="sort-size" />
        </Flex>
        <Element height="1" margin-horizontal="18" background="@color/rule" />
        <Flex flex-basis="0" flex-grow="1" min-height="0" padding-top="4" padding-left="11">
          <ListView id="entries" flex-basis="0" flex-grow="1" min-height="0"
                    scrollbar-gutter="stable" scrollbar-track-color="transparent"
                    scrollbar-thumb-color="@color/scroll-thumb" scrollbar-thumb-hover-color="@color/thumb" />
          <Flex id="empty-state" position="absolute" left="11" right="11" top="4" bottom="0"
                align-items="center" justify-content="center" gap="12">
            <Flex id="empty-art" width="74" height="74" />
            <Label id="empty" text-align="center" text-color="@color/muted" font-size="13" />
          </Flex>
        </Flex>
        <Flex flex-direction="row" height="31" padding-horizontal="19" gap="6" align-items="center">
          <Label id="status" min-width="0" flex-basis="0" flex-grow="1" text-color="@color/muted" font-size="12"/>
          <CheckBox id="hidden" text-color="@color/muted" font-size="12" on-click="hidden" />
        </Flex>
      </Flex>
      <Flex id="preview-pane" width="31%" min-width="204" max-width="302" flex-shrink="0" flex-direction="row">
        <Element width="1" background="@color/rule" margin-top="6" margin-bottom="16" />
        <Flex id="preview" min-width="0" flex-basis="0" flex-grow="1" padding-horizontal="16" padding-bottom="9">
          <Label id="preview-label" style="PickerSection" height="28" padding-left="0" />
          <Flex id="preview-art" width="100%" height="120" min-height="36"
                flex-shrink="1" margin-top="6" margin-bottom="10"
                align-items="center" justify-content="center" />
          <Label id="preview-empty" text-color="@color/muted" wrap="true" font-size="13" text-align="center" />
          <Flex id="preview-details" gap="2">
            <Label id="preview-name" font-size="14" text-align="left" font-weight="600"
                   text-overflow="filename" min-width="0" />
            <Label id="preview-kind" font-size="12" text-align="left" text-color="@color/muted" />
            <Element height="1" background="@color/rule" margin-vertical="10" />
            <Flex id="preview-size" style="PickerDetail">
              <Label id="size-label" style="PickerMeta" flex-grow="1" />
              <Label id="size-value" style="PickerMetaValue" />
            </Flex>
            <Flex id="preview-modified" style="PickerDetail">
              <Label id="modified-label" style="PickerMeta" flex-grow="1" />
              <Label id="modified-value" style="PickerMetaValue" />
            </Flex>
            <Flex id="preview-dimensions" style="PickerDetail">
              <Label id="dimensions-label" style="PickerMeta" flex-grow="1" />
              <Label id="dimensions-value" style="PickerMetaValue" />
            </Flex>
          </Flex>
        </Flex>
      </Flex>
    </Flex>
    <Element height="1" background="@color/rule" />
    <Flex flex-direction="row" height="59" padding-horizontal="16" gap="9" align-items="center"
          background="@color/chrome">
      <Label id="filename-label" text-color="@color/muted" font-size="13" />
      <TextField id="filename" style="DialogInput" on-text-changed="filename" on-key-command="confirm" />
      <Label id="selection-summary" flex-basis="0" flex-grow="1" min-width="0" text-color="@color/muted" />
      <ComboBox id="filter" height="32" width="118" icon-size="15" text-align="left"
                corner-radius="9" font-size="13" padding-left="11" padding-right="26"
                border-width="hairline" shadow="none" />
      <Button id="cancel" icon="close" icon-size="12" icon-gap="5" style="DialogButton" width="84" margin-left="3" on-click="cancel" />
      <Button id="confirm" icon="check" icon-size="12" icon-gap="5" style="DialogPrimary" width="100" on-click="confirm" />
    </Flex>
  </Flex>
</Flex>)xml";

inline constexpr auto kPickerPlace = R"(<Button style="PickerPlace" />)";
inline constexpr auto kPickerBreadcrumb =
    R"(<Button style="DialogQuiet" text-align="left" height="29" min-width="0"
               max-width="144" flex-shrink="1" padding-horizontal="5" />)";
inline constexpr auto kPickerSeparator =
    R"(<Button style="DialogIcon" enabled="false" icon-size="11" width="11" flex-shrink="0" height="25" />)";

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
        {                                     "Favorites",                       "常用位置"},
        {                                  "Clear search",                       "清除搜索"},
        {                                  "Show preview",                       "显示预览"},
        {                                  "Hide preview",                       "隐藏预览"},
        {                             "No recent folders",           "暂无最近使用的文件夹"},
        {                               "Pin this folder",                   "收藏此文件夹"},
        {                                        "Search",                           "搜索"},
        {                             "Enter a file name",                     "输入文件名"},
        {                                         "Image",                           "图像"},
        {                                  "Vector image",                       "矢量图像"},
        {                                   "Source code",                         "源代码"},
        {                                       "Archive",                       "压缩文件"},
        {                                      "Document",                           "文稿"},
        {                                         "Audio",                           "音频"},
        {                                         "Video",                           "视频"},
        {                                     "Locations",                           "位置"},
        {                                     "Bookmarks",                         "收藏夹"},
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
        {                                  "Hidden files",                   "显示隐藏文件"},
        {                                     "File name",                         "文件名"},
        {                                     "File type",                       "文件类型"},
        {                                     "All files",                       "所有文件"},
        {                                 "Allowed files",                       "可选文件"},
        {                                       "Preview",                           "预览"},
        {              "Select a file to see its details",             "选择文件以查看详情"},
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
    {          "back",                             "M15 4.5 7.5 12l7.5 7.5"                      },
    {       "forward",                                                    "M9 4.5 16.5 12 9 19.5"},
    {        "parent",                                           "M5.5 11 12 4.5l6.5 6.5M12 5v15"},
    {        "reload",                                "M19.5 9A7.9 7.9 0 1 0 20 14M19.5 3.5V9H14"},
    {"toggle-preview",
     "M5 4h14a3 3 0 0 1 3 3v10a3 3 0 0 1-3 3H5a3 3 0 0 1-3-3V7a3 3 0 0 1 3-3ZM14.5 4v16"         },
    {    "new-folder",
     "M2 9V6a2 2 0 0 1 2-2h5l2.5 3H20a2 2 0 0 1 2 2v9a2 2 0 0 1-2 2H4a2 2 0 0 1-2-2V9Zm10 "
     "2v6m-3-3h6"                                                                                },
    {         "close",                                                     "m6 6 12 12M18 6 6 18"},
    {     "edit-path",  "m4 16-1 5 5-1 13-13a1 1 0 0 0 0-1.5L18.5 3A1 1 0 0 0 17 3ZM14.5 5.5l4 4"},
    {   "search-icon",                "M17.25 10.25a7 7 0 1 1-14 0 7 7 0 0 1 14 0ZM15.5 15.5l5 5"},
    {   "clear-query",                  "M21 12a9 9 0 1 1-18 0 9 9 0 0 1 18 0Zm-12-3 6 6m0-6-6 6"},
    { "recent-toggle",                 "M21 12a9 9 0 1 1-18 0 9 9 0 0 1 18 0ZM12 6.8v5.4l3.6 2.1"},
    {        "folder",
     "M2 6.5A2.5 2.5 0 0 1 4.5 4H9l2.5 2.7h8A2.5 2.5 0 0 1 22 9.2v8.3a2.5 2.5 0 0 1-2.5 "
     "2.5h-15A2.5 2.5 0 0 1 2 17.5ZM2 9.8h20"                                                    },
    {       "chevron",                                                             "m9 5 7 7-7 7"},
    {          "disk",
     "M2 14.5 5 5.7A2 2 0 0 1 7 4.3h10a2 2 0 0 1 2 1.4l3 8.8M4.5 13h15a2.5 2.5 0 0 1 2.5 2.5v2a2.5 "
     "2.5 0 0 1-2.5 2.5h-15A2.5 2.5 0 0 1 2 17.5v-2A2.5 2.5 0 0 1 4.5 13ZM17 16.5h1.4"           },
    {       "desktop",
     "M4.5 4h15A2.5 2.5 0 0 1 22 6.5V14a2.5 2.5 0 0 1-2.5 2.5h-15A2.5 2.5 0 0 1 2 14V6.5A2.5 2.5 0 "
     "0 1 4.5 4ZM12 17v3m-4 0h8"                                                                 },
    {     "documents",
     "M7 2.5h6.5l5.5 5.6v11.4a2 2 0 0 1-2 2H7a2 2 0 0 1-2-2v-15a2 2 0 0 1 2-2ZM13 3v4a1.5 1.5 0 0 "
     "0 1.5 1.5h4M9 13h6m-6 4h4"                                                                 },
    {     "downloads",  "M21 12a9 9 0 1 1-18 0 9 9 0 0 1 18 0ZM12 7.3v9m-3.6-3.5 3.6 3.6 3.6-3.6"},
    {          "home",
     "m2 11 9-8a1.5 1.5 0 0 1 2 0l9 8M5 9v10a1.5 1.5 0 0 0 1.5 1.5H10v-6h4v6h3.5A1.5 1.5 0 0 0 19 "
     "19V9"                                                                                      },
    {          "star", "m12 2.7 3 6 6.5 1-4.8 4.7 1.1 6.6-5.8-3.1-5.8 3.1 1.1-6.6-4.8-4.7 6.5-1Z"},
    {          "plus",                                                         "M12 5v14M5 12h14"},
    {         "minus",                                                                 "M5 12h14"}
});

/**
 * @brief Add navigation and file metadata styles to the shared picker controls.
 * @param theme Palette and metrics for the current appearance.
 * @param appearance Active system or application appearance.
 */
inline void InstallFilePickerTheme(Theme& theme, WindowAppearance appearance) {
    InstallDialogTheme(theme, appearance);
    theme.SetStyle(
        "PickerPlace",
        {
            {             "width", "100%"},
            {            "height",   "30"},
            {         "icon-size",   "17"},
            {          "icon-gap",    "8"},
            {        "text-align", "left"},
            {"padding-horizontal",   "10"},
            {     "corner-radius",    "8"}
    },
        "DialogQuiet");
    theme.SetStyle(
        "PickerColumn",
        {
            {         "icon-size",           "12"},
            {          "icon-gap",            "4"},
            {     "icon-position",     "trailing"},
            {         "font-size",           "12"},
            {        "text-color", "@color/muted"},
            {       "font-weight",          "500"},
            {     "corner-radius",            "6"},
            {"padding-horizontal",            "0"},
            {            "height",           "28"}
    },
        "DialogQuiet");
    theme.SetStyle(
        "PickerSection",
        {
            {   "font-size",           "12"},
            { "font-weight",          "600"},
            {  "text-color", "@color/muted"},
            {"padding-left",           "10"},
            {      "height",           "24"}
    });
    theme.SetStyle(
        "PickerMeta",
        {
            { "font-size",           "12"},
            {"text-color", "@color/muted"}
    });
    theme.SetStyle(
        "PickerMetaValue",
        {
            { "font-size",         "12"},
            {"text-color", "@color/ink"}
    });
    theme.SetStyle(
        "PickerDetail",
        {
            {        "height",     "22"},
            {"flex-direction",    "row"},
            {   "align-items", "center"}
    });
}

}

#endif
