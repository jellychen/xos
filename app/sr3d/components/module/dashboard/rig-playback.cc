/**
 * @file rig-playback.cc
 * @brief Sample all visible rigs on one worker, sharing the scene transport's clock.
 */
#include "renderer.h"
#include "app/sr3d/model/rig-editor.h"
#include "components/nerion/scene/mesh.h"
#include <condition_variable>
#include <mutex>
#include <thread>

namespace XOS::Sr3d::Detail {
namespace {
struct SampledRig {
    size_t                                  index_;
    std::shared_ptr<const MeshVersion>      version_;
    std::shared_ptr<const Nerion::Geometry> geometry_;
};

struct RigFrame {
    std::weak_ptr<int>      epoch_;
    std::vector<SampledRig> entries_;
};
}

/** @brief Keep at most one pending seek while a posed surface is being validated. */
class RigPlayback final {
public:

    explicit RigPlayback(std::weak_ptr<WindowEvents> events)
        : events_(std::move(events)), thread_([this](std::stop_token token) { Run(token); }) {
    }

    ~RigPlayback() {
        thread_.request_stop();
        wake_.notify_all();
    }

    void Submit(RigFrame request, double time) {
        std::lock_guard lock(mutex_);
        pending_ = std::move(request);
        time_    = time;
        wake_.notify_one();
    }

private:

    void Run(std::stop_token token) {
        std::weak_ptr<int>                      epoch;
        std::vector<std::unique_ptr<RigEditor>> clips;
        while (!token.stop_requested()) {
            RigFrame frame;
            double   at;
            {
                std::unique_lock lock(mutex_);
                wake_.wait(lock, token, [&] { return pending_.has_value(); });
                if (token.stop_requested()) {
                    return;
                }
                frame = std::move(*pending_);
                pending_.reset();
                at = time_;
            }
            if (epoch.expired() || epoch.lock() != frame.epoch_.lock() ||
                clips.size() != frame.entries_.size()) {
                clips.clear();
                epoch = frame.epoch_;
                clips.resize(frame.entries_.size());
            }
            if (epoch.expired()) {
                continue;
            }
            for (size_t i = 0;
                 i < frame.entries_.size() && !token.stop_requested() && !epoch.expired();
                 ++i) {
                auto& row  = frame.entries_[i];
                auto& clip = clips[i];
                try {
                    if (!clip) {
                        auto& m = *row.version_;
                        clip    = std::make_unique<RigEditor>(m.cage_, m.smooth_, m.rig_);
                        (void)clip->Run({RigOp::OPEN});
                    }
                    row.geometry_ = clip->Sample(at);
                } catch (const std::exception&) {
                    row.geometry_.reset();
                }
            }
            if (!epoch.expired()) {
                if (auto bus = events_.lock()) {
                    (void)bus->TryPost(std::move(frame));
                }
            }
        }
    }

    std::weak_ptr<WindowEvents> events_;
    std::mutex                  mutex_;
    std::condition_variable_any wake_;
    std::optional<RigFrame>     pending_;
    double                      time_ = 0;
    std::jthread                thread_;
};

void DashboardRenderer::BindRigPlayback(const std::shared_ptr<WindowEvents>& bus) {
    rig_sample_ = bus->Subscribe<RigFrame>([this](const RigFrame& frame) {
        if (!rig_epoch_ || rig_epoch_ != frame.epoch_.lock()) {
            return;
        }
        bool changed = false;
        for (auto& row : frame.entries_) {
            if (row.index_ >= entries_.size() || !row.geometry_) {
                continue;
            }
            auto& entry = entries_[row.index_];
            if (entry.version_ != row.version_ || entry.root_->Children().empty()) {
                continue;
            }
            if (auto mesh =
                    std::dynamic_pointer_cast<Nerion::Mesh>(entry.root_->Children().front())) {
                entry.shading_.reset();
                mesh->SetGeometry(row.geometry_);
                changed = true;
            }
        }
        if (changed) {
            Invalidate();
        }
    });
}

void DashboardRenderer::SeekRigs(double seconds) {
    if (input_.rig_ || input_.edit_ || input_.brush_radius_) {
        return;
    }
    RigFrame frame;
    for (size_t i = 0; i < entries_.size() && i < input_.objects_.size(); ++i) {
        const auto& version = entries_[i].version_;
        if (version && version->rig_ && !input_.objects_[i].hidden_) {
            frame.entries_.push_back({i, version, {}});
        }
    }
    if (frame.entries_.empty()) {
        return;
    }
    if (!rig_playback_) {
        rig_playback_ = std::make_shared<RigPlayback>(events_);
    }
    if (!rig_epoch_) {
        rig_epoch_ = std::make_shared<int>(0);
    }
    frame.epoch_ = rig_epoch_;
    rig_playback_->Submit(std::move(frame), seconds);
}

void DashboardRenderer::ResetRigs() {
    if (!rig_epoch_) {
        return;
    }
    rig_epoch_.reset();
    if (rig_playback_) {
        rig_playback_->Submit({}, 0);
    }
    for (size_t i = 0; i < entries_.size() && i < input_.objects_.size(); ++i) {
        auto& entry = entries_[i];
        if (!entry.version_ || !entry.version_->rig_ || entry.root_->Children().empty()) {
            continue;
        }
        if (auto mesh = std::dynamic_pointer_cast<Nerion::Mesh>(entry.root_->Children().front())) {
            entry.shading_.reset();
            mesh->SetGeometry(entry.version_->display_);
            SyncShading(entry, i, input_);
        }
    }
}
}
