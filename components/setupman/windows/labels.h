/**
 * @file labels.h
 * @brief Lists customizable Windows captions and their built-in translations.
 */

#ifndef XOS_SETUPMAN_WINDOWS_LABELS_H
#define XOS_SETUPMAN_WINDOWS_LABELS_H

namespace XOS::SetupMan::Detail {

/**
 * @brief Associate one project key with two UTF-8 display templates.
 */
struct LabelTemplate {
    /**
     * @brief INI key, simplified Chinese fallback and English fallback.
     */
    const char* key_;
    const char* chinese_;
    const char* english_;
};

/**
 * @brief Supported labels shared by the packager and Windows wizard.
 */
inline constexpr LabelTemplate kLabels[] = {
    {    "caption","{name} 安装程序",                            "{name} Setup"                   },
    {      "title",                  "安装 {name}",                          "Install {name}"},
    {   "subtitle",
     "版本 {version}   ·   需要 {size} 磁盘空间", "Version {version}   ·   {size} required"  },
    {   "location",                     "安装位置",                        "Install location"},
    {     "browse",                        "浏览…",                                 "Browse…"},
    {    "desktop",             "创建桌面快捷方式",                        "Desktop shortcut"},
    { "start_menu",               "添加到开始菜单",                     "Start menu shortcut"},
    {    "install",                     "立即安装",                                 "Install"},
    { "installing",              "正在安装 {name}",                       "Installing {name}"},
    {   "progress", "正在解压并校验文件，请稍候。",         "Extracting and verifying files…"},
    {   "complete",                     "安装完成",                   "Installation complete"},
    {      "ready",          "{name} 已准备就绪。",                 "{name} is ready to use."},
    {     "launch",                  "打开 {name}",                             "Open {name}"},
    {"pick_folder",                 "选择安装目录",                   "Choose install folder"},
    {     "select",                   "选择此目录",                           "Select folder"},
    {    "failure",                     "安装失败",                     "Installation failed"},
    {      "close",                         "关闭",                                   "Close"},
    {   "minimize",                       "最小化",                                "Minimize"},
    {     "cancel",                         "取消",                                  "Cancel"}
};

}

#endif
