/**
 * @file wpe-input-context.h
 * @brief Connects the system input method to editable WPE content.
 */

#ifndef NXR_UI_PLATFORM_BACKEND_LINUX_WPE_INPUT_CONTEXT_H
#define NXR_UI_PLATFORM_BACKEND_LINUX_WPE_INPUT_CONTEXT_H

#if defined(NXR_UI_WPE)
#include "platform/text-input-state.h"

#include <wpe/webkit.h>

#include <functional>

namespace XOS::UI::Detail {

/**
 * @brief Install a WebKit input context on the browser's owning thread.
 * @param browser Live browser that will also retain the context.
 * @return Owned reference to the installed input context.
 */
[[nodiscard]] WebKitInputMethodContext* CreateWpeInputContext(WebKitWebView* browser);

/**
 * @brief Supply a callback when WPE updates the caret or editing context.
 * @param context Context created by CreateWpeInputContext.
 * @param observer Optional callback on the browser's owning thread.
 */
void ObserveWpeInput(WebKitInputMethodContext* context, std::function<void()> observer);

/**
 * @brief Read the latest input context supplied by the focused page editor.
 * @param context Context created by CreateWpeInputContext.
 * @param query Required subset of the cached editing information.
 * @return Owned snapshot with private field contents withheld.
 */
[[nodiscard]] TextInputState QueryWpeInput(WebKitInputMethodContext* context, TextInputQuery query);

/**
 * @brief Send an edit from the system input method through WebKit's editor.
 * @param context Context created by CreateWpeInputContext.
 * @param event Portable edit in UTF-16 code units.
 * @return True when WebKit received the edit.
 */
bool ApplyWpeInput(WebKitInputMethodContext* context, const TextInputEvent& event);

/**
 * @brief Discard any unfinished composition.
 * @param context Context created by CreateWpeInputContext.
 */
void CancelWpeInput(WebKitInputMethodContext* context) noexcept;

}
#endif

#endif
