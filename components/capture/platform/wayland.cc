/**
 * @file wayland.cc
 * @brief Wayland capture via the XDG ScreenCast portal and its authorized PipeWire stream.
 */

#include "../backend.h"

#if defined(NXR_CAPTURE_HAS_WAYLAND)
#include <gio/gio.h>
#include <gio/gunixfdlist.h>
#include <gst/app/gstappsink.h>
#include <gst/video/video.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#endif

namespace XOS::Capture::Detail {
namespace {

using OpenResult = Result<std::unique_ptr<Stream>>;

#if defined(NXR_CAPTURE_HAS_WAYLAND)
constexpr auto kPortal = "org.freedesktop.portal.Desktop";
constexpr auto kPath = "/org/freedesktop/portal/desktop";
constexpr auto kCast = "org.freedesktop.portal.ScreenCast";
constexpr auto kRequest = "org.freedesktop.portal.Request";
constexpr auto kSession = "org.freedesktop.portal.Session";
constexpr guint32 kMonitor = 1;
constexpr guint32 kWindow = 2;
using Variant = std::unique_ptr<GVariant, decltype(&g_variant_unref)>;

struct PortalResponse {
    std::string path_;
    GMainLoop* loop_;
    const OpenControl& control_;
    GVariant* value_ = nullptr;
    guint32 code_ = 2;
};

std::string Token() {
    const std::unique_ptr<gchar, decltype(&g_free)> uuid(g_uuid_string_random(), g_free);
    auto token = std::string("nxr_") + uuid.get();
    std::replace(token.begin(), token.end(), '-', '_');
    return token;
}

Error PortalError(GError* error, const char* fallback) {
    const std::unique_ptr<gchar, decltype(&g_free)> remote(error ? g_dbus_error_get_remote_error(error) : nullptr, g_free);
    auto kind = ErrorCode::UNAVAILABLE;
    if (g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD) ||
        g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_SERVICE_UNKNOWN) ||
        g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_INTERFACE) ||
        g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_PROPERTY) ||
        g_strcmp0(remote.get(), "org.freedesktop.portal.Error.NotSupported") == 0) {
        kind = ErrorCode::UNSUPPORTED;
    } else if (g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_ACCESS_DENIED) ||
        g_strcmp0(remote.get(), "org.freedesktop.portal.Error.NotAllowed") == 0) {
        kind = ErrorCode::PERMISSION_DENIED;
    } else if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT) ||
        g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_NO_REPLY)) {
        kind = ErrorCode::TIMEOUT;
    }
    Error result{kind, error ? error->message : fallback};
    g_clear_error(&error);
    return result;
}

int CallTimeout(const OpenControl& control) {
    const auto left = std::chrono::ceil<std::chrono::milliseconds>(control.deadline_ - Clock::now());
    return static_cast<int>(std::clamp<std::int64_t>(left.count(), 1, 5000));
}

void ClosePortalObject(GDBusConnection* connection, const char* path, const char* type) {
    g_dbus_connection_call(connection, kPortal, path, type, "Close", nullptr, nullptr,
        G_DBUS_CALL_FLAGS_NONE, 2000, nullptr, nullptr, nullptr);
}

