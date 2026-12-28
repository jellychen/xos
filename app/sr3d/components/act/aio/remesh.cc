/**
 * @file remesh.cc
 * @brief Submit immutable object reconstruction jobs and edit transient inspector state.
 */
#include "c.h"

#include "app/sr3d/event/finish-preview.h"
#include "app/sr3d/model/remesh-preview.h"
#include "app/sr3d/model/sculpt.h"

#include <algorithm>
#include <chrono>
#include <iterator>
#include <thread>
#include <utility>

namespace XOS::Sr3d::Detail {

/**
 * @brief Keep solver ownership outside the window so cancellation never joins on the UI thread.
 * @param state Snapshot of the active document to update before returning to the event loop.
 */
void AioController::StartRemesh(State& state) {
    auto parts = Snapshot(true);
    if (parts.size() != 1) {
        state.object_remesh_ = state.mesh_error_ = true;
        state.reconstruction_ = {};
        return;
    }

    /*
     * Bound memory across windows. A stopped queued job exits before touching geometry.
     * The worker retains only its source, options, stop token and a weak document channel.
     */
    static Common::TaskRunner jobs(1, 4);
    remesh_stop_.request_stop();
    remesh_stop_          = std::stop_source{};
    state.object_remesh_  = true;
    state.mesh_error_     = false;
    state.menu_           = Menu::NONE;
    state.reconstruction_ = {};
    state.remesh_view_    = 1;
    state.remesh_split_   = 500;
    state.remesh_started_ = std::chrono::steady_clock::now();
    state.preview_original_ = false;
    auto job = [weak = events_, part = std::move(parts.front()), ticket = ++mesh_ticket_,
                      settings = state.remesh_settings_, stop = remesh_stop_.get_token()] {
        if (stop.stop_requested()) {
            return;
        }
        GeometryReady done{ticket, Command::REMESH_PREVIEW, part.pose_.index_};
        try {
            done.reconstruction_ = RemeshObject(part, settings, stop);
        } catch (const std::bad_alloc&) {
            done.reconstruction_.error_ = Reconstruction::Error::BUDGET;
        } catch (const std::exception&) {
            done.reconstruction_.error_ = Reconstruction::Error::INVALID;
        }

        /*
         * Backpressure on a busy UI loop must not strand the inspector in the busy state.
         * Closing the window or cancelling the ticket ends retries immediately.
         */
        while (!stop.stop_requested()) {
            const auto bus = weak.lock();
            if (!bus || bus->TryPost(done)) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
    };
    state.mesh_busy_ = state.remesh_ = jobs.TryPost(Common::TaskRunner::Task(std::move(job)));
    if (!state.mesh_busy_) {
        state.mesh_error_ = true;
        state.reconstruction_.error_ = Reconstruction::Error::BUDGET;
    }
}

/**
 * @brief Update remesh settings without dirtying the document or creating history entries.
 * @param command Intent published by the property cell or the viewport.
 * @param value Integer parameter, mode or signed divider position.
 */
void AioController::RemeshAction(Command command, int value) {
    const auto& current = model_.Get();
    if (!current.CanRemeshObject() || current.project_busy_ || current.mesh_busy_ ||
        current.auditing_ || (current.preview_ && !current.object_remesh_)) {
        return;
    }
    if (command == Command::REMESH_SPLIT && value < 0) {
        if (current.preview_ && current.remesh_view_ == 1) {
            if (const auto bus = events_.lock()) {
                bus->Publish(FinishSplit{-std::clamp(value, -950, -50)});
            }
        }
        return;
    }
    auto state = current;
    auto& settings = state.remesh_settings_;
    if (state.preview_) {
        switch (command) {
        case Command::REMESH_VIEW:  state.remesh_view_ = std::clamp(value, 0, 2); break;
        case Command::REMESH_SPLIT: state.remesh_split_ = std::clamp(value, 50, 950); break;
        case Command::REMESH_WIRE:  state.remesh_wire_ = !state.remesh_wire_; break;
        default:                    return;
        }
    } else {
        switch (command) {
        case Command::REMESH_METHOD: settings.voxel_ = value != 0; break;
        case Command::REMESH_LIMIT: settings.limit_ = std::clamp(value, 0, 10000000); break;
        case Command::REMESH_ANGLE: settings.angle_ = std::clamp(value, 1, 179); break;
        case Command::REMESH_SHARP: settings.sharp_ = !settings.sharp_; break;
        case Command::REMESH_SIZE:
            settings.spacing_ = kVoxelSizes[std::clamp(value, 0, int(std::size(kVoxelSizes)) - 1)];
            break;
        case Command::REMESH_FILL: settings.fill_ = !settings.fill_; break;
        case Command::REMESH_RESET:
            if (settings.voxel_) {
                settings.spacing_ = RemeshSettings{}.spacing_;
                settings.fill_    = false;
            } else {
                settings.limit_ = 0;
                settings.sharp_ = true;
                settings.angle_ = RemeshSettings{}.angle_;
            }
            break;
        case Command::REMESH_PREVIEW:
            if (value && !settings.voxel_) {
                settings.limit_ = 0;
            }
            StartRemesh(state);
            break;
        default: return;
        }
    }
    model_.Restore(std::move(state));
    view_->Update(model_.Get());
}

}
