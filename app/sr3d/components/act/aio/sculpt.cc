/**
 * @file sculpt.cc
 * @brief Run a bounded stream of brush samples on one isolated mesh per window.
 */
#include "c.h"
#include "app/sr3d/model/sculpt-channels.h"
#include "app/sr3d/model/sculpt-levels.h"

namespace XOS::Sr3d::Detail {
namespace {
/** @brief Freeze the brush and channel settings at the beginning of a transaction. */
SculptSettings Settings(const State& s) {
    return {
        .brush_    = s.brush_,
        .symmetry_ = s.symmetry_,
        .mask_     = s.mask_ == 1 && !HasLayer(s.objects_[s.active_].version_, SculptLayer::MASK)
                         ? 0
                         : s.mask_,
        .strength_ = s.strength_,
        .spacing_  = static_cast<double>(s.spacing_),
        .falloff_  = s.falloff_,
        .adaptive_ = s.adaptive_ && !s.HasSculptLevels(),
        .invert_   = s.invert_brush_,
        .surface_only_      = s.surface_only_,
        .lock_boundary_     = s.lock_boundary_,
        .color_             = static_cast<uint32_t>(s.paint_color_),
        .group_             = s.paint_group_,
        .density_           = s.density_,
        .pressure_strength_ = s.pressure_strength_,
        .pressure_radius_   = s.pressure_radius_};
}
}

/**
 * @brief Publish a complete sculpt edit as one undoable mesh transaction.
 * @param command Channel edit or resolution change.
 * @param value Channel operation, target level, or -1 to bake.
 */
void AioController::UpdateSculptSurface(Command command, int value) {
    const bool levels = command == Command::SCULPT_LEVEL;
    auto       state  = model_.Get();
    const auto bus    = events_.lock();
    if (!bus || state.preview_ || state.mode_ != Mode::SCULPT || !state.CanEdit() ||
        state.mesh_busy_ || state.objects_[state.active_].generator_ ||
        (levels ? (value < -1 || value > SculptLevels::kMaximum)
                : (value < 0 || value > int(ChannelEdit::MASK_TO_GROUP)))) {
        return;
    }
    const auto                  original = state.objects_[state.active_].version_;
    std::shared_ptr<const Cage> cage;
    if (original) {
        cage = original->cage_;
    } else {
        bus->Publish(ReadCage{state.active_, [&](auto data) { cage = std::move(data); }});
    }
    if (!cage) {
        return;
    }
    const auto settings = Settings(state);
    state.mesh_busy_ = state.channel_busy_ = true;
    state.remesh_ = state.mesh_error_ = false;
    model_.Restore(std::move(state));
    view_->Update(model_.Get());
    mesh_worker_ = std::jthread([weak   = events_,
                                 ticket = ++mesh_ticket_,
                                 cage,
                                 original,
                                 settings,
                                 value,
                                 levels,
                                 cache    = sculpt_cache_,
                                 prepared = prepared_](std::stop_token stop) {
        MeshReady result{ticket, {}, {}};
        try {
            while (prepared.valid() &&
                   prepared.wait_for(std::chrono::milliseconds(10)) != std::future_status::ready) {
                if (stop.stop_requested()) {
                    return;
                }
            }
            const auto version =
                levels
                    ? ChangeSculptLevel(cage, original, value, stop)
                    : EditChannel(cage, original, ChannelEdit(value), settings, stop, cache.get());
            if (version == original) {
                result.selection_ = std::make_shared<PartIds>();
            } else {
                result.version_ = version;
            }
        } catch (const std::exception&) {
            // Keep the previous version intact. An empty result reports failure to the window.
        }
        while (!stop.stop_requested()) {
            const auto channel = weak.lock();
            if (!channel || channel->TryPost(result)) {
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
    });
}

void AioController::PrepareSculpt() {
    const auto& state = model_.Get();
    if (state.mode_ != Mode::SCULPT || !state.CanEdit() || stroke_ || state.mesh_busy_) {
        return;
    }
    const auto& row = state.objects_[state.active_];
    if (row.generator_ ||
        (row.triangles_ < kSculptProbeThreshold && (!row.version_ || !row.version_->level_))) {
        return;
    }
    if (prepared_.valid() &&
        prepared_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return;
    }
    const auto                  original = row.version_;
    std::shared_ptr<const Cage> cage;
    if (original) {
        cage = original->cage_;
    } else if (auto bus = events_.lock()) {
        bus->Publish(ReadCage{state.active_, [&](auto data) { cage = std::move(data); }});
    }
    if (!cage || sculpt_cache_->Matches(cage, original)) {
        return;
    }
    sculpt_cache_ = std::make_shared<SculptCache>();
    std::packaged_task<void(std::stop_token)> task(
        [cache = sculpt_cache_, weak = events_, cage, original](std::stop_token stop) {
            try {
                if (PrimeSculpt(cage, original, *cache, stop)) {
                    // Only stage identical authored surfaces. A normalized
                    // import must stay untouched until an edit is accepted.
                    if (original && original->smooth_ && !original->tiles_ && cache->baseline_ &&
                        cache->baseline_->cage_ == cage && !stop.stop_requested()) {
                        if (auto channel = weak.lock()) {
                            static_cast<void>(channel->TryPost(SculptPrepared{original, cache->baseline_}));
                        }
                    }
                    return;
                }
            } catch (const std::exception&) {
                // Leave picking on the renderer fallback for unsupported input.
            }
            *cache         = {};
            cache->source_ = cage;
        });
    prepared_           = task.get_future().share();
    preparation_worker_ = std::jthread(std::move(task));
}

void AioController::SculptPointer(const SculptInput& input) {
    using Phase    = SculptInput::Phase;
    const auto bus = events_.lock();
    if (!bus) {
        return;
    }
    if (stroke_) {
        if (input.phase_ == Phase::CANCEL) {
            // An interrupted second gesture must not roll back a released first one.
            const auto& latest = waiting_strokes_.empty() ? stroke_ : waiting_strokes_.back();
            if (latest->Closed()) {
                return;
            }
            bus->Publish(BrushFeedback{.cancel_ = true});
            if (!waiting_strokes_.empty()) {
                waiting_strokes_.pop_back();
                return;
            }
            mesh_worker_.request_stop();
            /*
             * A warm worker restores its source on cancellation. Keep the UI
             * responsive while probes and later strokes wait for that writer.
             * If a previous task still owns the cache, isolate both writers.
             */
            if (stroke_done_.valid() &&
                (!prepared_.valid() ||
                 prepared_.wait_for(std::chrono::seconds(0)) == std::future_status::ready)) {
                prepared_ = stroke_done_.share();
            } else {
                sculpt_cache_ = std::make_shared<SculptCache>();
            }
            ReceiveSculpt({mesh_ticket_, {}, true, false});
            ++mesh_ticket_;
        } else {
            if (input.phase_ == Phase::BEGIN) {
                constexpr size_t kPendingLimit = 64;
                if (waiting_strokes_.size() >= kPendingLimit) {
                    return;
                }
                waiting_strokes_.push_back(std::make_shared<StrokeQueue>());
            }
            auto sample = input;
            sample.smooth_ |= view_->SmoothHeld();
            auto& active = waiting_strokes_.empty() ? stroke_ : waiting_strokes_.back();
            active->Push(sample);
        }
        return;
    }
    if (input.phase_ != Phase::BEGIN) {
        return;
    }
    auto queue  = std::make_shared<StrokeQueue>();
    auto sample = input;
    sample.smooth_ |= view_->SmoothHeld();
    queue->Push(sample);
    StartStroke(std::move(queue));
}

/**
 * @brief Project only the small list of pending settings onto the latest committed mesh.
 * @details The worker never sees this draft. History needs a completed version, so undo
 * and redo are resolved at the corresponding pen-up instead of speculatively.
 */
void AioController::PresentBrush() {
    brush_draft_.reset();
    const auto project = [this](const StrokeQueue& queue) {
        for (const auto& [command, value] : queue.Actions()) {
            if (command == Command::DOCUMENT_HISTORY) {
                continue;
            }
            if (!brush_draft_) {
                brush_draft_ = std::make_unique<AioModel>(model_);
            }
            brush_draft_->Apply(command, value);
        }
    };
    if (stroke_) {
        project(*stroke_);
    }
    for (const auto& next : waiting_strokes_) {
        project(*next);
    }
    view_->Update(BrushState());
}

/**
 * @brief Start only after the preceding version and its settings are in history.
 */
void AioController::AdvanceStroke() {
    if (waiting_strokes_.empty()) {
        return;
    }
    auto next = std::move(waiting_strokes_.front());
    waiting_strokes_.pop_front();
    StartStroke(std::move(next));
    if (!stroke_) {
        waiting_strokes_.clear();
    }
}

void AioController::StartStroke(std::shared_ptr<StrokeQueue> samples) {
    const auto bus   = events_.lock();
    auto       state = model_.Get();
    if (!bus || state.preview_ || state.mode_ != Mode::SCULPT || !state.CanEdit() ||
        state.mesh_busy_ || state.objects_[state.active_].generator_) {
        return;
    }
    const auto                  original = state.objects_[state.active_].version_;
    std::shared_ptr<const Cage> cage;
    if (original) {
        cage = original->cage_;
    } else {
        bus->Publish(ReadCage{state.active_, [&](auto data) { cage = std::move(data); }});
    }
    if (!cage) {
        return;
    }
    const auto primary     = Settings(state);
    auto       smoothState = state;
    smoothState.TemporarySmooth();
    const auto smooth     = Settings(smoothState);
    stroke_               = std::move(samples);
    state.reconstruction_ = {};
    state.mesh_busy_      = true;
    state.mesh_error_     = false;
    state.remesh_         = false;
    model_.Restore(std::move(state));
    /*
     * On the normal path the final event hands ownership back to the window.
     * Cancelled workers suppress that event, so retain their completion signal.
     */
    std::promise<void> done;
    stroke_done_ = done.get_future();
    mesh_worker_ = std::jthread([weak   = events_,
                                 queue  = stroke_,
                                 ticket = ++mesh_ticket_,
                                 cage,
                                 original,
                                 primary,
                                 smooth,
                                 cache    = sculpt_cache_,
                                 prepared = prepared_,
                                 done     = std::move(done)](std::stop_token stop) mutable {
        /*
         * Signal on every exit, including a cancelled preparation. The future
         * keeps only the signal, never the queue, mesh or a chain of old captures.
         */
        done.set_value_at_thread_exit();
        SculptResult result;
        bool         failed = false;
        try {
            if (prepared.valid()) {
                while (prepared.wait_for(std::chrono::milliseconds(10)) !=
                       std::future_status::ready) {
                    if (stop.stop_requested()) {
                        return;
                    }
                }
            }
            result = queue->Run(
                cage,
                original,
                primary,
                smooth,
                [&](SculptResult frame) {
                    if (auto channel = weak.lock();
                        channel && !stop.stop_requested() && queue->Stage(std::move(frame))) {
                        if (!channel->TryPost(SculptFrame{ticket, {}, false, false})) {
                            static_cast<void>(queue->Take());
                        }
                    }
                },
                stop,
                cache.get());
        } catch (const std::exception&) {
            failed = true;
        }
        while (!stop.stop_requested()) {
            const auto channel = weak.lock();
            if (!channel || channel->TryPost(SculptFrame{ticket, result, true, failed})) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
    });
}

void AioController::ReceiveSculpt(const SculptFrame& frame) {
    if (frame.ticket_ != mesh_ticket_ || !stroke_) {
        return;
    }
    const auto bus = events_.lock();
    if (!frame.final_) {
        if (auto latest = stroke_->Take(); bus && latest) {
            bus->Publish(PartPreview{std::move(latest)});
        }
        return;
    }
    auto        finished = std::move(stroke_);
    const auto& state    = model_.Get();
    const auto& prior    = state.objects_[state.active_].version_;
    const bool  changed  = !frame.failed_ && frame.version_ && frame.version_ != prior;
    /*
     * Consecutive fixed-topology Draw and Smooth strokes can keep the inspector,
     * keyboard focus and current input target. A different cage, a pending
     * tool or any new channel must still rebuild the controls.
     */
    const bool meshOnly = changed && !brush_draft_ && finished->Actions().empty() &&
                          (state.brush_ == 6 || state.brush_ == 0) && !state.adaptive_ &&
                          prior && prior->tiles_ && frame.version_->tiles_ &&
                          prior->cage_ == frame.version_->cage_ &&
                          prior->level_ == frame.version_->level_ &&
                          !prior->levels_ && !frame.version_->levels_;
    brush_draft_.reset();
    if (changed) {
        auto next = state;
        next.parts_.clear();
        next.remesh_ = false;
        model_.Restore(std::move(next));
        FinishMesh({frame.ticket_, frame.version_, {}}, false);
    } else {
        auto next = state;
        next.mesh_busy_  = false;
        next.mesh_error_ = frame.failed_;
        next.remesh_ = frame.failed_ && next.remesh_;
        model_.Restore(std::move(next));
        if (bus) {
            bus->Publish(PartPreview{});
        }
    }
    if (frame.failed_) {
        if (bus) {
            bus->Publish(BrushFeedback{.cancel_ = true});
        }
        waiting_strokes_.clear();
    }

    /*
     * Commit settings before taking the next stroke's snapshot. A missed tap
     * must not turn a rapid undo into deletion of an earlier successful stroke.
     */
    bool replayable = changed;
    for (const auto& [command, value] : finished->Actions()) {
        if (command == Command::DOCUMENT_HISTORY) {
            if (replayable) {
                Replay(value != 0);
            }
        } else if (model_.Get().SculptSurface()) {
            auto before = model_.Get();
            model_.Apply(command, value);
            replayable = replayable || before != model_.Get();
            Remember(std::move(before));
        }
    }
    if (meshOnly) {
        view_->Update(model_.Get(), true);
    } else {
        PresentBrush();
    }
    AdvanceStroke();
}
}
