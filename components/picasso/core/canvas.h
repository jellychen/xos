/**
 * @file canvas.h
 * @brief Stateful immediate drawing interface for CPU and GPU targets.
 */

#ifndef XOS_PICASSO_CORE_CANVAS_H
#define XOS_PICASSO_CORE_CANVAS_H

#if defined(XOS_PICASSO_HAS_XPU)
#include "../xpu/backend/host-context.h"
#include "../xpu/backend/unsupported-operation.h"
#endif

#include "blend-operator.h"
#include "canvas-info.h"
#include "gradient.h"
#include "paint.h"
#include "window-surface.h"
#include "../geometry/affine.h"
#include "../geometry/antialias.h"
#include "../geometry/fill-rule.h"
#include "../geometry/raster-bounds.h"
#include "../geometry/rect.h"
#include "../geometry/region.h"
#include "../geometry/stroke-style.h"
#include "../images/image.h"
#include "../images/image-filter.h"

#if defined(XOS_PICASSO_HAS_FONTS)
#include "../font/text-layout.h"
#endif

#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace XOS::Picasso {

#if defined(XOS_PICASSO_HAS_XPU)
namespace Xpu::Detail {
class Renderer;
}
#endif

class CanvasRecorder;
class ImageSnapshot;

namespace Detail {
class CoverageCache;
class StrokeCache;
class SolidTileCache;
class SvgCanvasScope;
}

/**
 * @brief Public drawing interface for a fixed CPU raster or hardware render target.
 * @details A GPU canvas rejects unsupported rendering via Xpu::UnsupportedOperation.
 * Only Target(), Readback() and explicit exports request a copy back to the host.
 * The target must outlive the canvas. Drawing and state changes require
 * caller synchronization when shared across threads. Gradients use device space by default.
 */
class Canvas {
public:

    /**
     * @brief Initializes the drawing state with identity transform and full clip.
     * @param image Borrowed target that outlives this canvas.
     */
    explicit Canvas(Image& image) noexcept;

#if defined(XOS_PICASSO_HAS_XPU)
    /**
     * @brief Create an offscreen GPU canvas.
     * @details The selected renderer owns all pixel operations for its lifetime.
     * Drawing methods throw Xpu::UnsupportedOperation for missing device features.
     * @param width Positive pixel width.
     * @param height Positive pixel height.
     * @param backend Requested API.
     * @throws std::invalid_argument For invalid dimensions.
     * @throws std::runtime_error If GPU initialization fails.
     */
    Canvas(int width, int height, Xpu::Backend backend = Xpu::Backend::AUTOMATIC)
        : Canvas(width, height, Xpu::HostContext{backend}) {
    }

    /**
     * @brief Reuse a graphics environment on the caller's submission thread.
     * @param width Horizontal pixels.
     * @param height Vertical pixels.
     * @param host Matching native handles valid through canvas destruction.
     * @throws std::invalid_argument For inconsistent dimensions or handles.
     * @throws std::runtime_error If initialization fails.
     */
    Canvas(int width, int height, const Xpu::HostContext& host);

    /**
     * @brief Rebind required GLES state on the next submission after external GL calls.
     */
    void ResetStatus() noexcept;

    /**
     * @brief Host spelling for the GLES state invalidation hook.
     */
    void resetStatus() noexcept {
        ResetStatus();
    }

    /**
     * @brief Query the active adapter API.
     * @return Device API or no value for a software canvas.
     */
    [[nodiscard]] std::optional<Xpu::Backend> GetBackend() const noexcept;

    /**
     * @brief Count native offscreen layers entered since canvas creation.
     * @return Cumulative render target switches including isolated empty groups.
     */
    [[nodiscard]] std::size_t DeviceLayerCount() const noexcept {
        return device_layers_;
    }

    /**
     * @brief Submit pending draws and synchronize the queue.
     * @throws std::runtime_error On GPU failure.
     */
    void Wait();

    /**
     * @brief Submit and read back the full target.
     * @return Owned premultiplied ARGB snapshot.
     * @throws std::runtime_error On GPU failure.
     */
    [[nodiscard]] std::unique_ptr<Image> Readback();
#endif

    /**
     * @brief Transfers the canvas, its drawing state and any saved layers.
     * @param other Canvas to move from.
     */
    Canvas(Canvas&& other) noexcept;

    /**
     * @brief Replaces the canvas with a moved drawing target and state stack.
     * @param other Canvas to move from.
     * @return This canvas.
     */
    Canvas& operator=(Canvas&& other) noexcept;

    /**
     * @brief Releases owned targets and any outstanding offscreen layers.
     */
    ~Canvas();

