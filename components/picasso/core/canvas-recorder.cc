/**
 * @file canvas-recorder.cc
 * @brief Captures Canvas calls and replays them without depending on the source canvas.
 */

#include "canvas-recorder.h"
#include "recorded-command.h"
#include "failure.h"
#include "../images/image-snapshot.h"

#include <stdexcept>

namespace XOS::Picasso {
using Detail::RecordedCommand;
using Detail::RecordedOp;

/**
 * @brief Creates a command sink with no full-size raster allocation.
 * @param width Recording width within the geometry coordinate range.
 * @param height Recording height within the geometry coordinate range.
 */
CanvasRecorder::CanvasRecorder(int width, int height)
    : width_(width), height_(height), canvas_(empty_) {
    if (width < 0 || height < 0 || width > 1048576 || height > 1048576) {
        Detail::Fail<std::invalid_argument>("Picasso recording extent outside the path domain");
    }
    canvas_.recorder_ = this;
}

/**
 * @brief Releases retained resources and the optional preview raster.
 */
CanvasRecorder::~CanvasRecorder() = default;

/**
 * @brief Appends one operation and updates observable recording state only after allocation.
 * @param command Immutable operands and paint values.
 */
void CanvasRecorder::Add(RecordedCommand command) {
    const auto op   = command.op_;
    command.matrix_ = canvas_.GetTransform();
    if (op == RecordedOp::LAYER) {
        if (const auto* bounds = std::get_if<Rect>(&command.operand_)) {
            if (!(bounds->width_ >= 0 && bounds->height_ >= 0)) {
                Detail::Fail<std::invalid_argument>("Picasso layer bounds must be nonnegative");
            }
        }
    }
    if (op == RecordedOp::SAVE || op == RecordedOp::LAYER) {
        if (saves_.size() == saves_.capacity()) {
            saves_.reserve(saves_.empty() ? 4 : saves_.size() * 2);
        }
    }
    commands_.push_back(std::move(command));
    rectangle_key_ = 0;
    preview_valid_ = false;
    switch (op) {
    case RecordedOp::SAVE:
    case RecordedOp::LAYER:
        saves_.emplace_back(commands_.size() - 1, canvas_.GetTransform(), clipped_);
        if (op == RecordedOp::LAYER) {
            clipped_ = false;
        }
        break;
    case RecordedOp::RESTORE:
        canvas_.state_.transform_ = std::get<1>(saves_.back());
        clipped_                  = std::get<2>(saves_.back());
        saves_.pop_back();
        break;
    case RecordedOp::CLIP_PATH:
    case RecordedOp::CLIP_REGION: clipped_ = true; break;
    case RecordedOp::RESET_CLIP:  clipped_ = false; break;
    default:                      break;
    }
}

/**
 * @brief Stores consecutive solid fills with matching draw settings as ordered geometry.
 * @param rect Integer rectangle in user coordinates.
 * @param paint Original fill or stroke paint.
 */
void CanvasRecorder::AddRectangle(std::array<int, 4> rect, const Paint& paint) {
    using Rects       = std::vector<std::array<int, 4>>;
    std::uint64_t key = 0;
    if (paint.style_ == PaintStyle::FILL && !paint.gradient_ && !paint.pattern_) {
        key = (std::uint64_t{1} << 63) | paint.color_ | (std::uint64_t{paint.opacity_} << 32) |
              (static_cast<std::uint64_t>(paint.operation_) << 40) |
              (static_cast<std::uint64_t>(paint.antialias_) << 48) |
              (static_cast<std::uint64_t>(paint.fill_rule_) << 56);
        if (key == rectangle_key_ && paint.tolerance_ == commands_.back().paint_.tolerance_) {
            auto& last = commands_.back();
            if (auto* run = std::get_if<Rects>(&last.operand_)) {
                run->push_back(rect);
            } else {
                Rects group;
                group.reserve(8);
                group.push_back(std::get<std::array<int, 4>>(last.operand_));
                group.push_back(rect);
                last.operand_ = std::move(group);
            }
            preview_valid_ = false;
            return;
        }
    }
    Add({RecordedOp::INTEGER_RECT, rect, paint});
    rectangle_key_ = key;
}

/**
 * @brief Removes all commands from the latest unfinished scope during exceptional unwinding.
 */
void CanvasRecorder::Discard() noexcept {
    const auto& [mark, transform, clip] = saves_.back();
    commands_.erase(commands_.begin() + mark, commands_.end());
    rectangle_key_            = 0;
    canvas_.state_.transform_ = transform;
    clipped_                  = clip;
    saves_.pop_back();
    preview_valid_ = false;
}

/**
 * @brief Moves the command buffer into an immutable picture and reinitializes recording state.
 * @return Independent picture suitable for repeated or concurrent playback.
 */
CanvasPicture CanvasRecorder::Finish() {
    auto commands = std::make_shared<const std::vector<RecordedCommand>>(std::move(commands_));
    commands_.clear();
    rectangle_key_ = 0;
    saves_.clear();
    canvas_.state_ = {};
    canvas_.subpixel_order_.reset();
    clipped_       = false;
    preview_valid_ = false;
    preview_.reset();
    return CanvasPicture(width_, height_, std::move(commands));
}

/**
 * @brief Replays the current prefix without consuming it.
 * @param target Other canvas receiving the commands.
 */
void CanvasRecorder::Replay(Canvas& target) const {
    if (target.recorder_ == this) {
        Detail::Fail<std::invalid_argument>("Picasso recorder cannot replay into itself");
    }
    Play(commands_, width_, height_, target, true);
}

/**
 * @brief Renders the root pixels of the prefix only when a caller requests a readback.
 * @return Borrowed preview until this recorder is reset or destroyed.
 */
const Image& CanvasRecorder::Preview() const {
    if (!preview_) {
        preview_ = std::make_unique<Image>(width_, height_, 0);
    }
    if (!preview_valid_) {
        Canvas target(*preview_);
        target.Clear();
        Play(commands_, width_, height_, target, false);
        preview_valid_ = true;
    }
    return *preview_;
}

/**
 * @brief Preserves the outer state, conditioning device operations on the recording viewport.
 * @param commands Commands in insertion order.
 * @param width Local width.
 * @param height Local height.
 * @param target Receiving canvas.
 * @param finish Whether to composite open layers at the end.
 */
void CanvasRecorder::Play(
    const std::vector<RecordedCommand>& commands,
    int                                 width,
    int                                 height,
    Canvas&                             target,
    bool                                finish) {
    if (commands.empty() || width == 0 || height == 0) {
        return;
    }
    if (target.recorder_) {
        auto storage = std::make_shared<const std::vector<RecordedCommand>>(commands);
        auto picture = CanvasPicture(width, height, std::move(storage));
        target.recorder_->Add(
            {RecordedOp::PICTURE, std::make_shared<const CanvasPicture>(std::move(picture))});
        return;
    }
    const auto  base        = target.GetTransform();
    const auto  depth       = target.saved_.size();
    auto* const entryRaster = target.raster_;

    /**
     * @brief Drops only the states created during this playback on failure or return.
     * @details The canvas pointer borrows the playback destination for this scope.
     */
    const auto unwind = [depth](Canvas* canvas) {
        while (canvas->saved_.size() > depth) {
            canvas->DiscardState();
        }
    };
    const std::unique_ptr<Canvas, decltype(unwind)> guard(&target, unwind);
    target.Save();
    if (!base.IsIdentity() || target.Width() != width || target.Height() != height) {
        Path viewport;
        viewport.AddRectangle({}, width, height);
        target.Clip(viewport);
    }
    const auto floor = target.state_;

    /**
     * @brief Restores the enclosing picture clip, including the caller's existing clip.
     */
    const auto reset = [&] {
        if (target.raster_ == entryRaster) {
            target.state_.clip_        = floor.clip_;
            target.state_.rect_clip_   = floor.rect_clip_;
            target.state_.region_clip_ = floor.region_clip_;
        } else {
            target.ResetClip();
        }
    };
    const bool identity = base.IsIdentity();
    for (const auto& cmd : commands) {
        target.SetTransform(identity ? cmd.matrix_ : cmd.matrix_.FollowedBy(base));
        switch (cmd.op_) {
        case RecordedOp::PATH:
            target.Draw(
                *std::get<std::shared_ptr<const Path>>(cmd.operand_), cmd.origin_, cmd.paint_);
            break;
        case RecordedOp::RECT:         target.DrawRect(std::get<Rect>(cmd.operand_), cmd.paint_); break;
        case RecordedOp::INTEGER_RECT: {
            if (const auto* r = std::get_if<std::array<int, 4>>(&cmd.operand_)) {
                target.DrawRect((*r)[0], (*r)[1], (*r)[2], (*r)[3], cmd.paint_);
            } else {
                for (const auto& rect : std::get<std::vector<std::array<int, 4>>>(cmd.operand_)) {
                    target.DrawRect(rect[0], rect[1], rect[2], rect[3], cmd.paint_);
                }
            }
            break;
        }
        case RecordedOp::PAINT: target.DrawPaint(cmd.paint_); break;
        case RecordedOp::IMAGE:
            target.DrawImage(
                *std::get<std::shared_ptr<const Image>>(cmd.operand_), cmd.origin_, cmd.paint_);
            break;
        case RecordedOp::MASK:
            target.DrawMask(
                *std::get<std::shared_ptr<const Image>>(cmd.operand_), cmd.origin_, cmd.paint_);
            break;
        case RecordedOp::REGION:
            target.DrawRegion(std::get<Region>(cmd.operand_), cmd.paint_);
            break;
        case RecordedOp::CLEAR: {
            target.Save();
            reset();
            if (target.HasClip()) {
                Paint ink;
                ink.SetOperator(BlendOperator::SOURCE);
                ink.SetColor(cmd.color_);
                target.DrawPaint(ink);
            } else {
                target.Clear(cmd.color_);
            }
            target.Restore();
            break;
        }
        case RecordedOp::CLEAR_REGION: {
            const auto& region = std::get<Region>(cmd.operand_);
            if (base.IsIdentity()) {
                target.Clear(region, cmd.color_);
            } else {
                target.SetTransform(base);
                target.Save();
                target.Clip(region.ToPath());
                Paint ink;
                ink.SetOperator(BlendOperator::SOURCE);
                ink.SetColor(cmd.color_);
                target.DrawPaint(ink);
                target.Restore();
            }
            break;
        }
        case RecordedOp::CLIP_PATH:
            target.Clip(*std::get<std::shared_ptr<const Path>>(cmd.operand_), cmd.paint_);
            break;
        case RecordedOp::CLIP_REGION:
            if (base.IsIdentity()) {
                target.Clip(std::get<Region>(cmd.operand_));
            } else {
                target.SetTransform(base);
                target.Clip(std::get<Region>(cmd.operand_).ToPath());
            }
            break;
        case RecordedOp::RESET_CLIP: reset(); break;
        case RecordedOp::SAVE:       target.Save(); break;
        case RecordedOp::LAYER:
            if (const auto* r = std::get_if<Rect>(&cmd.operand_)) {
                target.SaveLayer(*r, cmd.paint_);
            } else {
                target.SaveLayer(cmd.paint_);
            }
            break;
        case RecordedOp::RESTORE: target.Restore(); break;
        case RecordedOp::PICTURE:
            std::get<std::shared_ptr<const CanvasPicture>>(cmd.operand_)->Replay(target);
            break;
        }
    }
    if (finish) {
        while (target.saved_.size() > depth + 1) {
            target.Restore();
        }
    }
}

/**
 * @brief Retains immutable pixel storage directly for a recorded image operation.
 * @param image Source snapshot.
 * @param origin User-space placement.
 * @param paint Sampling and blending configuration.
 */
void Canvas::DrawImage(const ImageSnapshot& image, Point origin, const Paint& paint) {
    if (recorder_) {
        recorder_->Add({RecordedOp::IMAGE, image.ShareRaster(), paint, origin});
    } else {
        DrawImage(image.Raster(), origin, paint);
    }
}

/**
 * @brief Share immutable mask pixels with a recording or sample them immediately.
 * @param mask Source snapshot.
 * @param origin Mask placement in user space.
 * @param paint Image effects and compositing configuration.
 */
void Canvas::DrawMask(const ImageSnapshot& mask, Point origin, const Paint& paint) {
    if (recorder_) {
        recorder_->Add({RecordedOp::MASK, mask.ShareRaster(), paint, origin});
    } else {
        DrawMask(mask.Raster(), origin, paint);
    }
}

}