Result<Variant> Request(GDBusConnection* connection, GMainContext* context,
    const char* method, GVariant* parameters, const OpenControl& control) {
    const Variant args(g_variant_ref_sink(parameters), g_variant_unref);
    if (auto error = control.Interruption()) {
        return Result<Variant>::Failure(std::move(*error));
    }
    // The portal's handle token identifies the request before its method reply arrives.
    const Variant dictionary(g_variant_get_child_value(args.get(), g_variant_n_children(args.get()) - 1), g_variant_unref);
    const gchar* token = nullptr;
    g_variant_lookup(dictionary.get(), "handle_token", "&s", &token);
    std::string expected;
    if (const auto* sender = g_dbus_connection_get_unique_name(connection); sender && *sender == ':' && token) {
        std::string owner(sender + 1);
        std::replace(owner.begin(), owner.end(), '.', '_');
        expected = std::string(kPath) + "/request/" + owner + "/" + token;
    }
    std::unique_ptr<GMainLoop, decltype(&g_main_loop_unref)> loop(g_main_loop_new(context, false), g_main_loop_unref);
    PortalResponse response{expected, loop.get(), control};
    const auto subscribed = g_dbus_connection_signal_subscribe(connection, kPortal, kRequest,
        "Response", nullptr, nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
        [](GDBusConnection*, const gchar*, const gchar* object, const gchar*, const gchar*,
            GVariant* message, gpointer data) {
            auto& current = *static_cast<PortalResponse*>(data);
            if (current.path_ == object && !current.value_ && g_variant_is_of_type(message, G_VARIANT_TYPE("(ua{sv})"))) {
                g_variant_get(message, "(u@a{sv})", &current.code_, &current.value_);
                g_main_loop_quit(current.loop_);
            }
        }, &response, nullptr);
    GError* error = nullptr;
    Variant call(g_dbus_connection_call_sync(connection, kPortal, kPath, kCast, method, args.get(),
        G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NONE, CallTimeout(control), nullptr, &error), g_variant_unref);
    if (!call) {
        g_dbus_connection_signal_unsubscribe(connection, subscribed);
        auto failure = PortalError(error, "Could not request Wayland capture");
        auto interruption = control.Interruption();
        if (!expected.empty() && (interruption || failure.code_ == ErrorCode::TIMEOUT)) {
            ClosePortalObject(connection, expected.c_str(), kRequest);
        }
        if (interruption) {
            return Result<Variant>::Failure(std::move(*interruption));
        }
        return Result<Variant>::Failure(std::move(failure));
    }
    const gchar* path = nullptr;
    g_variant_get(call.get(), "(&o)", &path);
    response.path_ = path;
    std::unique_ptr<GSource, decltype(&g_source_unref)> timeout(g_timeout_source_new(25), g_source_unref);
    g_source_set_callback(timeout.get(), [](gpointer data) -> gboolean {
        auto& response = *static_cast<PortalResponse*>(data);
        if (!response.control_.Interruption()) {
            return G_SOURCE_CONTINUE;
        }
        g_main_loop_quit(response.loop_);
        return G_SOURCE_REMOVE;
    }, &response, nullptr);
    g_source_attach(timeout.get(), context);
    g_main_loop_run(loop.get());
    g_source_destroy(timeout.get());
    g_dbus_connection_signal_unsubscribe(connection, subscribed);
    Variant value(response.value_, g_variant_unref);
    if (!value) {
        ClosePortalObject(connection, path, kRequest);
    }
    // A successful CreateSession reply owns a session that the caller must close.
    if (!value || response.code_ != 0) {
        if (auto interruption = control.Interruption()) {
            return Result<Variant>::Failure(std::move(*interruption));
        }
    }
    if (!value) {
        return Result<Variant>::Failure({ErrorCode::TIMEOUT, "The Wayland capture picker did not respond"});
    }
    if (response.code_ != 0) {
        return Result<Variant>::Failure({response.code_ == 1 ? ErrorCode::PERMISSION_DENIED : ErrorCode::UNAVAILABLE,
            "The Wayland capture request did not succeed"});
    }
    return Result<Variant>::Success(std::move(value));
}

using GstSampleRef = std::unique_ptr<GstSample, decltype(&gst_sample_unref)>;

Result<GstSampleRef> PullSample(GstElement* pipeline, GstAppSink* sink,
    Clock::time_point deadline, const char* label) {
    const auto now = Clock::now();
    const auto left = deadline > now ? deadline - now : Clock::duration::zero();
    const auto timeout = std::chrono::duration_cast<std::chrono::nanoseconds>(left).count();
    GstSampleRef sample(gst_app_sink_try_pull_sample(sink, static_cast<GstClockTime>(timeout)), gst_sample_unref);
    GstBus* bus = gst_element_get_bus(pipeline);
    GstMessage* failure = gst_bus_pop_filtered(bus, static_cast<GstMessageType>(GST_MESSAGE_ERROR | GST_MESSAGE_EOS));
    gst_object_unref(bus);
    if (failure && GST_MESSAGE_TYPE(failure) == GST_MESSAGE_ERROR) {
        GError* error = nullptr;
        gst_message_parse_error(failure, &error, nullptr);
        const std::string message = error ? error->message : "stream failed";
        g_clear_error(&error);
        gst_message_unref(failure);
        return Result<GstSampleRef>::Failure({ErrorCode::UNAVAILABLE, std::string(label) + ": " + message});
    }
    if (failure) {
        gst_message_unref(failure);
        return Result<GstSampleRef>::Failure({ErrorCode::UNAVAILABLE, std::string(label) + " ended"});
    }
    if (sample) {
        return Result<GstSampleRef>::Success(std::move(sample));
    }
    return Result<GstSampleRef>::Failure({ErrorCode::TIMEOUT, std::string(label) + " produced no sample before the deadline"});
}