    /**
     * @brief Creates an owned raster canvas for a window's current device-pixel extent.
     * @param surface Window adapter borrowed until the canvas is destroyed.
     * @return Canvas whose Flush submits the rendered image to the window.
     */
    [[nodiscard]] static Canvas ForWindow(WindowSurface& surface);

    /**
     * @brief Takes ownership of a presentation adapter.
     * @param surface Non-null window or display adapter.
     * @return Canvas whose Flush submits through the owned adapter.
     */
    [[nodiscard]] static Canvas ForWindow(std::unique_ptr<WindowSurface> surface);

    /**
     * @brief Uses writable native premultiplied ARGB32 pixels directly, without a copy.
     * @param width Image width.
     * @param height Image height.
     * @param pixels Tightly packed pixels borrowed until the canvas is destroyed.
     * @return Canvas drawing directly into the supplied pixels.
     */
    [[nodiscard]] static Canvas ForMemory(int width, int height, std::span<std::uint32_t> pixels);

    /**
     * @brief Imports writable strided pixels and retains the buffer for submission.
     * @param pixels External storage borrowed until the canvas is destroyed.
     * @return Canvas whose Flush exports the selected format into the buffer.
     */
    [[nodiscard]] static Canvas ForMemory(PixelBuffer pixels);

    /**
     * @brief Submits pending GPU work or presents to a window or external strided buffer.
     */
    void Flush();

    /**
     * @brief Borrows the current native raster before any presentation conversion.
     * @details A recording or GPU canvas materializes the current root pixels on demand.
     * @return Borrowed image. A recording preview is invalidated by Finish or destruction.
     */
    [[nodiscard]] const Image& Target() const;

    /**
     * @brief Reads the width of the native raster.
     * @return Width in device pixels.
     */
    [[nodiscard]] int Width() const noexcept;

    /**
     * @brief Reads the height of the native raster.
     * @return Height in device pixels.
     */
    [[nodiscard]] int Height() const noexcept;

    /**
     * @brief Reports native raster layout and separately negotiated output metadata.
     * @return Current canvas information.
     */
    [[nodiscard]] CanvasInfo GetInfo() const;

    /**
     * @brief Records physical subpixel metadata supplied by the presentation host.
     * @param order Arrangement independent of the raster pixel format.
     */
    void SetSubpixelOrder(SubpixelOrder order) noexcept;

    /**
     * @brief Checks whether the canvas has an explicit device-space clip.
     * @return Whether the current draw state is path-clipped.
     */
    [[nodiscard]] bool HasClip() const noexcept;

    /**
     * @brief Reads the current user-to-device mapping.
     * @return Affine transform value.
     */
    [[nodiscard]] Affine GetTransform() const noexcept;

    /**
     * @brief Encodes the current frame as PNG without presenting it.
     * @return Encoded PNG bytes.
     */
    [[nodiscard]] std::vector<std::uint8_t> EncodePng() const;

#if defined(XOS_PICASSO_HAS_FILE_IO)
    /**
     * @brief Saves the current canvas image to a PNG file.
     * @param path Destination path.
     */
    void SavePng(const std::filesystem::path& path) const;
#endif

    /**
     * @brief Draws a path with a supplied fill or stroke paint.
     * @param path Geometry in user coordinates.
     * @param paint Source, coverage, blend and stroke configuration.
     */
    void Draw(const Path& path, const Paint& paint = {});

#if defined(XOS_PICASSO_HAS_FONTS)
    /**
     * @brief Draws a UTF-8 string, wrapping and aligning according to the supplied options.
     * @param text UTF-8 bytes borrowed during the call.
     * @param baseline Left origin and first baseline in user coordinates.
     * @param cache Glyph cache of the chosen font.
     * @param paint Fill, stroke, color, gradient and compositing settings.
     * @param options Font size, maximum width and optional baseline spacing.
     */
    void DrawText(
        std::string_view   text,
        Point              baseline,
        GlyphCache&        cache,
        const Paint&       paint   = {},
        const TextOptions& options = {});

    /**
     * @brief Draws reusable text geometry as one paint operation.
     * @param layout Previously measured text.
     * @param baseline First baseline in user coordinates.
     * @param paint Rendering options applied to the complete text.
     */
    void DrawText(const TextLayout& layout, Point baseline, const Paint& paint = {});
#endif

    /**
     * @brief Draws a translated instance of a path with the current transform and clip.
     * @param path Geometry in user coordinates before placement.
     * @param offset Additional translation in user coordinates.
     * @param paint Rendering settings for the instance.
     */
    void Draw(const Path& path, Point offset, const Paint& paint);

