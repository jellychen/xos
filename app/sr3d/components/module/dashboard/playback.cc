/** @file playback.cc
 *  @brief Apply transport events without rebuilding viewport geometry or recording transforms.
 */
#include "renderer.h"
#include "app/sr3d/event/timeline.h"
#include "app/sr3d/model/playback.h"
#include "components/nerion/scene/object-3d.h"
#include "components/nerion/renderable/transformer.h"
#include <iostream>

namespace XOS::Sr3d::Detail {
void DashboardRenderer::BindPlayback(const std::shared_ptr<WindowEvents>& bus) {
    BindRigPlayback(bus);
    // Keep selection intact while removing the transform handles from a moving subject.
    preview_visibility_ = bus->Subscribe<PreviewStatus>([this](PreviewStatus status) {
        const bool visible = status != PreviewStatus::PLAYING && status != PreviewStatus::DROPPING;
        if (transformer_ && transformer_->visible_ != visible) {
            transformer_->visible_ = visible;
            Invalidate(false);
        }
    });
    read_motion_        = bus->Subscribe<ReadMotionPose>([this](const ReadMotionPose& request) {
        if (unsigned(request.index_) < entries_.size()) {
            request.receive_(Playback::Read(*entries_[request.index_].root_));
        }
    });
    seek_motion_        = bus->Subscribe<SeekTimeline>([this](const SeekTimeline& event) {
        picker_.Reset();
        if(event.reset_ || event.trial_>=0)ResetRigs();
        if (!playback_ && event.reset_) {
            return;
        }
        if (playback_ && playback_->Trial() >= 0 && playback_->Trial() != event.trial_) {
            playback_ = playback_->Resume();
        }
        if (event.reset_ || (playback_ && event.trial_ < 0 && playback_->Rate() != event.fps_)) {
            playback_.reset();
        }
        if (!event.reset_) {
            try {
                if (!playback_ || playback_->Trial() != event.trial_) {
                    playback_ = std::make_shared<Playback>(
                        event.fps_, event.simulation_, event.trial_, std::move(playback_));
                    const auto& rows = input_.objects_;
                    for (size_t i = 0; i < std::min(entries_.size(), rows.size()); ++i) {
                        const auto& m = rows[i].motion_;
                        if (rows[i].reference_ || rows[i].hidden_ ||
                            (!m.enabled_ && (!m.keys_ || event.trial_ >= 0))) {
                            continue;
                        }
                        const auto& e      = entries_[i];
                        const auto  center = glm::vec3(e.residual_ * glm::vec4(e.center_, 1));
                        const auto& d      = e.extents_;
                        glm::vec3   size{};
                        for (int axis = 0; axis < 3; ++axis) {
                            size += glm::abs(glm::vec3(e.residual_[axis])) * d[axis];
                        }
                        playback_->Add(
                            int(i),
                            e.root_,
                            m,
                            rows[i].kind_ == 2,
                            center,
                            size,
                            event.curve_ ? event.curve_->launch_ : std::nullopt);
                    }
                }
                if (event.bake_) {
                    playback_->BakeThrough(
                        event.bake_->index_, event.frame_, event.bake_->samples_);
                    return;
                }
                if (event.prepared_) {
                    *event.prepared_ = playback_->Prepare(event.frame_, event.subframe_);
                    if (*event.prepared_ < 1.f) {
                        return;
                    }
                }
                playback_->Seek(event.frame_, event.subframe_, event.trial_weight_);
                if(event.trial_<0 && event.fps_>0)SeekRigs((event.frame_+event.subframe_)/event.fps_);
                if (event.curve_) {
                    playback_->CopyDrop(*event.curve_, event.frame_);
                }
            } catch (const std::exception& error) {
                playback_.reset();
                if (event.failed_) {
                    *event.failed_ = true;
                }
                std::cerr << "Sr3D playback: " << error.what() << '\n';
            }
        }
        if (model_ == pivot_ && pivot_) {
            AlignPivot();
        }
        PublishTransform();
        Invalidate();
    });
}
}
