/**
 * @file views.h
 * @brief Exposes the standard Yoga and Skia desktop components.
 */

#ifndef NXR_UI_VIEW_VIEWS_H
#define NXR_UI_VIEW_VIEWS_H

#include "animation/animate.h"
#include "animation/timeline.h"
#include "model/bindings.h"
#include "model/command-history.h"
#include "model/data-model.h"
#include "model/drag-drop.h"
#include "system-support.h"
#if !defined(XOS_UI_DISABLE_VIEW_TOOL_BAR) || !defined(XOS_UI_DISABLE_VIEW_MENU_BAR)
#include "controller/basic/command-bar.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SEGMENTED_CONTROL)
#include "controller/basic/segmented-control.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_BREADCRUMB)
#include "controller/basic/breadcrumb.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TOAST)
#include "x/toast.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_NOTIFICATION)
#include "x/notification.h"
#endif
#include "base/hairline.h"
#include "controller/container/sliding-pane.h"
#if !defined(XOS_UI_DISABLE_VIEW_CAROUSEL)
#include "controller/container/carousel.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_CHARTS)
#include "controller/ext/charts/charts.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_FILE_PICKER)
#include "x/file-picker-window.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_ALERT)
#include "x/alert.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_DIALOG)
#include "x/dialog.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_MENU_WINDOW)
#include "x/menu-window.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_POPUP)
#include "x/popup.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SCROLL_VIEW)
#include "controller/container/scroll-view.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SPLIT_PANE)
#include "controller/container/split-pane.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SPLIT_VIEW)
#include "controller/container/split-view.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_STACKED_VIEW)
#include "controller/container/stacked-view.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TAB_PAGE)
#include "controller/container/tab-page.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TAB_VIEW)
#include "controller/container/tab-view.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_GRID_VIEW)
#include "controller/container/grid-view.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_LIST_VIEW)
#include "controller/container/list-view.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TABLE_VIEW)
#include "controller/container/table-view.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
#include "controller/container/tree-table-view.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TREE_VIEW)
#include "controller/container/tree-view.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_ACTIVITY_INDICATOR)
#include "controller/basic/activity-indicator.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_BUTTON)
#include "controller/basic/button.h"
#include "x/window-controls.h"
#endif
#if defined(XOS_UI_HAS_NERION)
#include "controller/ext/nerion-view.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_CANVAS)
#include "controller/basic/canvas.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_CANVAS_BOARD)
#include "controller/basic/canvas-board.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_CHECK_BOX)
#include "controller/basic/check-box.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_COMBO_BOX)
#include "controller/basic/combo-box.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_DIVIDER)
#include "controller/basic/divider.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_DOUBLE_SPIN_BOX)
#include "controller/basic/double-spin-box.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_GIF)
#include "controller/basic/gif.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_IMAGE)
#include "controller/basic/image.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_LABEL)
#include "controller/basic/label.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_PROGRESS_BAR)
#include "controller/basic/progress-bar.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_RADIO_BUTTON)
#include "controller/basic/radio-button.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SCROLL_BAR)
#include "controller/basic/scroll-bar.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SLIDER)
#include "controller/basic/slider.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SPIN_BOX)
#include "controller/basic/spin-box.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SVG)
#include "controller/basic/svg.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SWITCH)
#include "controller/basic/switch.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TEXT_FIELD)
#include "controller/basic/text-field.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_CALENDAR)
#include "controller/ext/calendar.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_CONSOLE)
#include "controller/ext/console.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_DATE_PICKER)
#include "controller/ext/date-picker.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_LOTTIE)
#include "controller/ext/lottie.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_MARKDOWN_EDITOR)
#include "controller/ext/markdown-editor.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_MARKDOWN_VIEW)
#include "controller/ext/markdown-view.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_MESSAGE_BOX)
#include "x/message-box.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_COLOR_PICKER)
#include "x/color-picker-window.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_RICH_EDITOR)
#include "controller/ext/rich-editor.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_RICH_TEXT)
#include "controller/ext/rich-text.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SUBLIME_EDITOR)
#include "controller/ext/sublime-editor.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_VIDEO_VIEW)
#include "view/controller/basic/video-view.h"
#endif
#if !defined(XOS_UI_DISABLE_VIEW_WEB_VIEW)
#include "controller/ext/web.h"
#endif
#include "attr/theme.h"
#include "attr/theme-package.h"
#include "attr/theme-session.h"
#include "base/element-group.h"
#include "base/event.h"
#include "base/element-host.h"
#include "base/element.h"

#endif