    /**
     * @brief Draws a rectangle with explicit paint, honoring its fill or stroke style.
     * @param rectangle Geometry in user coordinates.
     * @param paint Configuration for this draw.
     */
    void DrawRect(Rect rectangle, const Paint& paint = {});

    /**
     * @brief Draws an integer-aligned rectangle, clipping wide endpoints to the raster.
     * @param x Left in user coordinates.
     * @param y Top in user coordinates.
     * @param width Positive horizontal extent; zero or negative skips the draw.
     * @param height Positive vertical extent; zero or negative skips the draw.
     * @param paint Configuration for this draw.
     */
    void DrawRect(int x, int y, int width, int height, const Paint& paint = {});

    /**
     * @brief Pushes the current transformation and clip, sharing immutable clip geometry.
     */
    void Save();

    /**
     * @brief Starts an isolated layer covering the current clip or target.
     * @param paint Opacity, compositing, color filter and optional blurs retained until Restore.
     */
    void SaveLayer(const Paint& paint = {});

    /**
     * @brief Starts an isolated layer with an explicit local-space output boundary.
     * @details The saved clip and transformed boundary are applied when the layer is restored.
     * Content between SaveLayer and Restore uses the current transform and any added clips.
     * Backdrop blur samples the parent raster and content blur samples the isolated layer.
     * @param bounds Nonnegative extent in user coordinates.
     * @param paint Opacity, compositing, color filter and optional blurs retained until Restore.
     * @throws std::invalid_argument If the bounds are negative or outside the path domain.
     */
    void SaveLayer(Rect bounds, const Paint& paint = {});

    /**
     * @brief Restores the most recently saved transform and clip, compositing any layer.
     * @return Whether a saved state was available.
     */
    bool Restore();

    /**
     * @brief Replaces the user-to-device transformation.
     * @param transform New mapping. The current clip remains in device coordinates.
     */
    void SetTransform(const Affine& transform) noexcept;

    /**
     * @brief Restores the identity user-to-device matrix in the current drawing state.
     * @details Existing clips stay in device coordinates. Restore can recover a saved transform.
     */
    void ResetTransform() noexcept;

    /**
     * @brief Prepends a transformation to current user coordinates.
     * @param transform Mapping performed before the existing user-to-device mapping.
     */
    void Concat(const Affine& transform) noexcept;

    /**
     * @brief Replaces every target pixel, independent of the drawing state.
     * @param color Premultiplied ARGB replacement, transparent by default.
     */
    void Clear(std::uint32_t color = 0);

    /**
     * @brief Paints the active clip using the source, opacity and blend operation.
     * @param paint Solid or gradient paint. Stroke settings have no effect.
     */
    void DrawPaint(const Paint& paint = {});

    /**
     * @brief Composites a paint through a transformed image's alpha channel.
     * @param mask Premultiplied image supplying alpha. Pixels outside are transparent.
     * @param origin Position of the mask in user coordinates.
     * @param paint Solid or gradient source, filtering, opacity and blend operation.
     */
    void DrawMask(const Image& mask, Point origin = {}, const Paint& paint = {});

    /**
     * @brief Read the filtered alpha of an immutable mask at the requested origin.
     * @param mask Source snapshot shared with recorded commands.
     * @param origin Mask origin in user coordinates.
     * @param paint Source effects, tint, sampling and compositing settings.
     */
    void DrawMask(const ImageSnapshot& mask, Point origin = {}, const Paint& paint = {});

    /**
     * @brief Intersects the current clip with a path transformed at the time of the call.
     * @param path Closed or implicitly closed clipping geometry in user coordinates.
     * @param rule Interior rule for the clipping geometry.
     * @param tolerance Maximum control deviation in device pixels.
     */
    void Clip(const Path& path, FillRule rule = FillRule::PATH, double tolerance = 0.1);

    /**
     * @brief Intersects the current clip using explicit fill and coverage settings.
     * @param path Clipping geometry in user coordinates.
     * @param paint Fill rule, curve tolerance, and antialiasing used to establish the clip.
     * @details Binary coverage snaps the clip to complete pixels at clip time.
     */
    void Clip(const Path& path, const Paint& paint);

    /**
     * @brief Resets clipping to the entire target image.
     */
    void ResetClip();

    /**
     * @brief Draws the region in user space using the current transform, clip and paint.
     * @param region Pixel set. Strokes follow exterior and hole contours.
     * @param paint Rendering options.
     */
    void DrawRegion(const Region& region, const Paint& paint = {});

