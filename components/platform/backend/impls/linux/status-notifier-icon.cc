/**
 * @file status-notifier-icon.cc
 * @brief Supplies an ARGB tray pixmap with bounded local image decoding.
 */

#include "status-notifier-icon.h"

#if defined(NXR_PLATFORM_HAS_SYSTEM_TRAY)

#include "../../backend-internal.h"

#if defined(NXR_PLATFORM_HAS_TRAY_PIXBUF)
#include "common/files/util.h"

#include <gdk-pixbuf/gdk-pixbuf.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>
#endif

namespace XOS::Platform::Internal {

#if defined(NXR_PLATFORM_HAS_TRAY_PIXBUF)
namespace {

// Stop at the first invalid dimension and scale accepted images as soon as the loader can.
constexpr std::size_t kMaximumIconBytes     = 8 * 1024 * 1024;
constexpr int         kMaximumIconDimension = 4096;
constexpr int         kTrayPixmapSize       = 48;

/**
 * @brief Checks the source dimensions and selects a bounded, proportional output size.
 * @param loader Decoder that determined the source dimensions.
 * @param width Encoded image width in pixels.
 * @param height Encoded image height in pixels.
 * @param data Borrowed validation state for this decoding operation.
 */
void PrepareSize(GdkPixbufLoader* loader, int width, int height, gpointer data) {
    auto& accepted = *static_cast<std::optional<bool>*>(data);
    accepted       = accepted.value_or(true) && width > 0 && height > 0 &&
                     width <= kMaximumIconDimension && height <= kMaximumIconDimension;
    if (!*accepted) {
        // The loader can continue until the current chunk returns to our caller.
        gdk_pixbuf_loader_set_size(loader, 1, 1);
        return;
    }
    const auto longest = std::max(width, height);
    const auto scale   = [longest](int dimension) {
        return std::max(1, (dimension * kTrayPixmapSize + longest / 2) / longest);
    };
    gdk_pixbuf_loader_set_size(loader, scale(width), scale(height));
}

using Pixbuf = std::unique_ptr<GdkPixbuf, decltype(&g_object_unref)>;

/**
 * @brief Feeds one bounded file snapshot to the decoder without reopening the filesystem path.
 * @param bytes Encoded image contents captured from a single regular file.
 * @return Decoded image or an error for invalid dimensions or incomplete data.
 */
Result<Pixbuf> DecodeIcon(std::span<const std::uint8_t> bytes) {
    std::optional<bool>                                         accepted;
    std::unique_ptr<GdkPixbufLoader, decltype(&g_object_unref)> loader(
        gdk_pixbuf_loader_new(), g_object_unref);
    g_signal_connect(loader.get(), "size-prepared", G_CALLBACK(PrepareSize), &accepted);
    constexpr std::size_t kChunkBytes = 4096;
    GError*               readFailure = nullptr;
    while (!bytes.empty() && accepted.value_or(true)) {
        const auto chunk = bytes.first(std::min(bytes.size(), kChunkBytes));
        if (!gdk_pixbuf_loader_write(loader.get(), chunk.data(), chunk.size(), &readFailure)) {
            break;
        }
        bytes = bytes.subspan(chunk.size());
    }
    const std::unique_ptr<GError, decltype(&g_error_free)> readError(readFailure, g_error_free);
    GError*                                                closeFailure = nullptr;
    const bool complete = gdk_pixbuf_loader_close(loader.get(), &closeFailure);
    const std::unique_ptr<GError, decltype(&g_error_free)> closeError(closeFailure, g_error_free);
    if (!accepted.value_or(false)) {
        return Error{
            ErrorCode::INVALID_ARGUMENT, "The tray icon has unsupported dimensions or format"};
    }
    auto* image = gdk_pixbuf_loader_get_pixbuf(loader.get());
    if (readError || !complete || !image) {
        const auto* failure = readError ? readError.get() : closeError.get();
        return Unavailable(failure ? failure->message : "The tray icon could not be read");
    }
    return Pixbuf(GDK_PIXBUF(g_object_ref(image)), g_object_unref);
}

}  // namespace
#endif

/**
 * @brief Builds an ARGB pixmap from a local image, with an empty array for a theme icon.
 * @param path Local icon image or an empty path to request the default theme icon.
 * @return An owning pixmap array or an error if the supplied image cannot be used.
 */
Result<NotifierVariant> ReadStatusNotifierIcon(const std::filesystem::path& path) {
    if (path.empty()) {
        return NotifierVariant(
            g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE("(iiay)"), nullptr, 0)),
            g_variant_unref);
    }
