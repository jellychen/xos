/**
 * @file x11.cc
 * @brief Screen and window capture over XCB without relying on FFmpeg's optional X11 device.
 */

#include "../backend.h"

#include <xcb/xcb.h>
#include <xcb/xcbext.h>

#include <poll.h>

#include <bit>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>

namespace XOS::Capture::Detail {
namespace {

std::uint8_t Channel(std::uint32_t packed, std::uint32_t mask) {
    const auto offset = std::countr_zero(mask);
    const auto maximum = mask >> offset;
    return static_cast<std::uint8_t>((static_cast<std::uint64_t>((packed & mask) >> offset) * 255 + maximum / 2) / maximum);
}

template <class Reply>
Result<std::unique_ptr<Reply, decltype(&std::free)>> WaitForReply(
    xcb_connection_t* connection, unsigned int sequence, Clock::time_point deadline) {
    using ReplyResult = Result<std::unique_ptr<Reply, decltype(&std::free)>>;
    const auto socket = xcb_get_file_descriptor(connection);
    for (;;) {
        void* data = nullptr;
        xcb_generic_error_t* rawError = nullptr;
        if (xcb_poll_for_reply(connection, sequence, &data, &rawError)) {
            const std::unique_ptr<xcb_generic_error_t, decltype(&std::free)> error(rawError, std::free);
            if (data) {
                return ReplyResult::Success(std::unique_ptr<Reply, decltype(&std::free)>(static_cast<Reply*>(data), std::free));
            }
            return ReplyResult::Failure({error && error->error_code == XCB_ACCESS
                ? ErrorCode::PERMISSION_DENIED : ErrorCode::UNAVAILABLE, "The X11 server rejected the capture request"});
        }
        if (socket < 0 || xcb_connection_has_error(connection)) {
            break;
        }
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()).count();
        if (remaining <= 0) {
            xcb_discard_reply(connection, sequence);
            return ReplyResult::Failure({ErrorCode::TIMEOUT, "The X11 server did not reply before the deadline"});
        }
        pollfd ready{socket, POLLIN, 0};
        const int status = poll(&ready, 1, static_cast<int>(std::min<std::int64_t>(remaining, INT_MAX)));
        if ((status < 0 && errno != EINTR) || (status > 0 && (ready.revents & (POLLERR | POLLHUP | POLLNVAL)))) {
            break;
        }
    }
    xcb_discard_reply(connection, sequence);
    return ReplyResult::Failure({ErrorCode::UNAVAILABLE, "The X11 display disconnected during capture"});
}

class X11Stream final : public Stream {
public:
    X11Stream(xcb_connection_t* connection, xcb_window_t window, int rate)
        : connection_(connection, xcb_disconnect), window_(window), interval_(std::chrono::duration_cast<Clock::duration>(std::chrono::seconds(1)) / rate) {}