    /**
     * @brief Replaces only the specified device pixels inside the current clip.
     * @param region Damage in root device coordinates, independent of the current transform.
     * @param color Premultiplied native ARGB, transparent black by default.
     */
    void Clear(const Region& region, std::uint32_t color = 0);

    /**
     * @brief Intersects the active clip with a binary region in root device coordinates.
     * @param region Damage or clipping region. Save and Restore preserve this clip.
     */
    void Clip(const Region& region);

    /**
     * @brief Draws an image using the transform, clip, and sampling and blend settings from paint.
     * @param image Image borrowed for the draw. An overlapping target uses a snapshot.
     * @param origin Destination position of its upper-left corner in user units.
     * @param paint Blend, coverage, sampling and opacity settings.
     */
    void DrawImage(const Image& image, Point origin = {}, const Paint& paint = {});

    /**
     * @brief Draws captured pixels, sharing their storage when recording commands.
     * @param image Immutable source retained by recorded draws.
     * @param origin Destination position in user units.
     * @param paint Sampling and compositing settings.
     */
    void DrawImage(const ImageSnapshot& image, Point origin = {}, const Paint& paint = {});

private:

#if defined(XOS_PICASSO_HAS_XPU)
    /**
     * @brief Submit an analytic paint, mask or mapped image without producing a CPU source tile.
     * @param shape Optional user-space outline, or null for a full clip.
     * @param rule Fill convention of the input shape.
     * @param placement Transform into the current attachment.
     * @param paint Source settings and compositing operator.
     * @param image Optional borrowed bitmap or mask.
     * @param origin Position of its top left corner in user coordinates.
     * @param mask Interpret the image as coverage for a solid paint.
     * @throws Xpu::UnsupportedOperation If the device lacks the required sampling pipeline.
     * @throws std::runtime_error If command or resource creation fails.
     */
    void DrawDevicePaint(
        const Path*   shape,
        FillRule      rule,
        const Affine& placement,
        const Paint&  paint,
        const Image*  image  = nullptr,
        Point         origin = {},
        bool          mask   = false);

    /**
     * @brief Submit an eligible solid rectangle or route complex geometry through Draw.
     * @param rectangle User-space rectangle.
     * @param paint Shared Picasso source and stroke settings.
     * @throws std::invalid_argument On invalid geometry.
     */
    void DrawDeviceRect(Rect rectangle, const Paint& paint);

    /**
     * @brief Optional hardware queue owned for the lifetime of the canvas.
     */
    std::unique_ptr<Xpu::Detail::Renderer> root_;

    /**
     * @brief Reusable host snapshot allocated only for an explicit Target request.
     */
    mutable std::unique_ptr<Image> snapshot_;

    /**
     * @brief Active attachment borrowed from the root or its retained child chain.
     */
    Xpu::Detail::Renderer* device_ = nullptr;

    /**
     * @brief Number of offscreen passes actually created on the device.
     */
    std::size_t device_layers_ = 0;

#endif

    friend class Platform;
    friend class CanvasRecorder;
    friend class CanvasPicture;

    friend class Detail::SvgCanvasScope;

    /**
     * @brief Composites an image mask or constant opacity over the active clip.
     * @param mask Optional alpha source borrowed for this draw.
     * @param origin Mask origin in user coordinates.
     * @param paint Source and compositing settings.
     * @param offset Device origin of a cropped upload tile, zero for direct painting.
     */
    void DrawMasked(const Image* mask, Point origin, const Paint& paint, Point offset = {});

    /**
     * @brief Restores saved drawing state without compositing an unfinished layer.
     * @pre The current operation owns the top saved state.
     */
    void DiscardState() noexcept;

    /**
     * @brief Constructs a canvas that owns its internal image.
     * @param owned Native image, possibly wrapping borrowed pixel storage.
     * @param output Optional external strided buffer updated by Flush.
     * @param window Optional window presentation adapter.
     * @param ownedWindow Optional ownership of that same adapter.
     */
    Canvas(
        std::unique_ptr<Image>         owned,
        std::optional<PixelBuffer>     output,
        WindowSurface*                 window,
        std::unique_ptr<WindowSurface> ownedWindow = {}) noexcept;

    /**
     * @brief Current transform, optional local clip, and raster origin.
     */
    struct State {
        /**
         * @brief Mapping from user coordinates to root device coordinates.
         */
        Affine transform_{};

        /**
         * @brief Normalized clip in active raster coordinates.
         */
        std::shared_ptr<const Path> clip_;

        /**
         * @brief Exact pixel bounds when the normalized clip is an integer rectangle or empty.
         */
        std::optional<Detail::RasterBounds> rect_clip_;

