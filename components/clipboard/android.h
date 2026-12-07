/**
 * @file android.h
 * @brief Connects Android's application-owned clipboard service to the portable API.
 */

#ifndef XOS_CLIPBOARD_ANDROID_H
#define XOS_CLIPBOARD_ANDROID_H

#include "clipboard.h"

#include <jni.h>

#include <system_error>

namespace XOS::Clipboard {

/**
 * @brief Install Android ClipboardManager as the active process-wide clipboard backend.
 * @param env JNI environment on the foreground application's UI thread.
 * @param manager Borrowed android.content.ClipboardManager from the application context.
 * @return Success or an error if the native service cannot be retained.
 * @details Android decides when the application may access the clipboard. This adapter
 *          supports plain text and HTML. Pass null through SetHost() to remove it.
 */
[[nodiscard]] std::error_code SetAndroidClipboard(JNIEnv* env, jobject manager);

/**
 * @brief Start a text or HTML drag from the current Android UI gesture.
 * @param env JNI environment on the main Android thread.
 * @param view Borrowed android.view.View receiving the gesture.
 * @param data Portable text or HTML data copied into the native drag item.
 * @param external Allow other applications to receive the item on supported Android versions.
 * @return Success, a format error, or a denied native drag operation.
 */
[[nodiscard]] std::error_code
BeginDrag(JNIEnv* env, jobject view, const Data& data, bool external = true);

/**
 * @brief Read an accepted Android drop on the UI thread.
 * @param env JNI environment on the main Android thread.
 * @param event Borrowed android.view.DragEvent during its ACTION_DROP callback.
 * @param mime Optional text or HTML format to fetch selectively.
 * @return Owned data or a native access or format error.
 */
[[nodiscard]] ReadResult ReadDrop(JNIEnv* env, jobject event, std::string_view mime = {});

}  // namespace XOS::Clipboard

#endif  // XOS_CLIPBOARD_ANDROID_H
