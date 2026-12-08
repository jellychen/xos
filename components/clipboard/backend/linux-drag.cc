/**
 * @file linux-drag.cc
 * @brief Connects GTK widget events to native drag offers and bounded drop streams.
 */

#include "../linux-drag.h"
#include "linux-content.h"

#include "common/functional/scope-exit.h"

#include <memory>

namespace XOS::Clipboard {
namespace {

/**
 * @brief Retains the receiver configuration and the details of an outstanding drop.
 */
struct DropRequest {
    /**
     * @brief Application callback retained until pending drops have finished.
     */
    std::shared_ptr<const DropHandler> handler_;

    /**
     * @brief Stable requested MIME name for the native asynchronous operation.
     */
    std::string mime_;

    /**
     * @brief Position and negotiated native action for this individual drop.
     */
    double        x_      = 0;
    double        y_      = 0;
    GdkDragAction action_ = GDK_ACTION_COPY;

    /**
     * @brief Shared open and streaming deadline and the native handles enforcing it.
     */
    std::chrono::steady_clock::time_point deadline_;
    GCancellable*                         cancel_ = nullptr;
    GSource*                              timer_  = nullptr;

    /**
     * @brief Release the timeout and cancellation handles after native completion.
     */
    ~DropRequest() {
        if (timer_) {
            g_source_destroy(timer_);
            g_source_unref(timer_);
        }
        g_clear_object(&cancel_);
    }
};

/**
 * @brief Deliver the requested format after GDK opens the drop stream.
 * @param source Drop object retained by the asynchronous operation.
 * @param result Native stream-open completion.
 * @param opaque Owned DropRequest transferred to this callback.
 */
void DropReady(GObject* source, GAsyncResult* result, gpointer opaque) {
    auto*                              drop = GDK_DROP(source);
    const std::unique_ptr<DropRequest> request(static_cast<DropRequest*>(opaque));
    g_source_destroy(request->timer_);
    GError*                 error  = nullptr;
    const char*             mime   = nullptr;
    GInputStream*           stream = gdk_drop_read_finish(drop, result, &mime, &error);
    const Common::ScopeExit cleanup([&]() noexcept {
        g_clear_object(&stream);
        g_clear_error(&error);
    });
    GdkDragAction           action = static_cast<GdkDragAction>(0);
    if (stream && mime) {
        try {
            Data data;
            if (!Detail::ReadStream(stream, mime, data, request->deadline_) &&
                (*request->handler_)(data, request->x_, request->y_, request->action_)) {
                action = request->action_;
            }
        } catch (...) {
            // Exceptions must not escape past the native event loop.
        }
    }
    gdk_drop_finish(drop, action);
}

/**
 * @brief Negotiate one representation and keep the event loop responsive while reading it.
 * @param target Borrowed native controller with accepted formats.
 * @param drop Borrowed incoming drag offer.
 * @param x Position in the destination widget's local coordinates.
 * @param y Position in the destination widget's local coordinates.
 * @param opaque Pointer to the handler retained by the controller.
 * @return True if the clipboard will complete the drop asynchronously.
 */
gboolean BeginDrop(GtkDropTargetAsync* target, GdkDrop* drop, double x, double y, gpointer opaque) {
    const auto actions = static_cast<GdkDragAction>(
        gtk_drop_target_async_get_actions(target) & gdk_drop_get_actions(drop));
    if (actions == 0) {
        return FALSE;
    }
    gsize       count = 0;
    const auto* accepted =
        gdk_content_formats_get_mime_types(gtk_drop_target_async_get_formats(target), &count);
    GdkContentFormats* offered = gdk_drop_get_formats(drop);
    for (gsize i = 0; i < count; ++i) {
        if (!gdk_content_formats_contain_mime_type(offered, accepted[i])) {
            continue;
        }
        try {
            auto selected = GDK_ACTION_COPY;
            if ((actions & GDK_ACTION_COPY) == 0) {
                selected = (actions & GDK_ACTION_MOVE) ? GDK_ACTION_MOVE : GDK_ACTION_LINK;
            }
            const auto& handler = *static_cast<std::shared_ptr<const DropHandler>*>(opaque);
            auto        request = std::make_unique<DropRequest>();
            request->handler_   = handler;
            request->mime_      = accepted[i];
            request->x_         = x;
            request->y_         = y;
            request->action_    = selected;
            request->deadline_  = std::chrono::steady_clock::now() + Detail::kTransferTimeout;
            request->cancel_    = g_cancellable_new();
            request->timer_     = g_timeout_source_new(static_cast<guint>(
                std::chrono::duration_cast<std::chrono::milliseconds>(Detail::kTransferTimeout)
                    .count()));
            g_source_set_callback(
                request->timer_,
                +[](gpointer cancel) -> gboolean {
                    g_cancellable_cancel(G_CANCELLABLE(cancel));
                    return G_SOURCE_REMOVE;
                },
                request->cancel_,
                nullptr);
            GMainContext* context = g_main_context_default();
            g_source_attach(request->timer_, context);
            g_main_context_push_thread_default(context);
            const Common::ScopeExit restore(
                [context]() noexcept { g_main_context_pop_thread_default(context); });
            const char* mimeTypes[] = {request->mime_.c_str(), nullptr};
            auto*       pending     = request.release();
            gdk_drop_read_async(
                drop, mimeTypes, G_PRIORITY_DEFAULT, pending->cancel_, DropReady, pending);
            return TRUE;
        } catch (...) {
            return FALSE;
        }
    }
    return FALSE;
}

}  // namespace

/**
 * @brief Install a GTK controller that publishes the given representations for outgoing drags.
 * @param widget Borrowed source widget.
 * @param data Borrowed clipboard representations.
 * @param actions Native actions available to the receiving application.
 * @return Borrowed source controller or null if no drag can be offered.
 */
GtkDragSource* RegisterDragSource(GtkWidget* widget, const Data& data, GdkDragAction actions) {
    if (!Detail::IsGtkThread() || !widget || actions == 0 || data.GetRepresentations().empty()) {
        return nullptr;
    }
    GdkContentProvider* content = Detail::MakeContentProvider(data);
    GtkDragSource*      source  = gtk_drag_source_new();
    gtk_drag_source_set_content(source, content);
    g_object_unref(content);
    gtk_drag_source_set_actions(source, actions);
    gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(source));
    return source;
}