class WaylandStream final : public Stream {
public:
    ~WaylandStream() override {
        if (pipeline_) {
            gst_element_set_state(pipeline_, GST_STATE_NULL);
            gst_object_unref(pipeline_);
        }
        if (fd_ >= 0) {
            close(fd_);
        }
        if (connection_) {
            if (closed_subscription_) {
                g_dbus_connection_signal_unsubscribe(connection_, closed_subscription_);
            }
            if (owner_subscription_) {
                g_dbus_connection_signal_unsubscribe(connection_, owner_subscription_);
            }
            if (!session_.empty() && !session_closed_) {
                ClosePortalObject(connection_, session_.c_str(), kSession);
            }
            g_dbus_connection_close_sync(connection_, nullptr, nullptr);
            g_object_unref(connection_);
        }
    }

    Result<void> Start(const Options& options, const OpenControl& control) {
        if (!options.id_.empty()) {
            return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT, "Select a Wayland monitor or window through the system picker with an empty ID"});
        }
        GError* error = nullptr;
        if (!gst_init_check(nullptr, nullptr, &error)) {
            return Result<void>::Failure(PortalError(error, "Could not initialize GStreamer"));
        }
        pipeline_ = gst_pipeline_new(nullptr);
        GstElement* source = gst_element_factory_make("pipewiresrc", nullptr);
        GstElement* converter = gst_element_factory_make("videoconvert", nullptr);
        GstElement* sink = gst_element_factory_make("appsink", nullptr);
        if (!pipeline_ || !source || !converter || !sink) {
            for (auto* element : {source, converter, sink}) {
                if (element) {
                    gst_object_unref(element);
                }
            }
            return Result<void>::Failure({ErrorCode::UNSUPPORTED, "The GStreamer PipeWire or video plugin is not installed"});
        }
        gst_bin_add_many(GST_BIN(pipeline_), source, converter, sink, nullptr);
        sink_ = GST_APP_SINK(sink);
        GstCaps* caps = gst_caps_new_simple("video/x-raw", "format", G_TYPE_STRING, "BGRA", nullptr);
        gst_app_sink_set_caps(sink_, caps);
        gst_caps_unref(caps);
        g_object_set(sink, "sync", FALSE, "async", FALSE, "max-buffers", 1U, "drop", TRUE, "wait-on-eos", FALSE, nullptr);
        if (!gst_element_link_many(source, converter, sink, nullptr)) {
            return Result<void>::Failure({ErrorCode::IO_ERROR, "Could not link the capture pipeline"});
        }

        context_.reset(g_main_context_new());
        g_main_context_push_thread_default(context_.get());
        const std::unique_ptr<GMainContext, decltype(&g_main_context_pop_thread_default)> pushed(context_.get(), g_main_context_pop_thread_default);
        const std::unique_ptr<gchar, decltype(&g_free)> address(
            g_dbus_address_get_for_bus_sync(G_BUS_TYPE_SESSION, nullptr, &error), g_free);
        if (!address) {
            return Result<void>::Failure(PortalError(error, "No Wayland portal session bus"));
        }
        // Each grant has its own peer so the portal can clean it up on disconnect.
        const auto flags = static_cast<GDBusConnectionFlags>(
            G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION);
        connection_ = g_dbus_connection_new_for_address_sync(address.get(), flags, nullptr, nullptr, &error);
        if (!connection_) {
            return Result<void>::Failure(PortalError(error, "No Wayland portal session bus"));
        }
        owner_subscription_ = g_dbus_connection_signal_subscribe(connection_, "org.freedesktop.DBus", "org.freedesktop.DBus",
            "NameOwnerChanged", "/org/freedesktop/DBus", kPortal, G_DBUS_SIGNAL_FLAGS_NONE,
            [](GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar*, GVariant* message, gpointer data) {
                const gchar* name = nullptr;
                const gchar* previous = nullptr;
                const gchar* current = nullptr;
                g_variant_get(message, "(&s&s&s)", &name, &previous, &current);
                if (*previous && g_strcmp0(previous, current) != 0) {
                    static_cast<WaylandStream*>(data)->session_closed_ = true;
                }
            }, this, nullptr);
        const guint32 sourceType = options.source_ == Source::WINDOW ? kWindow : kMonitor;
        Variant properties(g_dbus_connection_call_sync(connection_, kPortal, kPath,
            "org.freedesktop.DBus.Properties", "Get", g_variant_new("(ss)", kCast, "AvailableSourceTypes"),
            G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, CallTimeout(control), nullptr, &error), g_variant_unref);
        if (!properties) {
            return Result<void>::Failure(PortalError(error, "The Wayland ScreenCast portal is unavailable"));
        }
        GVariant* sourceTypes = nullptr;
        g_variant_get(properties.get(), "(v)", &sourceTypes);
        const Variant available(sourceTypes, g_variant_unref);
        if (!g_variant_is_of_type(available.get(), G_VARIANT_TYPE_UINT32) ||
            (g_variant_get_uint32(available.get()) & sourceType) == 0) {
            return Result<void>::Failure({ErrorCode::UNSUPPORTED, "The Wayland portal does not offer this capture source"});
        }
        GVariantBuilder values;
        g_variant_builder_init(&values, G_VARIANT_TYPE_VARDICT);
        g_variant_builder_add(&values, "{sv}", "handle_token", g_variant_new_string(Token().c_str()));
        g_variant_builder_add(&values, "{sv}", "session_handle_token", g_variant_new_string(Token().c_str()));
        auto created = Request(connection_, context_.get(), "CreateSession", g_variant_new("(a{sv})", &values), control);
        if (!created) {
            return Result<void>::Failure(std::move(created).GetError());
        }
        const gchar* session = nullptr;
        if (!g_variant_lookup(created.GetValue().get(), "session_handle", "&s", &session) &&
            !g_variant_lookup(created.GetValue().get(), "session_handle", "&o", &session)) {
            return Result<void>::Failure({ErrorCode::IO_ERROR, "The Wayland portal did not return a session handle"});
        }
        if (!g_variant_is_object_path(session)) {
            return Result<void>::Failure({ErrorCode::IO_ERROR, "The Wayland portal returned a malformed session handle"});
        }
        session_ = session;
        closed_subscription_ = g_dbus_connection_signal_subscribe(connection_, kPortal, kSession, "Closed",
            session_.c_str(), nullptr, G_DBUS_SIGNAL_FLAGS_NONE,
            [](GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar*, GVariant*, gpointer data) {
                static_cast<WaylandStream*>(data)->session_closed_ = true;
            }, this, nullptr);
        g_variant_builder_init(&values, G_VARIANT_TYPE_VARDICT);
        g_variant_builder_add(&values, "{sv}", "handle_token", g_variant_new_string(Token().c_str()));
        g_variant_builder_add(&values, "{sv}", "types", g_variant_new_uint32(sourceType));
        auto selected = Request(connection_, context_.get(), "SelectSources",
            g_variant_new("(oa{sv})", session_.c_str(), &values), control);
        if (!selected) {
            return Result<void>::Failure(std::move(selected).GetError());
        }
        g_variant_builder_init(&values, G_VARIANT_TYPE_VARDICT);
        g_variant_builder_add(&values, "{sv}", "handle_token", g_variant_new_string(Token().c_str()));
        auto started = Request(connection_, context_.get(), "Start",
            g_variant_new("(osa{sv})", session_.c_str(), "", &values), control);
        if (!started) {
            return Result<void>::Failure(std::move(started).GetError());
        }
        Variant streams(g_variant_lookup_value(started.GetValue().get(), "streams", G_VARIANT_TYPE("a(ua{sv})")), g_variant_unref);
        if (!streams || g_variant_n_children(streams.get()) != 1) {
            return Result<void>::Failure({ErrorCode::UNAVAILABLE, "The Wayland picker did not return exactly one capture source"});
        }
        const Variant stream(g_variant_get_child_value(streams.get(), 0), g_variant_unref);
        const Variant nodeValue(g_variant_get_child_value(stream.get(), 0), g_variant_unref);
        const guint32 node = g_variant_get_uint32(nodeValue.get());
        const Variant streamProperties(g_variant_get_child_value(stream.get(), 1), g_variant_unref);
        guint32 selectedType = 0;
        if (g_variant_lookup(streamProperties.get(), "source_type", "u", &selectedType) && selectedType != sourceType) {
            return Result<void>::Failure({ErrorCode::UNAVAILABLE, "The Wayland picker returned a different kind of capture source"});
        }
        guint64 serial = 0;
        const bool useSerial = g_variant_lookup(streamProperties.get(), "pipewire-serial", "t", &serial) &&
            serial != 0 && g_object_class_find_property(G_OBJECT_GET_CLASS(source), "target-object");
        if (!useSerial && (node == 0 || node == G_MAXUINT32)) {
            return Result<void>::Failure({ErrorCode::IO_ERROR, "The Wayland portal returned an invalid PipeWire node"});
        }
        g_variant_builder_init(&values, G_VARIANT_TYPE_VARDICT);
        GUnixFDList* descriptors = nullptr;
        if (auto interruption = control.Interruption()) {
            g_variant_builder_clear(&values);
            return Result<void>::Failure(std::move(*interruption));
        }
        Variant remote(g_dbus_connection_call_with_unix_fd_list_sync(connection_, kPortal, kPath, kCast,
            "OpenPipeWireRemote", g_variant_new("(oa{sv})", session_.c_str(), &values), G_VARIANT_TYPE("(h)"),
            G_DBUS_CALL_FLAGS_NONE, CallTimeout(control), nullptr, &descriptors, nullptr, &error), g_variant_unref);
        std::unique_ptr<GUnixFDList, decltype(&g_object_unref)> ownedDescriptors(descriptors, g_object_unref);
        if (!remote || !descriptors) {
            return Result<void>::Failure(PortalError(error, "The Wayland portal did not open a PipeWire connection"));
        }
        gint handle = -1;
        g_variant_get(remote.get(), "(h)", &handle);
        fd_ = g_unix_fd_list_get(descriptors, handle, &error);
        if (fd_ < 0) {
            return Result<void>::Failure(PortalError(error, "Could not receive the PipeWire connection file descriptor"));
        }
        const auto target = std::to_string(useSerial ? serial : node);
        g_object_set(source, "fd", fd_, useSerial ? "target-object" : "path", target.c_str(), nullptr);
        if (gst_element_set_state(pipeline_, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
            return Result<void>::Failure({ErrorCode::UNAVAILABLE, "Could not start the PipeWire capture stream"});
        }
        return Result<void>::Success();
    }

    Result<Sample> Read(Clock::time_point deadline) override {
        auto pulled = ReadSample(deadline);
        if (!pulled) {
            return Result<Sample>::Failure(std::move(pulled).GetError());
        }
        const auto& sample = pulled.GetValue();
        GstVideoInfo info{};
        GstVideoFrame input{};
        if (!gst_video_info_from_caps(&info, gst_sample_get_caps(sample.get())) ||
            GST_VIDEO_INFO_FORMAT(&info) != GST_VIDEO_FORMAT_BGRA ||
            !ValidDimensions(GST_VIDEO_INFO_WIDTH(&info), GST_VIDEO_INFO_HEIGHT(&info)) ||
            !gst_video_frame_map(&input, &info, gst_sample_get_buffer(sample.get()), GST_MAP_READ)) {
            return Result<Sample>::Failure({ErrorCode::IO_ERROR, "Could not read pixels from the Wayland capture stream"});
        }
        std::unique_ptr<GstVideoFrame, decltype(&gst_video_frame_unmap)> mapped(&input, gst_video_frame_unmap);
        const int width = GST_VIDEO_FRAME_WIDTH(&input);
        const int height = GST_VIDEO_FRAME_HEIGHT(&input);
        const auto stride = GST_VIDEO_FRAME_PLANE_STRIDE(&input, 0);
        const auto* pixels = static_cast<const std::uint8_t*>(GST_VIDEO_FRAME_PLANE_DATA(&input, 0));
        if (!pixels || stride < width * 4) {
            return Result<Sample>::Failure({ErrorCode::IO_ERROR, "Invalid Wayland frame stride"});
        }
        VideoFrame frame{width, height, Clock::now(), std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4)};
        for (int y = 0; y < height; ++y) {
            std::memcpy(frame.bgra_.data() + static_cast<std::size_t>(y) * width * 4,
                pixels + static_cast<std::size_t>(y) * stride, static_cast<std::size_t>(width) * 4);
        }
        mapped.reset();
        for (std::size_t i = 3; i < frame.bgra_.size(); i += 4) {
            frame.bgra_[i] = 255;
        }
        return Result<Sample>::Success(std::move(frame));
    }

