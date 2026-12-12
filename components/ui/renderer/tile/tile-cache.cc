/**
 * @file tile-cache.cc
 * @brief Replays cached drawings into clipped, DPI-aware Skia raster tiles.
 */

#include "tile-cache.h"

#include "common/functional/scope-exit.h"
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
 * @brief One visible tile requiring new pixels before composition.
 */
struct TileUpdate {
    /**
     * @brief Row-major index into the physical grid.
     */
    int index_;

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

/**
 * @brief Map the device clip directly onto half-open columns and rows of physical tiles.
 * @param clip Destination pixel clip.
 * @param pixelX Grid origin in device pixels along X.
 * @param pixelY Grid origin in device pixels along Y.
 * @param size Physical extent of the grid.
 * @param edge Physical tile edge.
 * @return Visible tile range, empty when the clip misses the grid.
 */
SkIRect
GetVisibleRange(const SkIRect& clip, float pixelX, float pixelY, SkISize size, int edge) noexcept {
    // Tiles align to whole device pixels. Use the device clip directly so the padding
    // from getLocalClipBounds() cannot pull in a tile across an aligned edge.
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
        return SkIRect::MakeEmpty();
    }
    return SkIRect::MakeLTRB(
        pixels.left() / edge,
        pixels.top() / edge,
        CountTiles(pixels.right(), edge),
        CountTiles(pixels.bottom(), edge));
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
                tiles_[index].damage_.Add(changed);
                pending_.set(index);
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
    if (drawing_ || PaintDeviceTransform::IsRecording(canvas)) {
        // Keep nested content in the outer picture so all pixel widths use its true scale.
        return false;
    }
    drawing_ = true;
    const Common::ScopeExit finish([this]() noexcept { drawing_ = false; });
    const auto              matrix = canvas.getLocalToDeviceAs3x3();
    const auto              scaleX = matrix.getScaleX();
    const auto              scaleY = matrix.getScaleY();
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
        canvas.clipRect(
            SkRect::MakeLTRB(
                (snapX(phaseX) - phaseX) / scaleX,
                (snapY(phaseY) - phaseY) / scaleY,
                (snapX(phaseX + bounds.width() * scaleX) - phaseX) / scaleX,
                (snapY(phaseY + bounds.height() * scaleY) - phaseY) / scaleY)
                .makeOffset(bounds.left(), bounds.top()));
    } else {
        canvas.clipRect(bounds);
    }
    const auto tileRange =
        GetVisibleRange(canvas.getDeviceClipBounds(), pixelX, pixelY, size, edge);
    if (tileRange.isEmpty()) {
        return true;
    }
    const auto visibleCapacity = tileRange.width() * tileRange.height();
    const bool clipped         = largeGrid && visibleCapacity * 2 < rows * cols;
    const auto count           = static_cast<std::size_t>(rows * cols);
    const bool matchesGrid =
        tiles_.size() == count && images_.size() == count && size_ == size && bounds_ == bounds &&
        scale_x_ == scaleX && scale_y_ == scaleY && phase_x_ == phaseX && phase_y_ == phaseY &&
        color_type_ == tileColorType && SkColorSpace::Equals(color_space_.get(), color.get());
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
        if (!deferred_revision_) {
            ResetSnapshots(true);
        }
        deferred_revision_ = revision;
        paint(
            canvas, clipped ? std::span<const SkRect>(&logicalClip, 1) : std::span<const SkRect>());
        return true;
    }
    const auto toLogical = [&](const SkIRect& rect) {
        return SkRect::MakeLTRB(
                   (rect.left() - phaseX) / scaleX,
                   (rect.top() - phaseY) / scaleY,
                   (rect.right() - phaseX) / scaleX,
                   (rect.bottom() - phaseY) / scaleY)
            .makeOffset(bounds.left(), bounds.top());
    };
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
        if (!matchesGrid) {
            tiles_.resize(count);
            images_.resize(count);
            for (std::size_t index = 0; index < count; ++index) {
                const auto rect         = GetTileRect(static_cast<int>(index), cols, edge, size);
                images_[index].fSrcRect = SkRect::MakeIWH(rect.width(), rect.height());
                images_[index].fDstRect = toLogical(rect);
            }
        }
        ResetSnapshots(!matchesGrid || device_ != device);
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
        ResetSnapshots(true);
        device_ = device;
    }

    if (partial) {
        // The recording represented the whole old scene. Hold on to only its current pixels.
        picture_.reset();
        revision_ = revision;
        damage_revision_.reset();
        deferred_revision_.reset();
    }

    if (pending_.none()) {
        Composite(canvas, tileRange, cols);
        return true;
    }

    // Determine missing visible tiles first. Record their shared clipped scene once so
    // descendants crossing a tile boundary are visited by at most one recording pass.
    std::array<TileUpdate, max_tiles_> updates;
    recording_regions_.clear();
    frame_patches_.clear();
    Common::ScopeExit rollback([this]() noexcept { ResetSnapshots(false); });
    std::size_t       updateCount = 0;
    auto              missing     = SkRect::MakeEmpty();
    for (int row = tileRange.top(); row < tileRange.bottom(); ++row) {
        for (int col = tileRange.left(); col < tileRange.right(); ++col) {
            const int index = row * cols + col;
            if (!pending_.test(index)) {
                continue;
            }
            auto&      pending = tiles_[index].damage_;
            const auto begin   = frame_patches_.size();
            if (!images_[index].fImage) {
                // A retained whole-scene recording can replay without collecting clip rectangles.
                if (!picture_) {
                    const auto& dst = images_[index].fDstRect;
                    recording_regions_.push_back(dst);
                    missing.join(dst);
                }
            } else {
                for (const auto& patch : pending.GetRectangles()) {
                    const auto logical = toLogical(patch);
                    frame_patches_.push_back(patch);
                    recording_regions_.push_back(logical);
                    missing.join(logical);
                }
            }
            // Keep offscreen damage pending across frames. Consume visible damage before
            // recording callbacks can invalidate more content for the next frame.
            pending.Clear();
            pending_.reset(index);
            updates[updateCount++] = {index, begin, frame_patches_.size() - begin};
        }
    }

    const auto drawFallback = [&] {
        // No dirty pixels were written to the destination. Drop all possibly stale images.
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
        auto&             drawing = *recorder.beginRecording(
            missing, recording_regions_.size() >= 4 ? &hierarchy : nullptr);
        const PaintDeviceTransform recordingTransform(drawing, matrix, canvas);
        drawing.clipRect(missing);
        paint(drawing, std::span(recording_regions_));
        recording = recorder.finishRecordingAsPicture();
        if (!recording) {
            return drawFallback();
        }
    }
    // Populate missing tiles before writing to the destination so failure can draw directly.
    for (const auto& item : std::span(updates).first(updateCount)) {
        auto&      tile     = tiles_[item.index_];
        auto&      snapshot = images_[item.index_].fImage;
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
                tile.surface_.reset();
                return drawFallback();
            }
        }
        // Release this cache's snapshot before writing. Skia preserves an older image if a
        // recorded draw still retains it and otherwise updates the same backing storage.
        snapshot.reset();
        auto&      raster  = *tile.surface_->getCanvas();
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
            for (const auto& patch :
                 std::span(frame_patches_).subspan(item.patch_begin_, item.patch_count_)) {
                repaint(patch);
            }
        }
        snapshot = tile.surface_->makeImageSnapshot();
        if (!snapshot || (device.isValid() && !snapshot->isTextureBacked())) {
            return drawFallback();
        }
    }
    rollback.Release();
    Composite(canvas, tileRange, cols);
    return true;
}

