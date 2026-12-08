/**
 * @file gtk-tests.cc
 * @brief Exercises worker dispatch and native reads against an isolated X11 display.
 */

#include <components/clipboard/linux-drag.h>

#include <atomic>
#include <memory>
#include <thread>

namespace {

using namespace XOS::Clipboard;

/**
 * @brief Submit work before a display is bound or after it has closed.
 * @return True if the worker receives not_connected without waiting for a UI loop.
 */
bool RejectWithoutDisplay() {
    const auto   rejected = std::make_shared<std::atomic_bool>(false);
    std::jthread worker([rejected] {
        ReadTextAsync([rejected](TextResult result) {
            *rejected = !result && result.GetError() == std::errc::not_connected;
        });
    });
    worker.join();
    return *rejected;
}

/**
 * @brief Read clipboard text from a worker through the active GTK event loop.
 * @return True when the correct value is delivered to a callback on the UI thread.
 */
bool ReadFromWorker() {
    const auto uiThread = std::this_thread::get_id();
    const auto loop =
        std::shared_ptr<GMainLoop>(g_main_loop_new(nullptr, FALSE), g_main_loop_unref);
    const auto   received = std::make_shared<std::atomic_bool>(false);
    std::jthread worker([uiThread, loop, received] {
        ReadTextAsync([uiThread, loop, received](TextResult result) {
            *received = std::this_thread::get_id() == uiThread && result &&
                        result.GetValue() == "clipboard-x11";
            g_main_loop_quit(loop.get());
        });
    });
    const auto   watchdog = g_timeout_add_seconds(
        10,
        +[](gpointer opaque) -> gboolean {
            g_main_loop_quit(static_cast<GMainLoop*>(opaque));
            return G_SOURCE_CONTINUE;
        },
        loop.get());
    g_main_loop_run(loop.get());
    worker.join();
    g_source_remove(watchdog);
    return *received;
}

/**
 * @brief Close the display while a worker request is accepted but still awaiting the UI loop.
 * @return True if the posted request is canceled and future workers are rejected immediately.
 */
bool CloseWithPendingRequest() {
    const auto   result = std::make_shared<std::atomic_int>(0);
    std::jthread worker([result] {
        ReadTextAsync([result](TextResult response) {
            *result = !response && response.GetError() == std::errc::operation_canceled ? 1 : -1;
        });
    });
    worker.join();
    const bool waiting = *result == 0;
    gdk_display_close(gdk_display_get_default());
    return waiting && *result == 1 && RejectWithoutDisplay();
}

}  // namespace

/**
 * @brief Verify MIME round trips and worker dispatch without modifying a user's clipboard.
 * @return Zero on success. Run this executable using xvfb-run on a fresh display.
 */
int main() {
    if (!RejectWithoutDisplay() || !gtk_init_check() || InitializeGtkClipboard()) {
        return 1;
    }
    Data data;
    if (data.SetText("clipboard-x11") || data.SetHtml("<b>clipboard</b>") || Write(data)) {
        return 2;
    }
    if (!ReadFromWorker()) {
        return 3;
    }
    const auto rich = Read();
    if (!rich || !rich.GetValue().Get(kHtml)) {
        return 4;
    }
    return CloseWithPendingRequest() ? 0 : 5;
}
