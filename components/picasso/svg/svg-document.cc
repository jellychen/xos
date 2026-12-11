/**
 * @file svg-document.cc
 * @brief Retained SVG drawing through Canvas paths, clips, and isolated layers.
 */

#include "svg-document.h"

#include "coordinates.h"
#include "number-list.h"
#include "svg-tree.h"
#include "../core/canvas.h"

#include <cmath>
#include <utility>

namespace XOS::Picasso {
namespace Detail {

/**
 * @brief Restores an SVG canvas state and abandons an unfinished layer during unwinding.
 */
class SvgCanvasScope {
public:

    /**
     * @brief Begins tracking a draw without changing any state yet.
     * @param canvas Target used for the draw.
     */
    explicit SvgCanvasScope(Canvas& canvas) noexcept : canvas_(canvas) {
    }

    /**
     * @brief Discards any open states if clipping, drawing, or compositing failed.
     */
    ~SvgCanvasScope() {
        while (depth_ != 0) {
            canvas_.DiscardState();
            --depth_;
        }
    }

    /**
     * @brief Saves transformation and clip state before modifying them.
     */
    void Save() {
        canvas_.Save();
        ++depth_;
    }

    /**
     * @brief Isolates a group that needs one opacity operation after all its draws.
     * @param opacity Group opacity in [0, 255].
     */
    void BeginOpacity(std::uint8_t opacity) {
        Paint paint;
        paint.SetOpacity(opacity);
        canvas_.SaveLayer(paint);
        ++depth_;
    }

    /**
     * @brief Composes the completed layer and restores states in drawing order.
     */
    void Finish() {
        while (depth_ != 0) {
            canvas_.Restore();
            --depth_;
        }
    }

private:

    /**
     * @brief Borrowed target canvas whose states were pushed by this scope.
     */
    Canvas& canvas_;

    /**
     * @brief Number of saved states still owned by the scope.
     */
    unsigned depth_ = 0;
};
}

namespace {

/**
 * @brief Draws a local SVG operation followed by its ordered children.
 * @param canvas Borrowed draw target in the parent's coordinate system.
 * @param node Retained vector drawing or group.
 */
void DrawNode(Canvas& canvas, const Detail::SvgNode& node) {
    if (node.opacity_ == 0 || (!node.fill_ && !node.stroke_ && node.children_.empty())) {
        return;
    }
    const bool transformed = !node.transform_.IsIdentity();
    if (transformed && !node.transform_.Inverse()) {
        return;
    }
    Detail::SvgCanvasScope scope(canvas);
    if (transformed || node.clip_) {
        scope.Save();
        if (transformed) {
            canvas.Concat(node.transform_);
        }
        if (node.clip_) {
            canvas.Clip(*node.clip_, node.clip_rule_);
        }
    }
    if (node.opacity_ != 255) {
        scope.BeginOpacity(node.opacity_);
    }
    if (node.fill_) {
        canvas.Draw(node.path_, *node.fill_);
    }
    if (node.stroke_) {
        canvas.Draw(node.path_, *node.stroke_);
    }
    for (const auto& child : node.children_) {
        DrawNode(canvas, child);
    }
    scope.Finish();
}

}

/**
 * @brief Creates a document from its compiled representation.
 * @param tree Render tree with ownership transferred to the document.
 */
SvgDocument::SvgDocument(std::unique_ptr<Detail::SvgTree> tree) noexcept : tree_(std::move(tree)) {
}

/**
 * @brief Moves the document including its compiled rendering data.
 * @param other Document to move from, leaving it empty.
 */
SvgDocument::SvgDocument(SvgDocument&& other) noexcept = default;

/**
 * @brief Replaces the document's tree with another document's tree.
 * @param other Document to move from, leaving it empty.
 * @return This document.
 */
SvgDocument& SvgDocument::operator=(SvgDocument&& other) noexcept = default;

/**
 * @brief Releases the native paths, styles, and viewport.
 */
SvgDocument::~SvgDocument() = default;

/**
 * @brief Compiles UTF-8 XML into a reusable CPU drawing.
 * @param source SVG XML that remains valid for the duration of parsing.
 * @return Owning document.
 */
SvgDocument SvgDocument::Parse(std::string_view source) {
    return SvgDocument(Detail::CompileSvg(source));
}

/**
 * @brief Fits and clips the compiled drawing inside the requested rectangle.
 * @param canvas Borrowed drawing target.
 * @param viewport Destination in user units.
 */
void SvgDocument::Draw(Canvas& canvas, Rect viewport) const {
    if (!(viewport.width_ >= 0.0 && viewport.height_ >= 0.0 && std::isfinite(viewport.width_) &&
          std::isfinite(viewport.height_) && std::isfinite(viewport.x_) &&
          std::isfinite(viewport.y_))) {
        Detail::InvalidSvg("SVG destination viewport must be finite and nonnegative in size");
    }
    if (!tree_ || viewport.width_ == 0.0 || viewport.height_ == 0.0 || tree_->box_.width_ == 0.0 ||
        tree_->box_.height_ == 0.0) {
        return;
    }
    Path clip;
    clip.AddRectangle({viewport.x_, viewport.y_}, viewport.width_, viewport.height_);
    const auto placement = Detail::FitSvgViewport(
        tree_->box_, viewport, tree_->has_view_box_ ? std::string_view(tree_->aspect_) : "none");
    Detail::SvgCanvasScope scope(canvas);
    scope.Save();
    canvas.Clip(clip);
    canvas.Concat(placement);
    DrawNode(canvas, tree_->root_);
    scope.Finish();
}

/**
 * @brief Draws across the target's current extent.
 * @param canvas Drawing target using its current user coordinate system.
 */
void SvgDocument::Draw(Canvas& canvas) const {
    Draw(canvas, {0, 0, static_cast<double>(canvas.Width()), static_cast<double>(canvas.Height())});
}

}
