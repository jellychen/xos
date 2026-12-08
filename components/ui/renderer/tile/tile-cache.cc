/**
 * @file tile-cache.cc
 * @brief Replays cached drawings into clipped, DPI-aware Skia raster tiles.
 */

#include "tile-cache.h"

#include "include/core/SkBBHFactory.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkPictureRecorder.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkSurface.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Default raster tile edge in physical pixels.
 */
constexpr int kTileEdge = 256;

/**
 * @brief Fine grid tile edge for larger scenes with localized changes.
 */
constexpr int kFineTileEdge = 128;

/**
 * @brief Small grids keep coarse tiles to minimize the number of image draws.
 */
constexpr int kSmallGridLimit = 12;

/**
 * @brief Limit the number of extra images used by the fine grid.
 */
constexpr int kFineGridLimit = 128;

/**
 * @brief Visible tile prepared for rasterization and composition.
 */
struct VisibleTile {
    /**
     * @brief Row-major index into the physical grid.
     */
    int index_;

    /**
     * @brief Logical destination of the entire tile.
     */
    SkRect destination_;

    /**
     * @brief Subregion still to refresh on a resident tile, in physical grid coordinates.
     */
    SkIRect patch_;
};

/**
 * @brief Count the tiles needed to cover one dimension.
 * @param pixels Positive extent in physical pixels.
 * @param edge Tile size in physical pixels.
 * @return Number of grid columns or rows.
 */
int CountTiles(int pixels, int edge) noexcept {
    return (pixels + edge - 1) / edge;
}

/**
 * @brief Map a row-major tile to physical coordinates within its grid.
 * @param index Linear tile index.
 * @param cols Grid column count.
 * @param edge Physical tile edge.
 * @param size Physical dimensions of the grid contents.
 * @return Tile bounds clipped to the grid edges.
 */
SkIRect GetTileRect(int index, int cols, int edge, SkISize size) noexcept {
    const int x = (index % cols) * edge;
    const int y = (index / cols) * edge;
    return SkIRect::MakeLTRB(
        x, y, std::min(x + edge, size.width()), std::min(y + edge, size.height()));
}

}

/**
 * @brief Accumulate known damage while every intermediate revision is accounted for.
 * @param damage Changed region in view-local logical pixels.
 * @param revision New content revision.
 */
void TileCache::InvalidateRegion(const SkRect& damage, std::uint64_t revision) noexcept {
    if (tiles_.empty() || !damage.isFinite() ||
        damage_revision_.value_or(revision_) + 1 != revision) {
        damage_revision_.reset();
        std::ranges::fill(dirty_tiles_, SkIRect::MakeEmpty());
        return;
    }
    damage_revision_ = revision;
    auto dirty       = damage.makeOutset(1 / scale_x_, 1 / scale_y_);
    if (!dirty.intersect(bounds_)) {
        return;
    }
    dirty.offset(-bounds_.left(), -bounds_.top());
    auto pixels = SkRect::MakeLTRB(
                      dirty.left() * scale_x_ + phase_x_,
                      dirty.top() * scale_y_ + phase_y_,
                      dirty.right() * scale_x_ + phase_x_,
                      dirty.bottom() * scale_y_ + phase_y_)
                      .roundOut();
    if (!pixels.intersect(SkIRect::MakeSize(size_))) {
        return;
    }
    const int cols = CountTiles(size_.width(), edge_);
    for (int row = pixels.top() / edge_; row <= (pixels.bottom() - 1) / edge_; ++row) {
        for (int col = pixels.left() / edge_; col <= (pixels.right() - 1) / edge_; ++col) {
            const int index   = row * cols + col;
            auto      changed = GetTileRect(index, cols, edge_, size_);
            if (changed.intersect(pixels)) {
                dirty_tiles_[index].join(changed);
            }
        }
    }
}

/**
 * @brief Reuse or rasterize tiles at the destination device scale and composite their pixels.
 * @param canvas Destination in view-local coordinates.
 * @param bounds Logical extent of the view's clipped content.
 * @param revision Content revision to match.
 * @param paint Draws content, with an optional list of regions needed by the destination.
 * @return True when the tiles are drawn, false to use direct painting instead.
 */