private:
    bool SessionClosed() {
        while (g_main_context_iteration(context_.get(), false)) {
            if (session_closed_) {
                break;
            }
        }
        return session_closed_ || g_dbus_connection_is_closed(connection_);
    }

    Result<GstSampleRef> ReadSample(Clock::time_point deadline) {
        using namespace std::chrono_literals;
        if (error_) {
            return Result<GstSampleRef>::Failure(*error_);
        }
        for (;;) {
            // The portal may close the grant even when PipeWire has not reported end of stream.
            if (SessionClosed()) {
                error_.emplace(ErrorCode::UNAVAILABLE, "The Wayland portal closed the capture session");
                return Result<GstSampleRef>::Failure(*error_);
            }
            auto sample = PullSample(pipeline_, sink_, std::min(deadline, Clock::now() + 50ms), "Wayland capture");
            if (SessionClosed()) {
                error_.emplace(ErrorCode::UNAVAILABLE, "The Wayland portal closed the capture session");
                return Result<GstSampleRef>::Failure(*error_);
            }
            if (sample) {
                return sample;
            }
            if (sample.GetError().code_ != ErrorCode::TIMEOUT) {
                error_.emplace(sample.GetError());
                return sample;
            }
            if (Clock::now() >= deadline) {
                return sample;
            }
        }
    }

    std::unique_ptr<GMainContext, decltype(&g_main_context_unref)> context_{nullptr, g_main_context_unref};
    GDBusConnection* connection_ = nullptr;
    std::string session_;
    std::optional<Error> error_;
    guint closed_subscription_ = 0;
    guint owner_subscription_ = 0;
    bool session_closed_ = false;
    GstElement* pipeline_ = nullptr;
    GstAppSink* sink_ = nullptr;
    int fd_ = -1;
};

