/**
 * @file canvas-board.h
 * @brief Declares a canvas that accepts drawing commands before the window paints.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_CANVAS_BOARD_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_CANVAS_BOARD_H

#include "../../../renderer/canvas-layer.h"
#include "../../base/element.h"

#include "include/core/SkPicture.h"

#include <functional>
#include <vector>

namespace XOS::UI {

/**
 * @brief Records drawing on demand and presents the retained content in the UI scene.
 * @details Operate on the UI thread. A successful submission invalidates the window directly.
 */
class CanvasBoard final : public Element {
public:

    /**
     * @brief Records drawing into a borrowed Skia canvas in logical pixels.
     */
    using DrawCallback = std::function<void(SkCanvas*)>;

    /**
     * @brief Create a board with an initially empty command stream and optional layer caching.
     */
    CanvasBoard();

    /**
     * @brief Apply a board-specific or ordinary view attribute.
     * @param name Declarative property name.
     * @param value Borrowed property value.
     * @return True when accepted.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Report logical dimensions, physical backing size and per-axis pixel ratios.
     * @return Parameters from current layout and window geometry.
     */
    [[nodiscard]] CanvasMetrics GetCanvasMetrics() const noexcept;

    /**
     * @brief Append drawing in the current logical viewport.
     * @param draw Callback executed immediately, valid until it returns.
     * @return True after recording and invalidation. An empty viewport requires explicit bounds.
     */
    [[nodiscard]] bool Draw(const DrawCallback& draw);

    /**
     * @brief Append drawing inside explicit bounds, including before layout or attachment.
     * @param damage Local logical recording clip and damage region.
     * @param draw Callback executed immediately, valid until it returns.
     * @return True after recording and invalidation.
     */
    [[nodiscard]] bool Draw(const SkRect& damage, const DrawCallback& draw);

    /**
     * @brief Replace all commands with a new frame in the current logical viewport.
     * @param draw Callback executed immediately, valid until it returns.
     * @return True after replacing the previous frame.
     */
    [[nodiscard]] bool Replace(const DrawCallback& draw);

    /**
     * @brief Replace all commands, optionally preparing the board before attachment.
     * @param bounds Local logical recording clip.
     * @param draw Callback executed immediately, valid until it returns.
     * @return True after replacing the previous frame.
     */
    [[nodiscard]] bool Replace(const SkRect& bounds, const DrawCallback& draw);

    /**
     * @brief Discard all commands and invalidate any previously displayed content.
     * @return True when the board was cleared.
     */
    bool Clear() noexcept;

    /**
     * @brief Select between an offscreen snapshot and direct picture replay.
     * @param enabled True to enable the board's independent layer cache.
     */
    void SetLayerCachingEnabled(bool enabled) noexcept;

    /**
     * @brief Query whether this board retains an independent layer.
     * @return True when caching is enabled.
     */
    [[nodiscard]] bool IsLayerCachingEnabled() const noexcept;

private:

    /**
     * @brief Record a complete submission before changing retained content.
     * @param bounds Local logical recording clip.
     * @param draw Synchronous recording function.
     * @param replace True to discard earlier commands after recording.
     * @return True when the submitted picture was retained for paint.
     */
    bool Record(const SkRect& bounds, const DrawCallback& draw, bool replace);

    /**
     * @brief Paint the current picture sequence directly or composite the retained layer.
     * @param canvas Skia scene destination.
     * @param bounds Local logical layout bounds.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Replay committed batches in the order they were submitted.
     * @param canvas Logical-pixel destination.
     * @param first Index of the first batch that needs replay.
     */
    void Replay(SkCanvas& canvas, std::size_t first) const;

    /**
     * @brief Committed drawing batches that can be replayed after a device or DPI change.
     */
    std::vector<sk_sp<SkPicture>> pictures_;

    /**
     * @brief Optional cached image on the current rendering device.
     */
    Detail::CanvasLayer layer_;

    /**
     * @brief Number of committed batches already applied to the current layer.
     */
    std::size_t painted_count_ = 0;

    /**
     * @brief Whether presentation uses an independent offscreen layer.
     */
    bool cache_enabled_ = true;

    /**
     * @brief Whether an application callback is recording the next submission.
     */
    bool recording_ = false;

    /**
     * @brief Whether this board is replaying the last committed content.
     */
    bool painting_ = false;
};

}

#endif
