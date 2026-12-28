/**
 * @file stroke-queue.cc
 * @brief Preserve corners, pressure peaks and modifier transitions under input bursts.
 */
#include "stroke-queue.h"
#include "app/sr3d/model/sculpt-channels.h"
#include "app/sr3d/model/sculpt-cache.h"
#include "app/sr3d/model/sculpt-catalog.h"
#include <glm/geometric.hpp>
#include <utility>
#include <limits>
#include <cmath>

namespace XOS::Sr3d::Detail {
namespace {
using Phase = SculptInput::Phase;

bool SameMode(const SculptInput& a, const SculptInput& b) {
    return a.smooth_ == b.smooth_ && a.invert_ == b.invert_;
}

/** @brief Measure triangle excess in brush radii for orthographic and perspective rays. */
double Distance(const SculptRay& a, const SculptRay& b) {
    const auto span  = glm::length(a.offset_);
    const auto delta = a.perspective_ ? a.direction_ - b.direction_ : a.origin_ - b.origin_;
    return glm::length(delta) / (span > 0 ? span : 1.) + std::abs(a.pressure_ - b.pressure_);
}
}

/**
 * @brief Admit only parameter edits that cannot invalidate the next mesh or camera ray.
 * @param command Requested UI action.
 * @param value Command argument, including the undo or redo direction.
 * @return True if the edit was attached to this released gesture.
 */
bool StrokeQueue::AfterRelease(Command command, int value) {
    if (!Closed()) {
        return false;
    }
    switch (command) {
    case Command::DOCUMENT_HISTORY:
    case Command::BRUSH:
    case Command::TOGGLE_MASK:
    case Command::MASK_MODE:
    case Command::MASK_SHAPE:
    case Command::MASK_THROUGH:
    case Command::BRUSH_RADIUS:
    case Command::BRUSH_STRENGTH:
    case Command::BRUSH_SPACING:
    case Command::BRUSH_FALLOFF:
    case Command::BRUSH_DENSITY:
    case Command::STABILIZER:
    case Command::INVERT_BRUSH:
    case Command::SURFACE_ONLY:
    case Command::LOCK_BOUNDARY:
    case Command::PRESSURE_RADIUS:
    case Command::PRESSURE_STRENGTH:
    case Command::ADAPTIVE:
    case Command::SYMMETRY:
    case Command::PAINT_COLOR:
    case Command::PAINT_GROUP:
    case Command::PAINT_RED:
    case Command::PAINT_GREEN:
    case Command::PAINT_BLUE:
    case Command::RESET_BRUSH:
    case Command::SCULPT_MATCAP:
        actions_.emplace_back(command, value);
        return true;
    default: return false;
    }
}

/**
 * @brief Inspect the terminal input flag under the sample lock.
 * @return True once the pen has been released.
 */
bool StrokeQueue::Closed() const {
    std::lock_guard lock(mutex_);
    return closed_;
}

void StrokeQueue::Push(const SculptInput& input) {
    {
        std::lock_guard lock(mutex_);
        if (closed_) {
            return;
        }
        closed_                    = input.phase_ == Phase::END;
        constexpr size_t kCapacity = 32;
        if (rays_.size() >= kCapacity) {
            /*
             * Preserve both endpoints and prefer straight runs of equal
             * pressure. Modifier boundaries outrank reversals in pen force.
             * Reuse adjacent distances while scanning the bounded buffer.
             */
            size_t drop = 1;
            double best = std::numeric_limits<double>::infinity();
            double left = Distance(rays_[0].ray_, rays_[1].ray_);
            for (size_t i = 1; i + 1 < rays_.size(); ++i) {
                const auto& a = rays_[i - 1];
                const auto& b = rays_[i];
                const auto& c = rays_[i + 1];
                const double right = Distance(b.ray_, c.ray_);
                const bool boundary = !SameMode(a, b) || !SameMode(b, c);
                const float incoming = b.ray_.pressure_ - a.ray_.pressure_;
                const float outgoing = c.ray_.pressure_ - b.ray_.pressure_;
                const bool peak = incoming * outgoing < 0 &&
                                  std::min(std::abs(incoming), std::abs(outgoing)) > .025f;
                const double penalty = boundary ? 1.e6 : peak ? 1.e3 : 0.;
                const double loss = penalty + left + right - Distance(a.ray_, c.ray_) +
                                    .01 * (left + right);
                if (loss < best) {
                    best = loss;
                    drop = i;
                }
                left = right;
            }
            rays_.erase(rays_.begin() + drop);
        }
        rays_.push_back(input);
    }
    ready_.notify_one();
}

std::optional<SculptInput> StrokeQueue::Next(std::stop_token stop) {
    std::unique_lock lock(mutex_);
    ready_.wait(lock, stop, [this] { return !rays_.empty() || closed_; });
    if (rays_.empty() || stop.stop_requested()) {
        return {};
    }
    auto item = rays_.front();
    rays_.pop_front();
    return item;
}

SculptResult StrokeQueue::Run(
    const std::shared_ptr<const Cage>&       cage,
    const SculptResult&                      original,
    const SculptSettings&                    primary,
    const SculptSettings&                    smooth,
    const std::function<void(SculptResult)>& preview,
    std::stop_token                          stop,
    SculptCache*                             cache) {
    SculptCache local;
    if (!cache) {
        cache = &local;
    }
    const auto idle = [this, stop](auto deadline) {
        std::unique_lock lock(mutex_);
        ready_.wait_until(lock, stop, deadline, [this] { return !rays_.empty() || closed_; });
        if (closed_ || stop.stop_requested()) {
            return SculptInputState::RELEASED;
        }
        if (rays_.empty()) {
            return SculptInputState::PAUSED;
        }
        // An unconsumed frame and a queue of movements both indicate that
        // rebuilding another intermediate display would delay the cursor.
        return frame_ || rays_.size() > 1 ? SculptInputState::BACKLOG : SculptInputState::PENDING;
    };
    auto result  = original;
    auto pending = Next(stop);
    if (pending && pending->projected_) {
        // Contour samples are drawn locally. Only the frozen region crosses the queue.
        const auto release = Next(stop);
        if (stop.stop_requested()) {
            return {};
        }
        if (primary.brush_ != 37 || !release || release->phase_ != Phase::END ||
            !release->region_ || !release->region_->Valid()) {
            return original;
        }
        auto options = primary;
        options.invert_ ^= pending->invert_;
        return ApplyProjectedMask(cage, original, *release->region_, options, stop, cache);
    }
    std::optional<SculptInput> previous;
    while (pending && !stop.stop_requested()) {
        const auto mode    = *pending;
        auto       options = mode.smooth_ ? smooth : primary;
        options.invert_ ^= mode.invert_;
        // The span into a new mode starts on the previous contact, even for sparse events.
        bool bridge = previous && !SameMode(*previous, mode) && mode.phase_ == Phase::MOVE &&
                      Distance(previous->ray_, mode.ray_) > 1.e-8;
        // Absolute handles recompute from the anchor. Incremental brushes need every span.
        const bool absolute = !options.adaptive_ && size_t(options.brush_) < kBrushes.size() &&
                              TS::Sculpter::IsAnchored(kBrushes[options.brush_]) &&
                              (kBrushes[options.brush_] != SculptTool::TWIST || mode.ray_.twist_);
        bool       consumed = false;
        const auto next     = [&]() -> std::optional<SculptRay> {
            if (std::exchange(bridge, false)) {
                return previous->ray_;
            }
            if (!pending) {
                pending = Next(stop);
            }
            if (!pending || (pending->phase_ != Phase::END && !SameMode(*pending, mode))) {
                return {};
            }
            if (absolute && consumed && pending->phase_ == Phase::MOVE) {
                // Skip obsolete previews only within this modifier segment. Preserve
                // its first pick and the release event, even after a missed pick.
                std::lock_guard lock(mutex_);
                while (!rays_.empty() && rays_.front().phase_ == Phase::MOVE &&
                       SameMode(rays_.front(), mode)) {
                    pending = std::move(rays_.front());
                    rays_.pop_front();
                }
            }
            // A modifier change at pen-up has no area and must never stamp a second brush.
            previous = std::exchange(pending, std::nullopt);
            consumed = true;
            return previous->ray_;
        };
        bool missed  = false;
        auto segment = Sculpt(
            result ? result->cage_ : cage,
            result,
            options,
            next,
            preview,
            stop,
            cache,
            idle,
            &missed);
        if (missed && mode.phase_ == Phase::BEGIN && primary.brush_ == 37 && !mode.smooth_) {
            // Commit on release only. An interrupted or modified gesture leaves the mask intact.
            constexpr float kTap = 4, kClear = 12;
            const auto      probe      = FreezeProbe(*cache);
            float           distance   = 0;
            bool            background = bool(probe);
            while (auto sample = Next(stop)) {
                if (sample->phase_ == Phase::CANCEL) {
                    return original;
                }
                // Even rejected gestures own their queue until release. Otherwise a new stroke
                // could receive the tail of a rejected drag during the viewport rebuild.
                background = background && !sample->smooth_ && !probe(sample->ray_);
                distance   = std::max(distance, glm::distance(mode.screen_, sample->screen_));
                if (sample->phase_ == Phase::END) {
                    if (!background || (distance > kTap && distance < kClear)) {
                        return original;
                    }
                    return EditChannel(
                        cage,
                        original,
                        distance <= kTap ? ChannelEdit::INVERT_MASK : ChannelEdit::CLEAR_MASK,
                        primary,
                        stop,
                        cache);
                }
            }
            return {};
        }
        if (segment) {
            result = std::move(segment);
        }
        if (!consumed) {
            // Disabled settings and failed bridge picks can return before requesting a sample.
            if (previous) {
                previous.reset();
                continue;
            }
            pending.reset();
        }
        if (!pending) {
            pending = Next(stop);
        }
    }
    return stop.stop_requested() ? nullptr : result;
}

bool StrokeQueue::Stage(SculptResult frame) {
    SculptResult stale;
    {
        std::lock_guard lock(mutex_);
        stale = std::exchange(frame_, std::move(frame));
    }
    return !stale;
}

SculptResult StrokeQueue::Take() {
    std::lock_guard lock(mutex_);
    return std::exchange(frame_, {});
}
}