#if defined(NXR_PLATFORM_HAS_TRAY_PIXBUF)
    const auto contents = XOS::Common::ReadFile(path, kMaximumIconBytes);
    if (!contents) {
        const auto& error = contents.GetError();
        if (error == std::errc::file_too_large) {
            return Error{ErrorCode::INVALID_ARGUMENT, "The tray icon exceeds 8 MiB"};
        }
        if (error == std::errc::invalid_argument || error == std::errc::is_a_directory) {
            return Error{ErrorCode::INVALID_ARGUMENT, "The tray icon must be a regular file"};
        }
        return FileError(error);
    }
    const auto decoded = DecodeIcon(contents.GetValue());
    if (const auto* error = std::get_if<Error>(&decoded)) {
        return *error;
    }
    const auto& image = std::get<Pixbuf>(decoded);

    const auto  width    = gdk_pixbuf_get_width(image.get());
    const auto  height   = gdk_pixbuf_get_height(image.get());
    const auto  channels = gdk_pixbuf_get_n_channels(image.get());
    const auto  stride   = gdk_pixbuf_get_rowstride(image.get());
    const auto* pixels   = gdk_pixbuf_read_pixels(image.get());
    if (width <= 0 || height <= 0 || width > kTrayPixmapSize || height > kTrayPixmapSize ||
        (channels != 3 && channels != 4) || stride < width * channels || !pixels) {
        return Unavailable("The tray icon decoder did not produce usable pixel data");
    }

    // D-Bus expects ARGB in network byte order regardless of native channel packing.
    std::vector<std::uint8_t> argb;
    argb.reserve(static_cast<std::size_t>(width) * height * 4);
    for (int y = 0; y < height; ++y) {
        const auto* row = pixels + static_cast<std::size_t>(y) * stride;
        for (int x = 0; x < width; ++x) {
            const auto* pixel = row + x * channels;
            argb.push_back(channels == 4 ? pixel[3] : 255);
            argb.insert(argb.end(), pixel, pixel + 3);
        }
    }

    GVariantBuilder pixmaps;
    g_variant_builder_init(&pixmaps, G_VARIANT_TYPE("a(iiay)"));
    g_variant_builder_add(
        &pixmaps,
        "(ii@ay)",
        width,
        height,
        g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, argb.data(), argb.size(), 1));
    return NotifierVariant(g_variant_ref_sink(g_variant_builder_end(&pixmaps)), g_variant_unref);
#else
    return Error{
        ErrorCode::UNSUPPORTED, "A custom Linux tray icon requires GdkPixbuf at build time"};
#endif
}

/**
 * @brief Validate each square frame before copying it into an immutable GLib variant.
 * @param art ARGB bytes in network order.
 * @return Encoded frames or the first validation error.
 */
Result<std::vector<NotifierVariant>> EncodeStatusNotifierFrames(const TrayAnimation& art) {
    if (!art.side_ || art.side_ > 128 || art.frames_.empty() || art.frames_.size() > 64) {
        return Error{ErrorCode::INVALID_ARGUMENT, "Invalid status notifier animation"};
    }
    std::vector<NotifierVariant> frames;
    frames.reserve(art.frames_.size());
    const int side = static_cast<int>(art.side_);
    for (const auto& bytes : art.frames_) {
        if (bytes.size() != 4 * art.side_ * art.side_) {
            return Error{ErrorCode::INVALID_ARGUMENT, "Invalid status notifier ARGB byte count"};
        }
        auto* pixels =
            g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, bytes.data(), bytes.size(), 1);
        auto* entry = g_variant_new("(ii@ay)", side, side, pixels);
        frames.emplace_back(
            g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE("(iiay)"), &entry, 1)),
            g_variant_unref);
    }
    return frames;
}

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_HAS_SYSTEM_TRAY
