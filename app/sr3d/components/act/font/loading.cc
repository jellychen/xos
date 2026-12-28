/**
 * @file loading.cc
 * @brief Resolve the latest viewport after input, with no growing scroll backlog.
 */
#include "c.h"
#include "row.h"
#include "components/ui/view/controller/container/list-view.h"
#include "common/thread/post-task-and-reply.h"
#include <cmath>

namespace XOS::Sr3d::Detail {

void FontController::Schedule() {
    if (scheduled_ || !ready_ || host_.expired()) {
        return;
    }
    scheduled_ = app_->GetTaskRunner().TryPost(Common::TaskQueue::Task([weak = Weak()] {
        if (auto self = weak.lock()) {
            self->scheduled_ = false;
            self->Pump();
        }
    }));
}

void FontController::Pump() {
    // Recompute, rather than queue, the window of interest. Fast scrolls can
    // leave at most four outstanding opens; a recycled row never owns a reply.
    if (host_.expired() || !model_.Count()) {
        return;
    }
    const auto top    = list_->GetScrollOffset();
    const auto height = list_->GetBounds().height();
    const auto first  = std::min(model_.Count(), static_cast<std::size_t>(top / FontRow::kHeight));
    const auto last   = std::min(
        model_.Count(), static_cast<std::size_t>(std::ceil((top + height) / FontRow::kHeight)));
    wanted_.clear();
    const auto want = [this](std::size_t row) {
        const auto face = model_.AtFace(row);
        wanted_.push_back(face);
        if (pending_.size() >= kParallel || cache_.Find(face) || pending_.contains(face)) {
            return;
        }
        auto job = Common::PostTaskAndReplyWithResult<FontSample, FontSample>(
            workers_,
            app_->GetTaskRunner(),
            Common::OnceCallback<FontSample()>(
                [face, name = model_.At(row).name_] { return PrepareSample(face, name); }),
            Common::OnceCallback<void(FontSample)>([weak = Weak(), face](FontSample sample) {
                if (auto self = weak.lock()) {
                    self->Loaded(face, std::move(sample));
                }
            }));
        if (job) {
            pending_.insert(face);
        }
    };
    want(model_.Row());
    for (auto i = first; i < last; ++i) {
        if (i != model_.Row()) {
            want(i);
        }
    }
    for (unsigned n = 0; n < 4; ++n) {
        if (last + n < model_.Count()) {
            want(last + n);
        }
        if (first > n) {
            want(first - n - 1);
        }
    }
}

void FontController::Loaded(Face key, FontSample value) {
    if (host_.expired()) {
        return;
    }
    pending_.erase(key);
    cache_.Store(key, std::move(value), wanted_);
    if (model_.Selected() == key) {
        Preview();
    }
    // Compare by catalog identity, never by a row number captured before a filter change.
    const auto first = static_cast<std::size_t>(list_->GetScrollOffset() / FontRow::kHeight);
    const auto end   = std::min(model_.Count(), first + list_->GetRealizedCount() + 4);
    for (auto i = first > 4 ? first - 4 : 0; i < end; ++i) {
        if (model_.AtFace(i) == key) {
            list_->RefreshItem(i);
            break;
        }
    }
    Schedule();
}

}
