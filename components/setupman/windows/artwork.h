/**
 * @file artwork.h
 * @brief Declares scalable graphics for the Windows installer.
 */

#ifndef XOS_SETUPMAN_WINDOWS_ARTWORK_H
#define XOS_SETUPMAN_WINDOWS_ARTWORK_H

#include "install.h"

#include <windows.h>

namespace XOS::SetupMan::Detail {

/**
 * @brief Paint the compact project editor's field labels and surfaces.
 * @param dc Window drawing context.
 * @param scale Physical pixels per logical unit.
 * @param focus Current input control identifier.
 */
void PaintMaker(HDC dc, float scale, int focus);

/**
 * @brief Paint the wizard background, title, current stage and input frame.
 * @param dc Borrowed window device context.
 * @param scale Physical pixels per layout unit.
 * @param plan Application metadata.
 * @param progress Minus one for configuration, 0 to 99 for installation, 100 for completion.
 * @param focused Whether the destination editor has keyboard focus.
 */
void PaintPage(HDC dc, float scale, const Installation& plan, int progress, bool focused);

/**
 * @brief Draw an owner-drawn command or shortcut toggle.
 * @param item Borrowed button paint request.
 * @param scale Physical pixels per layout unit.
 * @param dark Use the dark palette.
 * @param checked Selected shortcut state, ignored for commands.
 * @param done Display the post-installation action icons.
 */
void PaintButton(const DRAWITEMSTRUCT& item, float scale, bool dark, bool checked, bool done);

/**
 * @brief Control identifiers and client dimensions in logical pixels.
 */
constexpr int kBrowse        = 101;
constexpr int kDesktop       = 102;
constexpr int kMenu          = 103;
constexpr int kInstall       = 104;
constexpr int kCancel        = 105;
constexpr int kMinimize      = 106;
constexpr int kClose         = 107;
constexpr int kWidth         = 560;
constexpr int kInset         = 26;
constexpr int kHeight        = 396 + kInset;
constexpr int kCommandWidth  = 46;
constexpr int kCommandHeight = 32;
constexpr int kHeaderHeight  = 108 + kInset;

/**
 * @brief Project fields, corresponding picker buttons and editor commands.
 */
constexpr int kMakerHeight = 486;
constexpr int kFirstField  = 201;
constexpr int kFirstPicker = 221;
constexpr int kOpen        = 231;
constexpr int kSave        = 232;
constexpr int kInclude     = 233;
constexpr int kTheme       = 234;
constexpr int kGenerate    = 235;

}

#endif
