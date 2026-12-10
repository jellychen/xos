/**
 * @file tile-cache.cc
 * @brief Replays cached drawings into clipped, DPI-aware Skia raster tiles.
 */

#include "tile-cache.h"

#include "common/container/inlined-vector.h"
#include "renderer/paint-device-transform.h"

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
     * @brief First partial update rectangle in the frame's physical damage list.
     */
    std::size_t patch_begin_;

    /**
     * @brief Number of rectangles to clear and replay within this resident tile.
     */
    std::size_t patch_count_;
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
        // A revision with unknown damage will discard the grid on the next paint.
        damage_revision_.reset();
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
                dirty_tiles_[index].Add(changed);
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
    if (PaintDeviceTransform::IsRecording(canvas)) {
        // Keep nested content in the outer picture so all pixel widths use its true scale.
        return false;
    }
    const auto matrix = canvas.getLocalToDeviceAs3x3();
    const auto scaleX = matrix.getScaleX();
    const auto scaleY = matrix.getScaleY();
    if (!matrix.isScaleTranslate() || !matrix.isFinite() || scaleX <= 0 || scaleY <= 0) {
        return false;
    }
    const auto originX = matrix.getTranslateX() + bounds.left() * scaleX;
    const auto originY = matrix.getTranslateY() + bounds.top() * scaleY;
    const auto pixelX  = std::floor(originX);
    const auto pixelY  = std::floor(originY);
    const auto phaseX  = originX - pixelX;
    const auto phaseY  = originY - pixelY;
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
    const bool largeGrid = coarseCount > kSmallGridLimit;
    const bool fine      = largeGrid && fineCount <= kFineGridLimit;
    const auto edge      = fine ? kFineTileEdge : kTileEdge;
    const auto rows      = CountTiles(size.height(), edge);
    const auto cols      = CountTiles(size.width(), edge);
    if (!fine && coarseCount > max_tiles_) {
        return false;
    }
    const auto  info    = canvas.imageInfo();
    const auto  color   = info.refColorSpace();
    const auto* context = GrAsDirectContext(canvas.recordingContext());
    const auto  device  = context ? context->directContextID() : GrDirectContext::DirectContextID{};
    // Match native 32-bit targets to avoid channel conversion when composing tiles.
    // Ganesh's D3D12 backend requires RGBA8 even when the native swap chain is BGRA.
    auto tileColorType = info.colorType();
#if !defined(XOS_UI_APPKIT)
    if (context && context->backend() == GrBackendApi::kDirect3D) {
        tileColorType = kRGBA_8888_SkColorType;
    }
