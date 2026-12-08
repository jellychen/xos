/**
 * @file linux-content.cc
 * @brief Translates clipboard representations to and from the GDK platform runtime.
 */

#include "linux-content.h"

#include "common/functional/scope-exit.h"

#include <array>

#if defined(__linux__)
#include <sys/syscall.h>
#include <unistd.h>
#elif defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__) || defined(__DragonFly__)
#include <pthread.h>
#if __has_include(<pthread_np.h>)
#include <pthread_np.h>
#endif
#endif

namespace XOS::Clipboard::Detail {

/**
 * @brief Check the platform UI thread, including during GTK application startup.
 * @return True on the process main thread or an owning GTK callback on other targets.
 */
bool IsGtkThread() noexcept {
#if defined(__linux__)
    return syscall(SYS_gettid) == getpid();
#elif defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__) || defined(__DragonFly__)
    return pthread_main_np() == 1;
#else
    return g_main_context_is_owner(g_main_context_default()) != FALSE;
#endif
}

/**
 * @brief Publish a combined provider for all representations of the item.
 * @param data Borrowed portable item.
 * @return New provider referenced by the caller, or null if empty.
 */
GdkContentProvider* MakeContentProvider(const Data& data) {
    std::array<GdkContentProvider*, Data::kMaxFormats> providers{};
    std::size_t                                        count = 0;
    for (const auto& [mime, bytes] : data.GetRepresentations()) {
        GBytes* payload    = g_bytes_new(bytes.data(), bytes.size());
        providers[count++] = gdk_content_provider_new_for_bytes(mime.c_str(), payload);
        g_bytes_unref(payload);
    }
    if (count <= 1) {
        return providers[0];
    }
    return gdk_content_provider_new_union(providers.data(), count);
}

/**
 * @brief Read from a native pipe in bounded asynchronous chunks.
 * @param stream Borrowed native content stream.
 * @param mime Format associated with the byte stream.
 * @param data Owned destination clipboard item.
 * @param deadline Shared deadline of the native offer.
 * @return Success or a size, cancellation, or stream error.
 */
std::error_code ReadStream(
    GInputStream*                         stream,
    std::string_view                      mime,
    Data&                                 data,
    std::chrono::steady_clock::time_point deadline) {
    /**
     * @brief One outstanding stream read and the loop waiting for its completion.
     */
    struct PendingRead {
        GMainLoop* loop_;   ///< Borrowed event loop.
        GError*    error_;  ///< Owned completion error, if any.
        gssize     count_;  ///< Bytes transferred by GIO.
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
    const Common::ScopeExit cleanup([&]() noexcept {
        g_source_destroy(timeout);
        g_source_unref(timeout);
        g_object_unref(cancel);
        g_main_loop_unref(loop);
        g_main_context_pop_thread_default(context);
    });

    std::array<std::byte, 64 * 1024> chunk;
    std::vector<std::byte>           bytes;
    for (;;) {
        PendingRead request{loop, nullptr, -1};
        g_input_stream_read_async(
            stream,
            chunk.data(),
            chunk.size(),
            G_PRIORITY_DEFAULT,
            cancel,
            +[](GObject* source, GAsyncResult* result, gpointer opaque) {
                auto& pending = *static_cast<PendingRead*>(opaque);
                pending.count_ =
                    g_input_stream_read_finish(G_INPUT_STREAM(source), result, &pending.error_);
                g_main_loop_quit(pending.loop_);
            },
            &request);
        g_main_loop_run(loop);
        if (request.count_ < 0) {
            const bool timedOut = g_cancellable_is_cancelled(cancel);
            g_clear_error(&request.error_);
            return std::make_error_code(timedOut ? std::errc::timed_out : std::errc::io_error);
        }
        if (request.count_ == 0) {
            return data.SetOwned(mime, std::move(bytes));
        }
        const auto count = static_cast<std::size_t>(request.count_);
        if (count > Data::kMaxBytes - bytes.size()) {
            return std::make_error_code(std::errc::message_size);
        }
        bytes.insert(bytes.end(), chunk.begin(), chunk.begin() + request.count_);
    }
}

}  // namespace XOS::Clipboard::Detail
