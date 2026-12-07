/**
 * @file native.h
 * @brief Declares operations implemented by the selected system clipboard backend.
 */

#ifndef XOS_CLIPBOARD_BACKEND_NATIVE_H
#define XOS_CLIPBOARD_BACKEND_NATIVE_H

#include "../clipboard.h"

namespace XOS::Clipboard::Detail {

/**
 * @brief Read from the selected system clipboard backend.
 * @param mime Optional requested MIME type.
 * @return Owned data or a system access error.
 */
[[nodiscard]] ReadResult ReadNative(std::string_view mime);

/**
 * @brief Publish an item through the selected system clipboard backend.
 * @param data Borrowed portable representations.
 * @return Success or a system access error.
 */
[[nodiscard]] std::error_code WriteNative(const Data& data);

#if defined(XOS_CLIPBOARD_NATIVE_DISPATCH)
/**
 * @brief Dispatch an operation to the native clipboard thread.
 * @param task Operation to run once, either inline or on the native event loop.
 * @return Success or a scheduling error before executing the task.
 */
[[nodiscard]] std::error_code DispatchNative(std::function<void()> task);
#endif

/**
 * @brief Query whether the application has installed a clipboard host.
 * @return True when both host operations are configured.
 */
[[nodiscard]] bool HasHost() noexcept;

#if defined(XOS_CLIPBOARD_HARMONY)
/**
 * @brief Check whether the compiled HarmonyOS SDK and runtime provide clipboard operations.
 * @return True when native text can be read and written.
 */
[[nodiscard]] bool HasHarmonyBackend() noexcept;
#endif

}  // namespace XOS::Clipboard::Detail

#endif  // XOS_CLIPBOARD_BACKEND_NATIVE_H
