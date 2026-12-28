/**
 * @file knife.cc
 * @brief Commit one view-space cut through the normal mesh transaction.
 */
#include "c.h"
#include <algorithm>
#include "app/sr3d/event/knife-control.h"
#include "app/sr3d/model/sculpt.h"

namespace XOS::Sr3d::Detail {

void AioController::CommitKnife() {
    const auto bus = events_.lock();
    auto state = model_.Get();
    if (!bus || !state.CanEdit() || state.mesh_busy_ || state.Mirroring()) {
        return;
    }
    TS::Surface::KnifeOps::Stroke path;
    bus->Publish(KnifeControl{&path});
    if (path.points_.size() < 2) {
        return;
    }
    std::shared_ptr<const Cage> source;
    bus->Publish(ReadCage{state.active_, [&](auto cage) { source = std::move(cage); }});
    if (!source) {
        return;
    }
    const auto version = state.objects_[state.active_].version_;
    MeshRequest display;
    display.level_ = version ? version->level_ : 0;
    display.smooth_ = version && version->smooth_;
    state.mesh_busy_ = true;
    state.mesh_error_ = false;
    model_.Restore(std::move(state));
    view_->Update(model_.Get());
    mesh_worker_ = std::jthread([weak = events_, ticket = ++mesh_ticket_, display,
                                 source = std::move(source), path = std::move(path)](
                                    std::stop_token stop) {
        MeshReady result{.ticket_ = ticket};
        try {
            auto mesh = EditSurface(*source);
            if (mesh && !source->offsets_.empty() && !stop.stop_requested()) {
                TS::Surface::KnifeOps::Stroke::Edges edges;
                auto cut = path.Apply(*mesh, source->offsets_.size() - 1, &edges);
                if (cut && !edges.empty() && !stop.stop_requested()) {
                    if (auto cage = SculptCage(*cut)) {
                        result.version_ = EvaluateMesh(cage, display, stop);
                    }
                    if (result.version_) {
                        auto selected = std::make_shared<PartIds>();
                        selected->reserve(edges.size());
                        for (const auto& [a, b] : edges) {
                            selected->push_back(EdgeId(a, b));
                        }
                        std::sort(selected->begin(), selected->end());
                        selected->erase(std::unique(selected->begin(), selected->end()), selected->end());
                        result.selection_ = std::move(selected);
                    }
                }
            }
        } catch (const std::exception&) {
            result = MeshReady{.ticket_ = ticket};
        }
        while (!stop.stop_requested()) {
            const auto channel = weak.lock();
            if (!channel || channel->TryPost(result)) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
    });
}
}