/**
 * @brief Invalidate every snapshot before a full refresh, device change or direct fallback.
 * @param releaseSurfaces Release backing stores if the grid is incompatible or abandoned.
 */
void TileCache::ResetSnapshots(bool releaseSurfaces) noexcept {
    pending_.reset();
    for (std::size_t index = 0; index < images_.size(); ++index) {
        images_[index].fImage.reset();
        auto& tile = tiles_[index];
        tile.damage_.Clear();
        if (releaseSurfaces) {
            tile.surface_.reset();
        }
        pending_.set(index);
    }
}

/**
 * @brief Submit a contiguous GPU batch directly from the grid or draw individual snapshots.
 * @param canvas Active destination.
 * @param range Visible tile columns and rows.
 * @param columns Grid row stride.
 */
void TileCache::Composite(SkCanvas& canvas, const SkIRect& range, int columns) {
    constexpr int kMinimumGpuBatch = 16;
    const int     count            = range.width() * range.height();
    const bool    batch            = device_.isValid() && count >= kMinimumGpuBatch;
    const auto    entries          = std::span(images_);
    if (batch && (range.width() == columns || range.height() == 1)) {
        const auto* first = &entries[range.top() * columns + range.left()];
        canvas.experimental_DrawEdgeAAImageSet(first, count, nullptr, nullptr, SkSamplingOptions{});
        return;
    }
    if (batch) {
        gpu_batch_.clear();
        gpu_batch_.reserve(count);
    }
    for (int row = range.top(); row < range.bottom(); ++row) {
        const auto strip = entries.subspan(row * columns + range.left(), range.width());
        if (batch) {
            gpu_batch_.insert(gpu_batch_.end(), strip.begin(), strip.end());
        } else {
            for (const auto& image : strip) {
                canvas.drawImageRect(
                    image.fImage.get(), image.fDstRect, SkSamplingOptions{}, nullptr);
            }
        }
    }
    if (batch) {
        canvas.experimental_DrawEdgeAAImageSet(
            gpu_batch_.data(), count, nullptr, nullptr, SkSamplingOptions{});
        // Release snapshot references before a later partial write can trigger copy-on-write.
        gpu_batch_.clear();
    }
}

/**
 * @brief Count resident tile textures for rendering diagnostics.
 * @return Number of cached images backed by the GPU.
 */
std::size_t TileCache::GetResidentTextureCount() const noexcept {
    return std::ranges::count_if(
        images_, [](const auto& image) { return image.fImage && image.fImage->isTextureBacked(); });
}

}
