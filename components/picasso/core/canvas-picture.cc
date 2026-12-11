/**
 * @file canvas-picture.cc
 * @brief Plays immutable in-process drawing resources.
 */

#include "canvas-picture.h"
#include "canvas-recorder.h"
#include "recorded-command.h"

namespace XOS::Picasso {

/**
 * @brief Adopts the command list transferred by a recorder.
 * @param width Local viewport width.
 * @param height Local viewport height.
 * @param commands Owned immutable operations.
 */
CanvasPicture::CanvasPicture(
    int                                                         width,
    int                                                         height,
    std::shared_ptr<const std::vector<Detail::RecordedCommand>> commands) noexcept
    : width_(width), height_(height), commands_(std::move(commands)) {
}

/**
 * @brief Reports the number of stored commands.
 * @return Command count, or zero for a moved-from picture.
 */
std::size_t CanvasPicture::CommandCount() const noexcept {
    return commands_ ? commands_->size() : 0;
}

/**
 * @brief Replays with the destination state as the recording's enclosing coordinate system.
 * @param target Destination canvas.
 */
void CanvasPicture::Replay(Canvas& target) const {
    if (CommandCount()) {
        if (target.recorder_) {
            target.recorder_->Add(
                {Detail::RecordedOp::PICTURE, std::make_shared<const CanvasPicture>(*this)});
            return;
        }
        CanvasRecorder::Play(*commands_, width_, height_, target, true);
    }
}
}
