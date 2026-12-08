/**
 * @file linux.cc
 * @brief Connects the system clipboard to GDK's native X11 and Wayland backends.
 */

#include "../linux-drag.h"
#include "../mime-name.h"
#include "linux-content.h"
#include "native.h"

#include "common/functional/scope-exit.h"

#include <gtk/gtk.h>

#include <memory>
#include <mutex>

namespace XOS::Clipboard {
namespace {

/**
 * @brief Protects the active display identity and reference to the posted clipboard task.
 * @details Workers compare display identity without dereferencing GTK objects.
 */
std::mutex  dispatchMutex;
GdkDisplay* currentDisplay = nullptr;
GSource*    postedTask     = nullptr;

/**
 * @brief Stop accepting work for a closed display and cancel any task still awaiting dispatch.
 * @param display The closing display, or null when the default display has gone away.
 */
void ReleaseDisplay(GdkDisplay* display) noexcept {
    GSource* abandoned = nullptr;
    {
        std::lock_guard lock(dispatchMutex);
        if (!display || currentDisplay == display) {
            currentDisplay = nullptr;
            abandoned      = std::exchange(postedTask, nullptr);
        }
    }
    if (abandoned) {
        // The destroy notifier can complete a request and immediately dispatch the next one.
        g_source_destroy(abandoned);
        g_source_unref(abandoned);
    }
}

/**
 * @brief Return the clipboard of an active host display.
 * @return Borrowed clipboard, or null if the application has no GDK display.
 */
GdkClipboard* CurrentClipboard() noexcept {
    GdkDisplay* display = gdk_display_get_default();
    if (!display || gdk_display_is_closed(display)) {
        ReleaseDisplay(nullptr);
        return nullptr;
    }
    constexpr char kTrackedDisplay[] = "xos-clipboard-tracked-display";
    if (!g_object_get_data(G_OBJECT(display), kTrackedDisplay)) {
        const auto closed =
            +[](GdkDisplay* closing, gboolean, gpointer) { ReleaseDisplay(closing); };
        g_signal_connect(display, "closed", G_CALLBACK(closed), nullptr);
        g_object_set_data(G_OBJECT(display), kTrackedDisplay, display);
    }
    {
        std::lock_guard lock(dispatchMutex);
        currentDisplay = display;
    }
    return gdk_display_get_clipboard(display);
}

/**
 * @brief Open and drain the stream for one native clipboard format.
 * @param clipboard Borrowed active clipboard.
 * @param mime NUL-terminated advertised MIME name.
 * @param data Destination MIME item.
 * @param deadline Shared deadline of the native offer.
 * @return Success or a native I/O, timeout, or size error.
 */
std::error_code ReadFormat(
    GdkClipboard*                         clipboard,
    const char*                           mime,
    Data&                                 data,
    std::chrono::steady_clock::time_point deadline) {
    /**
     * @brief Owns the result published from GDK's stream-open completion.
     */
    struct PendingOpen {
        GMainLoop*    loop_;    ///< Borrowed loop waiting for completion.
        GInputStream* stream_;  ///< Owned result stream or null on failure.
        GError*       error_;   ///< Owned native error or null on success.
    };

    using namespace std::chrono;
    const auto budget = ceil<milliseconds>(deadline - steady_clock::now());
    if (budget <= milliseconds::zero()) {
        return std::make_error_code(std::errc::timed_out);
    }
    GMainContext* context = g_main_context_default();
    g_main_context_push_thread_default(context);
    GMainLoop*    loop    = g_main_loop_new(context, FALSE);
    GCancellable* cancel  = g_cancellable_new();
    GSource*      timeout = g_timeout_source_new(static_cast<guint>(budget.count()));
    g_source_set_callback(
        timeout,
        +[](gpointer opaque) -> gboolean {
            g_cancellable_cancel(G_CANCELLABLE(opaque));
            return G_SOURCE_REMOVE;
        },
        cancel,
        nullptr);
    g_source_attach(timeout, context);

    const char*             types[] = {mime, nullptr};
    PendingOpen             request{loop, nullptr, nullptr};
    const Common::ScopeExit cleanup([&]() noexcept {
        g_source_destroy(timeout);
        g_source_unref(timeout);
        g_object_unref(cancel);
        g_main_loop_unref(loop);
        g_main_context_pop_thread_default(context);
        g_clear_object(&request.stream_);
        g_clear_error(&request.error_);
    });
    gdk_clipboard_read_async(
        clipboard,
        types,
        G_PRIORITY_DEFAULT,
        cancel,
        +[](GObject* source, GAsyncResult* result, gpointer opaque) {
            auto& pending = *static_cast<PendingOpen*>(opaque);
            pending.stream_ =
                gdk_clipboard_read_finish(GDK_CLIPBOARD(source), result, nullptr, &pending.error_);
            g_main_loop_quit(pending.loop_);
        },
        &request);
    g_main_loop_run(loop);
    g_source_destroy(timeout);
    if (!request.stream_) {
        const auto error =
            g_cancellable_is_cancelled(cancel) ? std::errc::timed_out : std::errc::io_error;
        return std::make_error_code(error);
    }
    const std::string_view native(mime);
    return Detail::ReadStream(
        request.stream_, native == "text/plain;charset=utf-8" ? kText : native, data, deadline);
}

}  // namespace

/**
 * @brief Record the active display before accepting clipboard work from workers.
 * @return Success, a missing display, or a wrong-thread error.
 */
std::error_code InitializeGtkClipboard() noexcept {
    if (!Detail::IsGtkThread()) {
        return std::make_error_code(std::errc::operation_not_permitted);
    }
    return CurrentClipboard() ? std::error_code{} : std::make_error_code(std::errc::not_connected);
}

/**
 * @brief Run a GTK clipboard task on the main UI event loop.
 * @param task Clipboard operation with owned inputs and completion.
 * @return Success when the main loop owns the task, or a scheduling error.
 */
std::error_code Detail::DispatchNative(std::function<void()> task) {
    if (IsGtkThread()) {
        task();
        return {};
    }
    // A source runs on the event loop. g_main_context_invoke() can run inline on a worker.
    auto     work   = std::make_unique<std::function<void()>>(std::move(task));
    GSource* source = g_idle_source_new();
    g_source_set_priority(source, G_PRIORITY_DEFAULT);
    g_source_set_callback(
        source,
        +[](gpointer opaque) -> gboolean {
            GSource* executing = nullptr;
            {
                std::lock_guard lock(dispatchMutex);
                executing = std::exchange(postedTask, nullptr);
            }
            if (executing) {
                g_source_unref(executing);
            }
            (*static_cast<std::function<void()>*>(opaque))();
            return G_SOURCE_REMOVE;
        },
        work.release(),
        +[](gpointer opaque) { delete static_cast<std::function<void()>*>(opaque); });
    guint id = 0;
    {
        std::lock_guard lock(dispatchMutex);
        if (currentDisplay) {
            id = g_source_attach(source, g_main_context_default());
            if (id != 0) {
                postedTask = g_source_ref(source);
            }
        }
    }
    g_source_unref(source);
    return id == 0 ? std::make_error_code(std::errc::not_connected) : std::error_code{};
}

/**
 * @brief Read the requested clipboard format or the offered MIME item through GDK.
 * @param requested Optional lowercase MIME format.
 * @return Owned data, a retry if the selection changed, or a native error.
 */
ReadResult Detail::ReadNative(std::string_view requested) {
    if (!IsGtkThread()) {
        return ReadResult::Failure(std::make_error_code(std::errc::operation_not_permitted));
    }
    GMainContext* context = g_main_context_default();
    if (!g_main_context_acquire(context)) {
        return ReadResult::Failure(std::make_error_code(std::errc::device_or_resource_busy));
    }
    const Common::ScopeExit releaseContext(
        [context]() noexcept { g_main_context_release(context); });
    GdkClipboard* clipboard = CurrentClipboard();
    if (!clipboard) {
        return ReadResult::Failure(std::make_error_code(std::errc::not_connected));
    }
    g_object_ref(clipboard);
    const Common::ScopeExit releaseClipboard([clipboard]() noexcept { g_object_unref(clipboard); });
    bool                    changed = false;
    const gulong            signal  = g_signal_connect(
        clipboard,
        "changed",
        G_CALLBACK(+[](GdkClipboard*, gpointer opaque) { *static_cast<bool*>(opaque) = true; }),
        &changed);
    const Common::ScopeExit disconnect(
        [&]() noexcept { g_signal_handler_disconnect(clipboard, signal); });

    GdkContentFormats*      formats = gdk_content_formats_ref(gdk_clipboard_get_formats(clipboard));
    const Common::ScopeExit release([formats]() noexcept { gdk_content_formats_unref(formats); });
    gsize                   count       = 0;
    const char* const*      nativeTypes = gdk_content_formats_get_mime_types(formats, &count);
    const auto              deadline    = std::chrono::steady_clock::now() + kTransferTimeout;
    Data                    data;
    for (gsize i = 0; i < count; ++i) {
        const std::string_view native(nativeTypes[i]);
        const auto             mime = native == "text/plain;charset=utf-8" ? kText : native;
        if ((!requested.empty() && mime != requested) || !IsMimeName(mime) || data.Get(mime)) {
            continue;
        }
        const auto error = ReadFormat(clipboard, nativeTypes[i], data, deadline);
        if (changed) {
            return ReadResult::Failure(
                std::make_error_code(std::errc::resource_unavailable_try_again));
        }
        if (error && (error == std::errc::message_size || error == std::errc::timed_out ||
                      !requested.empty())) {
            return ReadResult::Failure(error);
        }
    }
    return ReadResult::Success(std::move(data));
}

/**
 * @brief Offer a single native content provider to the active display.
 * @param data Borrowed portable clipboard item.
 * @return Success, no active display, or a native publication error.
 */
std::error_code Detail::WriteNative(const Data& data) {
    if (!IsGtkThread()) {
        return std::make_error_code(std::errc::operation_not_permitted);
    }
    GMainContext* context = g_main_context_default();
    if (!g_main_context_acquire(context)) {
        return std::make_error_code(std::errc::device_or_resource_busy);
    }
    const Common::ScopeExit releaseContext(
        [context]() noexcept { g_main_context_release(context); });
    GdkClipboard* clipboard = CurrentClipboard();
    if (!clipboard) {
        return std::make_error_code(std::errc::not_connected);
    }
    GdkContentProvider* provider = Detail::MakeContentProvider(data);
    const bool          written  = gdk_clipboard_set_content(clipboard, provider);
    g_clear_object(&provider);
    return written ? std::error_code{} : std::make_error_code(std::errc::io_error);
}

}  // namespace XOS::Clipboard