        /**
         * @brief Exact raster-local bands when the complete clip is an integer region.
         */
        std::optional<Region> region_clip_;

        /**
         * @brief Origin of the active raster in root device coordinates.
         */
        Point origin_;
    };

    class Layer;

    /**
     * @brief Saved state with a layer only for an isolated save.
     */
    using SaveRecord = std::pair<State, std::unique_ptr<Layer>>;

    /**
     * @brief Maps drawing coordinates into the active raster.
     * @return Transform with the active layer origin subtracted.
     */
    [[nodiscard]] Affine RasterTransform() const noexcept;

    /**
     * @brief Paints a path using a resolved user-to-raster placement.
     * @param path Geometry in user coordinates.
     * @param paint Source and rendering settings.
     * @param placement Complete transformation into the active raster.
     * @param immutable Optional owner of an immutable source path for safe tile reuse.
     */
    void DrawPlaced(
        const Path&                        path,
        const Paint&                       paint,
        const Affine&                      placement,
        const std::shared_ptr<const Path>& immutable = {});

    /**
     * @brief Intersects the current clip with a path already in raster coordinates.
     * @param source Device-space clipping geometry.
     * @param rule Interior rule of the supplied geometry.
     * @param tolerance Maximum permitted curve deviation in pixels.
     */
    void IntersectClip(const Path& source, FillRule rule, double tolerance);

    /**
     * @brief Captures an exact raster-local pixel clip for direct spans and general geometry.
     * @param local Canonical region transferred into the current save state.
     */
    void SetRegionClip(Region local);

    /**
     * @brief Returns the raster extent after applying any exact integer clip.
     * @return Pixel bounds contained by the active image.
     */
    [[nodiscard]] Detail::RasterBounds RasterClip() const noexcept;

    /**
     * @brief Borrows a geometric clip that cannot be applied using pixel bounds alone.
     * @return Clip in raster coordinates, or null when pixel bounds suffice.
     */
    [[nodiscard]] const Path* PathClip();

    /**
     * @brief Resolve the complete clip only when a vector operation needs the perimeter.
     * @return Shared device outline, or null when no clip is active.
     */
    [[nodiscard]] const std::shared_ptr<const Path>& ClipOutline();

    /**
     * @brief Captures a cropped offscreen layer and any backdrop required for it.
     * @param bounds Optional output boundary in user coordinates.
     * @param paint Settings copied into the layer.
     */
    void BeginLayer(std::optional<Rect> bounds, const Paint& paint);

    /**
     * @brief Composites a saved layer into its parent.
     * @param record Layer and output clip retained by the save stack.
     */
    void CompositeLayer(const Layer& record);

    /**
     * @brief Optional command sink for the Canvas owned by a recorder.
     */
    CanvasRecorder* recorder_ = nullptr;

    /**
     * @brief Optional owned image, including a wrapper around borrowed pixels.
     */
    std::unique_ptr<Image> owned_;

    /**
     * @brief Retains the native mapping and releases its write lock when the canvas is destroyed.
     */
    std::shared_ptr<void> mapping_;

    /**
     * @brief Root raster presented or exported by the canvas.
     */
    Image* image_;

    /**
     * @brief Current draw target, either the root image or a saved layer.
     */
    Image* raster_;

    /**
     * @brief Optional borrowed pixel layout that receives converted pixels on Flush.
     */
    std::optional<PixelBuffer> output_;

    /**
     * @brief Optional native or external display adapter that receives each frame.
     */
    WindowSurface* window_ = nullptr;

    /**
     * @brief Optional ownership of the active window adapter.
     */
    std::unique_ptr<WindowSurface> owned_window_;

    /**
     * @brief Optional display arrangement override supplied by the canvas owner.
     */
    std::optional<SubpixelOrder> subpixel_order_;

    /**
     * @brief Lazily allocated, bounded scan conversion cache when enabled.
     */
    std::unique_ptr<Detail::CoverageCache> coverage_cache_;

    /**
     * @brief Lazily retained outline for a recently stroked user-space path.
     */
    std::unique_ptr<Detail::StrokeCache> stroke_cache_;

    /**
     * @brief Small reusable tiles for repeated solid source-over paths.
     */
    std::unique_ptr<Detail::SolidTileCache> solid_tiles_;

    /**
     * @brief Current transform, clip, and active raster origin.
     */
    State state_;

    /**
     * @brief Nested saves and offscreen layers restored in reverse order.
     */
    std::vector<SaveRecord> saved_;
};

}

#endif