#endif
    if (tileColorType != kBGRA_8888_SkColorType && tileColorType != kRGBA_8888_SkColorType) {
        tileColorType = kN32_SkColorType;
    }
    SkAutoCanvasRestore restore(&canvas, true);
    if (device.isValid()) {
        // Ganesh GL breaks vertical ties from the bottom-left framebuffer origin.
#if defined(XOS_UI_APPKIT)
        constexpr bool gl = false;  // AppKit submits Metal or CPU surfaces.
#else
        const bool gl = context->backend() == GrBackendApi::kOpenGL;
#endif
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
    auto tileRange = SkIRect::MakeWH(cols, rows);
    if (largeGrid) {
        // Tiles align to whole device pixels. Use the device clip directly so the padding
        // from getLocalClipBounds() cannot pull in a tile across an aligned edge.
        const auto clip     = canvas.getDeviceClipBounds();
        const auto gridEdge = [](int position, float origin, int limit) {
            return static_cast<int>(
                std::clamp(static_cast<double>(position) - origin, 0., static_cast<double>(limit)));
        };
        const auto pixels = SkIRect::MakeLTRB(
            gridEdge(clip.left(), pixelX, size.width()),
            gridEdge(clip.top(), pixelY, size.height()),
            gridEdge(clip.right(), pixelX, size.width()),
            gridEdge(clip.bottom(), pixelY, size.height()));
        if (pixels.isEmpty()) {
            return true;
        }
        tileRange = SkIRect::MakeLTRB(
            pixels.left() / edge,
            pixels.top() / edge,
            CountTiles(pixels.right(), edge),
            CountTiles(pixels.bottom(), edge));
    }
    const auto visibleCapacity = tileRange.width() * tileRange.height();
    const bool clipped         = largeGrid && visibleCapacity * 2 < rows * cols;
    const auto count           = static_cast<std::size_t>(rows * cols);
    const bool matchesGrid     = tiles_.size() == count && size_ == size && bounds_ == bounds &&
                             scale_x_ == scaleX && scale_y_ == scaleY && phase_x_ == phaseX &&
                             phase_y_ == phaseY && color_type_ == tileColorType &&
                             SkColorSpace::Equals(color_space_.get(), color.get());
    const bool partial = matchesGrid && revision_ != revision && damage_revision_ == revision;
    if (matchesGrid && !partial && (picture_ || clipped) && revision_ != revision &&
        !reused_recording_ && deferred_revision_ != revision) {
        auto logicalClip = bounds;
        if (clipped) {
            logicalClip = canvas.getLocalClipBounds();
            if (!logicalClip.isFinite() || !logicalClip.intersect(bounds)) {
                return false;
            }
        }
        // Updating content before it can reuse a recording makes immediate drawing cheaper.
        deferred_revision_ = revision;
        std::ranges::fill(tiles_, Tile{});
        paint(
            canvas, clipped ? std::span<const SkRect>(&logicalClip, 1) : std::span<const SkRect>());
        return true;
    }
    if (!matchesGrid || (revision_ != revision && !partial)) {
        picture_.reset();
        if (!clipped) {
            SkPictureRecorder recorder;
            SkRTreeFactory    hierarchy;
            auto& drawing = *recorder.beginRecording(bounds, largeGrid ? &hierarchy : nullptr);
            const PaintDeviceTransform recordingTransform(drawing, matrix, canvas);
            paint(drawing, {});
            picture_ = recorder.finishRecordingAsPicture();
            if (!picture_) {
                return false;
            }
        }
        tiles_.assign(count, {});
        dirty_tiles_.assign(count, {});
        size_        = size;
        edge_        = edge;
        bounds_      = bounds;
        scale_x_     = scaleX;
        scale_y_     = scaleY;
        phase_x_     = phaseX;
        phase_y_     = phaseY;
        revision_    = revision;
        color_space_ = color;
        color_type_  = tileColorType;
        device_      = device;
        deferred_revision_.reset();
        damage_revision_.reset();
        reused_recording_ = false;
    } else if (!partial) {
        reused_recording_ = true;
    }
    if (device_ != device) {
        // The command recording can be reused to produce images for another device.
        std::ranges::fill(tiles_, Tile{});
        device_ = device;
    }

    if (partial) {
        // The recording represented the whole old scene. Hold on to only its current pixels.
        picture_.reset();
        revision_ = revision;
        damage_revision_.reset();
        deferred_revision_.reset();
    }

    // Determine missing visible tiles first. Record their shared clipped scene once so
    // descendants crossing a tile boundary are visited by at most one recording pass.
    std::array<VisibleTile, max_tiles_> visible;
    Common::InlinedVector<SkRect, 16>    missingTiles;
    Common::InlinedVector<SkIRect, 16>   patches;
    std::size_t                         visibleCount = 0;
    auto                                missing      = SkRect::MakeEmpty();
    const auto                          toLogical    = [&](const SkIRect& rect) {
        return SkRect::MakeLTRB(
                   (rect.left() - phaseX) / scaleX,
                   (rect.top() - phaseY) / scaleY,
                   (rect.right() - phaseX) / scaleX,
                   (rect.bottom() - phaseY) / scaleY)
            .makeOffset(bounds.left(), bounds.top());
    };
    for (int row = tileRange.top(); row < tileRange.bottom(); ++row) {
        for (int col = tileRange.left(); col < tileRange.right(); ++col) {
            const int  index    = row * cols + col;
            const auto tileRect = GetTileRect(index, cols, edge, size);
            const auto dst      = toLogical(tileRect);
            if (canvas.quickReject(dst)) {
                continue;
            }
            const auto& tile    = tiles_[index];
            auto&       pending = dirty_tiles_[index];
            const auto  begin   = patches.size();
            if (!tile.image_) {
                missingTiles.push_back(dst);
                missing.join(dst);
            } else {
                for (const auto& patch : pending.GetRectangles()) {
                    const auto logical = toLogical(patch);
                    patches.push_back(patch);
                    missingTiles.push_back(logical);
                    missing.join(logical);
                }
            }
            // Keep offscreen damage pending across frames. Consume visible damage before
            // recording callbacks can invalidate more content for the next frame.
            pending.Clear();
            visible[visibleCount++] = {index, dst, begin, patches.size() - begin};
        }
    }

    const auto drawFallback = [&] {
        // No dirty pixels were written to the destination. Drop all possibly stale images.
        std::ranges::fill(tiles_, Tile{});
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
            *recorder.beginRecording(missing, missingTiles.size() >= 4 ? &hierarchy : nullptr);
        const PaintDeviceTransform recordingTransform(drawing, matrix, canvas);
        drawing.clipRect(missing);
        paint(drawing, std::span(missingTiles));
        recording = recorder.finishRecordingAsPicture();
        if (!recording) {
            return drawFallback();
        }
    }
    // Populate missing tiles before writing to the destination so failure can draw directly.
    const auto work = std::span(visible).first(visibleCount);
    for (const auto& item : work) {
        auto& tile = tiles_[item.index_];
        if (tile.image_ && !item.patch_count_) {
            continue;
        }
        const auto tileRect = GetTileRect(item.index_, cols, edge, size);
        if (!tile.surface_) {
            tile.surface_ = canvas.makeSurface(
                SkImageInfo::Make(
                    tileRect.width(),
                    tileRect.height(),
                    tileColorType,
                    kPremul_SkAlphaType,
                    color_space_));
            // Reuse a cached texture only on a surface from its own GPU context.
            if (!tile.surface_ || (context && tile.surface_->recordingContext() != context)) {
                return drawFallback();
            }
        }
        // Release this cache's snapshot before writing. Skia preserves an older image if a
        // recorded draw still retains it and otherwise updates the same backing storage.
        tile.image_.reset();
        auto& raster = *tile.surface_->getCanvas();
        const auto repaint = [&](const SkIRect& rect) {
            SkAutoCanvasRestore restoreTile(&raster, true);
            if (rect != tileRect) {
                raster.clipIRect(rect.makeOffset(-tileRect.left(), -tileRect.top()));
            }
            raster.clear(SK_ColorTRANSPARENT);
            raster.translate(phaseX - tileRect.left(), phaseY - tileRect.top());
            raster.scale(scaleX, scaleY);
            raster.translate(-bounds.left(), -bounds.top());
            raster.drawPicture(recording);
        };
        if (!item.patch_count_) {
            repaint(tileRect);
        } else {
            // Replay the shared recording under a rectangular scissor for each disjoint patch.
            for (const auto& patch : std::span(patches).subspan(
                     item.patch_begin_, item.patch_count_)) {
                repaint(patch);
            }
        }
        tile.image_ = tile.surface_->makeImageSnapshot();
        if (!tile.image_ || (device.isValid() && !tile.image_->isTextureBacked())) {
            return drawFallback();
        }
    }
    constexpr std::size_t kMinimumGpuBatch = 16;
    if (device.isValid() && visibleCount >= kMinimumGpuBatch) {
        std::vector<SkCanvas::ImageSetEntry> entries;
        entries.reserve(visibleCount);
        for (const auto& item : work) {
            const auto& tile = tiles_[item.index_].image_;
            entries.emplace_back(
                tile,
                SkRect::MakeIWH(tile->width(), tile->height()),
                item.destination_,
                1.f,
                SkCanvas::kNone_QuadAAFlags);
        }
        canvas.experimental_DrawEdgeAAImageSet(
            entries.data(),
            static_cast<int>(entries.size()),
            nullptr,
            nullptr,
            SkSamplingOptions{});
    } else {
        for (const auto& item : work) {
            canvas.drawImageRect(
                tiles_[item.index_].image_, item.destination_, SkSamplingOptions{}, nullptr);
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
        tiles_, [](const Tile& tile) { return tile.image_ && tile.image_->isTextureBacked(); });
}

}
