/**
 * @file convert-solid.cc
 * @brief Submit one immutable exact model without holding the document or the UI thread.
 */
#include "c.h"
#include "app/sr3d/model/surface/to-mesh.h"

#include <chrono>
#include <thread>

namespace XOS::Sr3d::Detail {

/**
 * @brief Cancel the current ticket or submit the selected exact model.
 * @param cancel True to abandon a running conversion.
 */
void AioController::ConvertSolid(bool cancel) {
    auto state = model_.Get();
    if (cancel) {
        if (!state.converting_solid_) {
            return;
        }
        remesh_stop_.request_stop();
        ++mesh_ticket_;
        converting_source_.reset();
        state.converting_solid_ = state.mesh_busy_ = false;
    } else {
        if (!state.ObjectReady() || !state.CanEdit() || !state.HasSurface() ||
            state.RepairActive() || state.LampSelected()) {
            return;
        }
        static Common::TaskRunner runner(1, 4);
        remesh_stop_       = std::stop_source{};
        converting_source_ = state.objects_[state.active_].version_;
        state.menu_        = Menu::NONE;
        state.mesh_error_  = false;
        auto task = [weak = events_, source = converting_source_->surface_,
                     ticket = ++mesh_ticket_, object = state.active_,
                     stop = remesh_stop_.get_token()] {
            GeometryReady result{ticket, Command::SOLID_TO_MESH, object};
            try {
                if (!stop.stop_requested()) {
                    result.reconstruction_.candidate_ = EditableSolid(*source, stop);
                }
            } catch (const std::exception&) {
                // Never publish a partial object, including allocation failures.
                result.reconstruction_ = {};
            }
            while (!stop.stop_requested()) {
                const auto channel = weak.lock();
                if (!channel || channel->TryPost(result)) {
                    return;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
            }
        };
        state.converting_solid_ = runner.TryPost(Common::TaskRunner::Task(std::move(task)));
        state.mesh_busy_        = state.converting_solid_;
        state.solid_failed_     = !state.converting_solid_;
        if (state.solid_failed_) {
            converting_source_.reset();
        }
    }
    model_.Restore(std::move(state));
    view_->Update(model_.Get());
}

}
