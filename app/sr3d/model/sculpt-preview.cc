/**
 * @file sculpt-preview.cc
 * @brief Coalesce presentation work while preserving every brush sample.
 */
#include "sculpt-preview.h"

#include "sculpt-levels.h"
#include "sculpt-tiles.h"

#include <stdexcept>
#include <utility>

namespace XOS::Sr3d::Detail {

SculptPreview::SculptPreview(
    std::shared_ptr<const Cage>       source,
    SculptResult                      original,
    SculptResult                      baseline,
    std::function<void(SculptResult)> preview,
    std::stop_token                   stop)
    : source_(std::move(source)),
      original_(std::move(original)),
      preview_(std::move(preview)),
      stop_(stop),
      latest_(std::move(baseline)),
      worker_([this](std::stop_token shutdown) { Run(shutdown); }) {
}

void SculptPreview::Submit(
    std::shared_ptr<const TS::Surface::Mesh> surface,
    std::vector<uint32_t>&                   ids,
    std::vector<uint64_t>&                   bits,
    SculptGeometry                           geometry) {
    if ((!surface && !geometry) || bits.size() > (source_->points_.size() + 63) / 64) {
        throw std::runtime_error("Invalid fixed-topology preview");
    }
    {
        std::lock_guard lock(mutex_);
        if (failure_) {
            std::rethrow_exception(failure_);
        }
        if (!pending_ && !pending_geometry_) {
            touched_.swap(ids);
            changed_.swap(bits);
        } else {
            // Collapse repeated edits to one bit per vertex even for sparse brush types.
            changed_.resize((source_->points_.size() + 63) / 64);
            for (size_t i = 0; i < bits.size(); ++i) {
                changed_[i] |= bits[i];
            }
            for (auto id : ids) {
                changed_[id / 64] |= uint64_t{1} << (id % 64);
            }
            ids.clear();
            bits.clear();
        }
        pending_.swap(surface);
        pending_geometry_.swap(geometry);
    }
    ready_.notify_one();
}

SculptResult SculptPreview::Finish() {
    {
        std::lock_guard lock(mutex_);
        finishing_ = true;
    }
    ready_.notify_one();
    worker_.join();
    if (failure_) {
        std::rethrow_exception(failure_);
    }
    return stop_.stop_requested() ? nullptr : std::move(latest_);
}

void SculptPreview::Run(std::stop_token shutdown) {
    try {
        std::vector<uint32_t> ids;
        std::vector<uint64_t> bits;
        for (;;) {
            std::shared_ptr<const TS::Surface::Mesh> surface;
            SculptGeometry                           geometry;
            {
                std::unique_lock lock(mutex_);
                ready_.wait(
                    lock, shutdown, [&] { return pending_ || pending_geometry_ || finishing_; });
                if (shutdown.stop_requested() || stop_.stop_requested() ||
                    (!pending_ && !pending_geometry_)) {
                    return;
                }
                surface.swap(pending_);
                geometry.swap(pending_geometry_);
                ids.swap(touched_);
                bits.swap(changed_);
            }
            latest_ = CarrySculptLevels(
                original_,
                RenderTiles(
                    source_, surface, latest_, ids, stop_, false, bits, std::move(geometry)));
            if (shutdown.stop_requested() || stop_.stop_requested()) {
                return;
            }
            if (!latest_) {
                throw std::runtime_error("Cannot display the sculpt preview");
            }
            preview_(latest_);
            ids.clear();
            bits.clear();
        }
    } catch (...) {
        std::lock_guard lock(mutex_);
        failure_ = std::current_exception();
    }
}

}