    Result<Sample> Read(Clock::time_point deadline) override {
        if (!WaitForFrame(next_, deadline)) {
            return Result<Sample>::Failure({ErrorCode::TIMEOUT, "No X11 frame is due before the deadline"});
        }
        xcb_connection_t* connection = connection_.get();
        const auto attributesCookie = xcb_get_window_attributes(connection, window_);
        const auto geometryCookie = xcb_get_geometry(connection, window_);
        xcb_flush(connection);
        auto attributesReply = WaitForReply<xcb_get_window_attributes_reply_t>(connection, attributesCookie.sequence, deadline);
        if (!attributesReply) {
            xcb_discard_reply(connection, geometryCookie.sequence);
            return Result<Sample>::Failure(std::move(attributesReply).GetError());
        }
        auto geometryReply = WaitForReply<xcb_get_geometry_reply_t>(connection, geometryCookie.sequence, deadline);
        if (!geometryReply) {
            return Result<Sample>::Failure(std::move(geometryReply).GetError());
        }
        const auto& attributes = attributesReply.GetValue();
        const auto& geometry = geometryReply.GetValue();
        if (attributes->map_state != XCB_MAP_STATE_VIEWABLE) {
            return Result<Sample>::Failure({ErrorCode::UNAVAILABLE, "The X11 window is closed or is not viewable"});
        }
        const int width = geometry->width;
        const int height = geometry->height;
        if (!ValidDimensions(width, height)) {
            return Result<Sample>::Failure({ErrorCode::IO_ERROR, "Invalid X11 window dimensions"});
        }
        const auto* setup = xcb_get_setup(connection);
        const xcb_format_t* format = nullptr;
        for (auto it = xcb_setup_pixmap_formats_iterator(setup); it.rem; xcb_format_next(&it)) {
            if (it.data->depth == geometry->depth) {
                format = it.data;
                break;
            }
        }
        const xcb_visualtype_t* visual = nullptr;
        for (auto screen = xcb_setup_roots_iterator(setup); screen.rem && !visual; xcb_screen_next(&screen)) {
            for (auto depth = xcb_screen_allowed_depths_iterator(screen.data); depth.rem && !visual; xcb_depth_next(&depth)) {
                for (auto it = xcb_depth_visuals_iterator(depth.data); it.rem; xcb_visualtype_next(&it)) {
                    if (it.data->visual_id == attributes->visual) {
                        visual = it.data;
                        break;
                    }
                }
            }
        }
        if (!format || !visual || visual->_class != XCB_VISUAL_CLASS_TRUE_COLOR || !visual->red_mask ||
            !visual->green_mask || !visual->blue_mask || (format->bits_per_pixel != 16 &&
            format->bits_per_pixel != 24 && format->bits_per_pixel != 32) || format->scanline_pad == 0) {
            return Result<Sample>::Failure({ErrorCode::UNSUPPORTED, "Unsupported X11 display pixel format"});
        }
        const auto stride = ((static_cast<std::size_t>(width) * format->bits_per_pixel + format->scanline_pad - 1) /
            format->scanline_pad) * format->scanline_pad / 8;
        const auto cookie = xcb_get_image(connection, XCB_IMAGE_FORMAT_Z_PIXMAP, window_, 0, 0,
            geometry->width, geometry->height, UINT32_MAX);
        xcb_flush(connection);
        auto imageReply = WaitForReply<xcb_get_image_reply_t>(connection, cookie.sequence, deadline);
        if (!imageReply) {
            return Result<Sample>::Failure(std::move(imageReply).GetError());
        }
        const auto& picture = imageReply.GetValue();
        if (picture->depth != geometry->depth || xcb_get_image_data_length(picture.get()) < static_cast<int>(stride * height)) {
            return Result<Sample>::Failure({ErrorCode::UNAVAILABLE, "Could not read the X11 window pixels"});
        }
        const auto* pixels = xcb_get_image_data(picture.get());
        VideoFrame frame{width, height, Clock::now(), std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4)};
        const auto bytes = format->bits_per_pixel / 8;
        const bool little = setup->image_byte_order == XCB_IMAGE_ORDER_LSB_FIRST;
        const bool nativeBgra = little && bytes == 4 && visual->red_mask == 0xff0000 &&
            visual->green_mask == 0x00ff00 && visual->blue_mask == 0x0000ff;
        for (int y = 0; y < height; ++y) {
            const auto* row = pixels + y * stride;
            auto* out = frame.bgra_.data() + static_cast<std::size_t>(y) * width * 4;
            if (nativeBgra) {
                std::memcpy(out, row, static_cast<std::size_t>(width) * 4);
                for (int x = 0; x < width; ++x) {
                    out[x * 4 + 3] = 255;
                }
                continue;
            }
            for (int x = 0; x < width; ++x) {
                std::uint32_t packed = 0;
                for (int i = 0; i < bytes; ++i) {
                    packed |= static_cast<std::uint32_t>(row[x * bytes + i]) << (8 * (little ? i : bytes - 1 - i));
                }
                out[x * 4] = Channel(packed, visual->blue_mask);
                out[x * 4 + 1] = Channel(packed, visual->green_mask);
                out[x * 4 + 2] = Channel(packed, visual->red_mask);
                out[x * 4 + 3] = 255;
            }
        }
        next_ = frame.timestamp_ + interval_;
        return Result<Sample>::Success(std::move(frame));
    }

private:
    std::unique_ptr<xcb_connection_t, decltype(&xcb_disconnect)> connection_;
    xcb_window_t window_;
    Clock::duration interval_;
    Clock::time_point next_ = Clock::time_point::min();
};

}  // namespace

Result<std::unique_ptr<Stream>> OpenX11(const Options& options, const char* display, std::uint32_t window) {
    using OpenResult = Result<std::unique_ptr<Stream>>;
    int screenNumber = 0;
    std::unique_ptr<xcb_connection_t, decltype(&xcb_disconnect)> connection(xcb_connect(display, &screenNumber), xcb_disconnect);
    if (!connection || xcb_connection_has_error(connection.get())) {
        return OpenResult::Failure({ErrorCode::UNAVAILABLE, "Could not open the X11 display"});
    }
    if (!window) {
        auto screen = xcb_setup_roots_iterator(xcb_get_setup(connection.get()));
        while (screen.rem && screenNumber-- > 0) {
            xcb_screen_next(&screen);
        }
        if (!screen.rem) {
            return OpenResult::Failure({ErrorCode::UNAVAILABLE, "The X11 screen does not exist"});
        }
        window = screen.data->root;
    }
    auto stream = std::make_unique<X11Stream>(connection.get(), window, options.frames_per_second_);
    connection.release();
    return OpenResult::Success(std::move(stream));
}

}  // namespace XOS::Capture::Detail