bool TileCache::Draw(
    SkCanvas&                                                      canvas,
    const SkRect&                                                  bounds,
    std::uint64_t                                                  revision,
    const std::function<void(SkCanvas&, std::span<const SkRect>)>& paint) {
    const auto matrix = canvas.getLocalToDeviceAs3x3();
    const auto scaleX = matrix.getScaleX();
    const auto scaleY = matrix.getScaleY();
    if (!matrix.isScaleTranslate() || !matrix.isFinite() || scaleX <= 0 || scaleY <= 0) {
        return false;
    }
    const auto originX = matrix.getTranslateX() + bounds.left() * scaleX;
    const auto originY = matrix.getTranslateY() + bounds.top() * scaleY;
    const auto phaseX  = originX - std::floor(originX);
    const auto phaseY  = originY - std::floor(originY);
    const auto width   = std::ceil(phaseX + bounds.width() * scaleX);
    const auto height  = std::ceil(phaseY + bounds.height() * scaleY);
    if (!(width > 0 && width <= kTileEdge * max_tiles_) ||
        !(height > 0 && height <= kTileEdge * max_tiles_)) {
        return false;
    }

    const auto size = SkISize::Make(static_cast<int>(width), static_cast<int>(height));
    const auto coarseCount =
        CountTiles(size.height(), kTileEdge) * CountTiles(size.width(), kTileEdge);
    const auto fineCount =
        CountTiles(size.height(), kFineTileEdge) * CountTiles(size.width(), kFineTileEdge);
    const bool fine = coarseCount > kSmallGridLimit && fineCount <= kFineGridLimit;
    const auto edge = fine ? kFineTileEdge : kTileEdge;
    const auto rows = CountTiles(size.height(), edge);
    const auto cols = CountTiles(size.width(), edge);
    if (!fine && coarseCount > max_tiles_) {
        return false;
    }
    const auto  color   = canvas.imageInfo().refColorSpace();
    const auto* context = GrAsDirectContext(canvas.recordingContext());
    const auto  device  = context ? context->directContextID() : GrDirectContext::DirectContextID{};
    SkAutoCanvasRestore restore(&canvas, true);
    if (device.isValid()) {
        // Ganesh GL breaks vertical ties from the bottom-left framebuffer origin.
        const bool gl = context->backend() == GrBackendApi::kOpenGL;
        const auto snapX = [](float position) { return std::ceil(position - 0.5f); };
        const auto snapY = [gl, snapX](float position) {
            return gl ? std::floor(position + 0.5f) : snapX(position);
        };
        canvas.clipRect(SkRect::MakeLTRB(
                            (snapX(phaseX) - phaseX) / scaleX,
                            (snapY(phaseY) - phaseY) / scaleY,
                            (snapX(phaseX + bounds.width() * scaleX) - phaseX) / scaleX,
                            (snapY(phaseY + bounds.height() * scaleY) - phaseY) / scaleY)
                            .makeOffset(bounds.left(), bounds.top()));
    } else {
        canvas.clipRect(bounds);
    }
    if (canvas.isClipEmpty()) {
        return true;
    }
    auto tileRange   = SkIRect::MakeWH(cols, rows);
    auto logicalClip = bounds;
    if (coarseCount > kSmallGridLimit) {
        // Skia outsets the local clip to include pixels touched by antialiased clipping.
        logicalClip = canvas.getLocalClipBounds();
        if (!logicalClip.isFinite() || !logicalClip.intersect(bounds)) {
            return false;
        }
        const auto clip = logicalClip.makeOffset(-bounds.left(), -bounds.top());
        auto clipPixels = SkRect::MakeLTRB(
                              clip.left() * scaleX + phaseX,
                              clip.top() * scaleY + phaseY,
                              clip.right() * scaleX + phaseX,
                              clip.bottom() * scaleY + phaseY)
                              .roundOut();
        if (!clipPixels.intersect(SkIRect::MakeSize(size))) {
            return false;
        }
        tileRange = SkIRect::MakeLTRB(
            clipPixels.left() / edge,
            clipPixels.top() / edge,
            CountTiles(clipPixels.right(), edge),
            CountTiles(clipPixels.bottom(), edge));
    }
    const auto visibleCapacity = tileRange.width() * tileRange.height();
    const bool clipped = coarseCount > kSmallGridLimit && visibleCapacity * 2 < rows * cols;
    const auto count       = static_cast<std::size_t>(rows * cols);
    const bool matchesGrid = tiles_.size() == count && size_ == size && bounds_ == bounds &&
                             scale_x_ == scaleX && scale_y_ == scaleY && phase_x_ == phaseX &&
                             phase_y_ == phaseY &&
                             SkColorSpace::Equals(color_space_.get(), color.get());
    const bool partial = matchesGrid && revision_ != revision && damage_revision_ == revision;
    if (matchesGrid && !partial && (picture_ || clipped) && revision_ != revision &&
        !reused_recording_ && deferred_revision_ != revision) {
        // Updating content before it can reuse a recording makes immediate drawing cheaper.
        deferred_revision_ = revision;
        std::ranges::fill(tiles_, nullptr);
        paint(canvas, clipped ? std::span<const SkRect>(&logicalClip, 1) : std::span<const SkRect>());
        return true;
    }
    if (!matchesGrid || (revision_ != revision && !partial)) {
        picture_.reset();
        if (!clipped) {
            SkPictureRecorder recorder;
            SkRTreeFactory    hierarchy;
            paint(
                *recorder.beginRecording(bounds, coarseCount > kSmallGridLimit ? &hierarchy : nullptr),
                {});
            picture_ = recorder.finishRecordingAsPicture();
            if (!picture_) {
                return false;
            }
        }
        tiles_.assign(count, {});
        dirty_tiles_.assign(count, SkIRect::MakeEmpty());
        size_        = size;
        edge_        = edge;
        bounds_      = bounds;
        scale_x_     = scaleX;
        scale_y_     = scaleY;
        phase_x_     = phaseX;
        phase_y_     = phaseY;
        revision_    = revision;
        color_space_ = color;
        device_      = device;
        deferred_revision_.reset();
        damage_revision_.reset();
        reused_recording_ = false;
    } else if (!partial) {
        reused_recording_ = true;
    }
    if (device_ != device) {
        // The command recording can be reused to produce images for another device.
        std::ranges::fill(tiles_, nullptr);
        device_ = device;
    }

    std::array<SkIRect, max_tiles_> patches;
    if (partial) {
        // The recording represented the whole old scene. Hold on to only its current pixels.
        std::ranges::copy(dirty_tiles_, patches.begin());
        std::ranges::fill(dirty_tiles_, SkIRect::MakeEmpty());
        picture_.reset();
        revision_ = revision;
        damage_revision_.reset();
        deferred_revision_.reset();
        for (int index = 0; index < rows * cols; ++index) {
            if (!patches[index].isEmpty() && !tileRange.contains(index % cols, index / cols)) {
                tiles_[index].reset();
            }
        }
    }

    // Determine missing visible tiles first. Record their shared clipped scene once so
    // descendants crossing a tile boundary are visited by at most one recording pass.
    std::array<VisibleTile, max_tiles_> visible;
    std::array<SkRect, max_tiles_> missingTiles;
    std::size_t                    missingCount = 0;
    std::size_t                    visibleCount = 0;
    auto                           missing      = SkRect::MakeEmpty();
    const auto                     toLogical    = [&](const SkIRect& rect) {
        return SkRect::MakeLTRB(
                   (rect.left() - phaseX) / scaleX,
                   (rect.top() - phaseY) / scaleY,
                   (rect.right() - phaseX) / scaleX,
                   (rect.bottom() - phaseY) / scaleY)
            .makeOffset(bounds.left(), bounds.top());
    };
    for (int row = tileRange.top(); row < tileRange.bottom(); ++row) {
        for (int col = tileRange.left(); col < tileRange.right(); ++col) {
            const int  index     = row * cols + col;
            const auto tileRect  = GetTileRect(index, cols, edge, size);
            const auto dst       = toLogical(tileRect);
            const bool isVisible = !canvas.quickReject(dst);
            auto&      image     = tiles_[index];
            auto       patch     = partial ? patches[index] : SkIRect::MakeEmpty();
            if (!patch.isEmpty() && (!isVisible || patch == tileRect)) {
                image.reset();
            }
            if (!isVisible) {
                continue;
            }
            if (!image) {
                patch                        = SkIRect::MakeEmpty();
                missingTiles[missingCount++] = dst;
                missing.join(dst);
            } else if (!patch.isEmpty()) {
                const auto region            = toLogical(patch);
                missingTiles[missingCount++] = region;
                missing.join(region);
            }
            visible[visibleCount++] = {index, dst, patch};
        }
    }

    const auto drawFallback = [&] {
        // No dirty pixels were written to the destination. Drop all possibly stale images.
        std::ranges::fill(tiles_, nullptr);
        if (!picture_) {
            return false;
        }
        canvas.drawPicture(picture_);
        return true;
    };
    auto recording = picture_;
    if (!recording && !missing.isEmpty()) {
        SkPictureRecorder recorder;
        SkRTreeFactory    hierarchy;
        auto& drawing =
            *recorder.beginRecording(missing, missingCount >= 4 ? &hierarchy : nullptr);
        drawing.clipRect(missing);
        paint(drawing, std::span(missingTiles).first(missingCount));
        recording = recorder.finishRecordingAsPicture();
        if (!recording) {
            return drawFallback();
        }
    }
    // Populate missing tiles before writing to the destination so failure can draw directly.
    const auto work = std::span(visible).first(visibleCount);
    for (const auto& item : work) {
        auto&       tile  = tiles_[item.index_];
        const auto& patch = item.patch_;
        if (tile && patch.isEmpty()) {
            continue;
        }
        const auto tileRect = GetTileRect(item.index_, cols, edge, size);
        const auto surface  = canvas.makeSurface(
            SkImageInfo::MakeN32Premul(tileRect.width(), tileRect.height(), color_space_));
        // Reuse a cached texture only on a surface from its own GPU context.
        if (!surface || (context && surface->recordingContext() != context)) {
            return drawFallback();
        }
        auto& raster = *surface->getCanvas();
        raster.clear(SK_ColorTRANSPARENT);
        if (tile) {
            // Copy unchanged pixels and replace only the scissored physical rectangle.
            raster.drawImage(tile, 0, 0);
            raster.clipIRect(patch.makeOffset(-tileRect.left(), -tileRect.top()));
            raster.clear(SK_ColorTRANSPARENT);
        }
        raster.translate(phaseX - tileRect.left(), phaseY - tileRect.top());
        raster.scale(scaleX, scaleY);
        raster.translate(-bounds.left(), -bounds.top());
        raster.drawPicture(recording);
        tile = surface->makeImageSnapshot();
        if (!tile || (device.isValid() && !tile->isTextureBacked())) {
            tile.reset();
            return drawFallback();
        }
    }
    constexpr std::size_t kMinimumGpuBatch = 16;
    if (device.isValid() && visibleCount >= kMinimumGpuBatch) {
        std::vector<SkCanvas::ImageSetEntry> entries;
        entries.reserve(visibleCount);
        for (const auto& item : work) {
            const auto& tile = tiles_[item.index_];
            entries.emplace_back(
                tile,
                SkRect::MakeIWH(tile->width(), tile->height()),
                item.destination_,
                1.f,
                SkCanvas::kNone_QuadAAFlags);
        }
        canvas.experimental_DrawEdgeAAImageSet(
            entries.data(), static_cast<int>(entries.size()), nullptr, nullptr, SkSamplingOptions{});
    } else {
        for (const auto& item : work) {
            canvas.drawImageRect(tiles_[item.index_], item.destination_, SkSamplingOptions{}, nullptr);
        }
    }
    return true;
}

/**
 * @brief Count resident tile textures for rendering diagnostics.
 * @return Number of cached images backed by the GPU.
 */
std::size_t TileCache::GetResidentTextureCount() const noexcept {
    return std::ranges::count_if(
        tiles_, [](const auto& tile) { return tile && tile->isTextureBacked(); });
}

}