/**
 * @brief Install a GTK controller that accepts incoming MIME offers from native applications.
 * @param widget Borrowed destination widget.
 * @param formats Accepted MIME names in preference order.
 * @param handler Application callback moved into the controller.
 * @param actions Native actions permitted by the destination.
 * @return Borrowed target controller or null when the registration cannot be used.
 */
GtkDropTargetAsync* RegisterDropTarget(
    GtkWidget*                        widget,
    std::span<const std::string_view> formats,
    DropHandler                       handler,
    GdkDragAction                     actions) {
    if (!Detail::IsGtkThread() || !widget || !handler || actions == 0 || formats.empty()) {
        return nullptr;
    }
    auto callback = std::make_unique<std::shared_ptr<const DropHandler>>(
        std::make_shared<const DropHandler>(std::move(handler)));
    GdkContentFormatsBuilder* builder = gdk_content_formats_builder_new();
    for (const auto type : formats) {
        const std::string name(type);
        gdk_content_formats_builder_add_mime_type(builder, name.c_str());
    }
    GdkContentFormats*  accepted = gdk_content_formats_builder_free_to_formats(builder);
    GtkDropTargetAsync* target   = gtk_drop_target_async_new(accepted, actions);
    g_signal_connect_data(
        target,
        "drop",
        G_CALLBACK(BeginDrop),
        callback.release(),
        +[](gpointer opaque, GClosure*) {
            delete static_cast<std::shared_ptr<const DropHandler>*>(opaque);
        },
        G_CONNECT_DEFAULT);
    gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(target));
    return target;
}

}  // namespace XOS::Clipboard