class PulseInput final : public Stream {
public:
    ~PulseInput() override {
        if (pipeline_) {
            gst_element_set_state(pipeline_, GST_STATE_NULL);
            gst_object_unref(pipeline_);
        }
    }

    Result<void> Start(const std::string& device) {
        GError* error = nullptr;
        if (!gst_init_check(nullptr, nullptr, &error)) {
            return Result<void>::Failure(PortalError(error, "Could not initialize GStreamer audio input"));
        }
        pipeline_ = gst_pipeline_new(nullptr);
        GstElement* source = gst_element_factory_make("pulsesrc", nullptr);
        GstElement* converter = gst_element_factory_make("audioconvert", nullptr);
        GstElement* sink = gst_element_factory_make("appsink", nullptr);
        if (!pipeline_ || !source || !converter || !sink) {
            for (auto* element : {source, converter, sink}) {
                if (element) {
                    gst_object_unref(element);
                }
            }
            return Result<void>::Failure({ErrorCode::UNSUPPORTED, "The GStreamer PulseAudio input plugin is unavailable"});
        }
        gst_bin_add_many(GST_BIN(pipeline_), source, converter, sink, nullptr);
        sink_ = GST_APP_SINK(sink);
        if (!device.empty()) {
            g_object_set(source, "device", device.c_str(), nullptr);
        }
        GstCaps* caps = gst_caps_new_simple("audio/x-raw", "format", G_TYPE_STRING,
            G_BYTE_ORDER == G_LITTLE_ENDIAN ? "F32LE" : "F32BE", "layout", G_TYPE_STRING, "interleaved", nullptr);
        gst_app_sink_set_caps(sink_, caps);
        gst_caps_unref(caps);
        g_object_set(sink, "sync", FALSE, "async", FALSE, "max-buffers", 32U, "drop", TRUE, "wait-on-eos", FALSE, nullptr);
        if (!gst_element_link_many(source, converter, sink, nullptr) ||
            gst_element_set_state(pipeline_, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
            return Result<void>::Failure({ErrorCode::UNAVAILABLE, "Could not start the PulseAudio microphone"});
        }
        return Result<void>::Success();
    }

    Result<Sample> Read(Clock::time_point deadline) override {
        if (error_) {
            return Result<Sample>::Failure(*error_);
        }
        auto pulled = PullSample(pipeline_, sink_, deadline, "PulseAudio input");
        if (!pulled) {
            if (pulled.GetError().code_ != ErrorCode::TIMEOUT) {
                error_.emplace(pulled.GetError());
            }
            return Result<Sample>::Failure(std::move(pulled).GetError());
        }
        const auto& sample = pulled.GetValue();
        const auto* caps = gst_sample_get_caps(sample.get());
        const auto* format = caps && !gst_caps_is_empty(caps) ? gst_caps_get_structure(caps, 0) : nullptr;
        int channels = 0;
        int rate = 0;
        if (!format || !gst_structure_get_int(format, "channels", &channels) ||
            !gst_structure_get_int(format, "rate", &rate) || channels < 1 || channels > 32 || rate < 1 || rate > 768000) {
            return Result<Sample>::Failure({ErrorCode::IO_ERROR, "Invalid PulseAudio PCM format"});
        }
        auto* input = gst_sample_get_buffer(sample.get());
        const auto size = input ? gst_buffer_get_size(input) : 0;
        if (size == 0 || size % (sizeof(float) * channels) != 0 || size / (sizeof(float) * channels) > static_cast<std::size_t>(rate)) {
            return Result<Sample>::Failure({ErrorCode::IO_ERROR, "Invalid PulseAudio sample count"});
        }
        AudioBlock block{rate, channels, Clock::now(), std::vector<float>(size / sizeof(float))};
        if (gst_buffer_extract(input, 0, block.samples_.data(), size) != size) {
            return Result<Sample>::Failure({ErrorCode::IO_ERROR, "Could not copy the PulseAudio samples"});
        }
        for (auto& value : block.samples_) {
            value = std::clamp(value, -1.0f, 1.0f);
        }
        return Result<Sample>::Success(std::move(block));
    }

private:
    std::optional<Error> error_;
    GstElement* pipeline_ = nullptr;
    GstAppSink* sink_ = nullptr;
};
#endif

}  // namespace

Result<std::unique_ptr<Stream>> OpenWayland(const Options& options, const OpenControl& control) {
#if defined(NXR_CAPTURE_HAS_WAYLAND)
    auto stream = std::make_unique<WaylandStream>();
    auto started = stream->Start(options, control);
    return started ? OpenResult::Success(std::move(stream)) : OpenResult::Failure(std::move(started).GetError());
#else
    (void)options;
    (void)control;
    return OpenResult::Failure({ErrorCode::UNSUPPORTED, "Wayland capture needs GIO and GStreamer with the PipeWire plugin"});
#endif
}

Result<std::unique_ptr<Stream>> OpenPulseInput(const std::string& device) {
#if defined(NXR_CAPTURE_HAS_WAYLAND)
    auto stream = std::make_unique<PulseInput>();
    auto started = stream->Start(device);
    return started ? OpenResult::Success(std::move(stream)) : OpenResult::Failure(std::move(started).GetError());
#else
    (void)device;
    return OpenResult::Failure({ErrorCode::UNSUPPORTED, "PulseAudio capture needs GStreamer with the PulseAudio plugin"});
#endif
}

}  // namespace XOS::Capture::Detail
