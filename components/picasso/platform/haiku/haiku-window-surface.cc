/**
 * @file haiku-window-surface.cc
 * @brief Synchronous Haiku bitmap submission through the Interface Kit.
 */

#include "haiku-window-surface.h"
#include "../../core/failure.h"

#include <limits>
#include <stdexcept>

#include <Bitmap.h>
#include <View.h>

namespace XOS::Picasso {

/**
 * @brief Stores a host-owned view for use under its looper lock.
 * @param view Borrowed BView pointer.
 * @throws std::invalid_argument If no view was supplied.
 */
HaikuWindowSurface::HaikuWindowSurface(void* view) : view_(static_cast<BView*>(view)) {
    if (!view_) {
        Detail::Fail<std::invalid_argument>("Picasso requires a Haiku view");
    }
}

/**
 * @brief Disposes of the bitmap where the complete Interface Kit type is visible.
 */
HaikuWindowSurface::~HaikuWindowSurface() = default;

/**
 * @brief Converts inclusive Interface Kit bounds to a pixel count.
 * @return Width and height in pixels, or an empty extent for an invalid rectangle.
 * @throws std::length_error If rounding the extent would overflow an integer.
 */
std::pair<int, int> HaikuWindowSurface::PixelSize() const {
    /*
     * A single pixel has equal lower and upper coordinates. Check the floating
     * extent before the Interface Kit rounds to an int32 and we add the endpoint.
     */
    const auto       bounds = view_->Bounds();
    constexpr double kLimit = std::numeric_limits<int>::max() - 1;
    if (!bounds.IsValid()) {
        return {0, 0};
    }
    if (!(bounds.Width() <= kLimit && bounds.Height() <= kLimit)) {
        Detail::Fail<std::length_error>("Picasso Haiku view exceeds the raster limits");
    }
    return {bounds.IntegerWidth() + 1, bounds.IntegerHeight() + 1};
}

/**
 * @brief Copies packed pixels to a reusable B_RGB32 bitmap and submits it synchronously.
 * @param image Current software frame.
 * @throws std::runtime_error If the bitmap is unavailable.
 */
void HaikuWindowSurface::Present(const Image& image) {
    if (image.Pixels().empty()) {
        return;
    }

    /*
     * The bitmap origin stays at zero even when the host scrolls the view.
     * B_RGB32 consumes the BGR components and ignores the premultiplied alpha.
     */
    const BRect extent(0, 0, image.Width() - 1, image.Height() - 1);
    if (!bitmap_ || bitmap_->Bounds() != extent) {
        auto bitmap = std::make_unique<BBitmap>(extent, B_RGB32);
        if (bitmap->InitCheck() != B_OK || !bitmap->Bits() || bitmap->BytesPerRow() <= 0) {
            Detail::Fail<std::runtime_error>("Picasso could not allocate a Haiku bitmap");
        }
        bitmap_ = std::move(bitmap);
    }

    /*
     * Respect the server's row padding. Synchronous DrawBitmap allows the next
     * frame to overwrite these bytes immediately after this call returns.
     */
    const auto bytes =
        std::span(static_cast<std::uint8_t*>(bitmap_->Bits()), bitmap_->BitsLength());
    image.CopyTo(
        {bytes,
         image.Width(),
         image.Height(),
         static_cast<std::size_t>(bitmap_->BytesPerRow()),
         PixelFormat::BGRA8888_PREMULTIPLIED});
    view_->PushState();
    view_->SetDrawingMode(B_OP_COPY);
    view_->DrawBitmap(bitmap_.get(), view_->Bounds().LeftTop());
    view_->PopState();
}

}
