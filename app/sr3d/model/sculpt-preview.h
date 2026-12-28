/**
 * @file sculpt-preview.h
 * @brief Serialize tiled previews independently of the stroke's geometry worker.
 */
#ifndef APP_SR3D_MODEL_SCULPT_PREVIEW_H
#define APP_SR3D_MODEL_SCULPT_PREVIEW_H

#include "sculpt.h"
#include "sculpt-tiles.h"

#include <condition_variable>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>

namespace XOS::Sr3d::Detail {

/**
 * @brief One active and at most one pending immutable surface per interactive gesture.
 * A newer pending surface inherits all modifications since the active frame.
 */
class SculptPreview final {
public:

    /** @brief Start a single consumer on the first live preview. */
    SculptPreview(
        std::shared_ptr<const Cage>       source,
        SculptResult                      original,
        SculptResult                      baseline,
        std::function<void(SculptResult)> preview,
        std::stop_token                   stop);

    /**
     * @brief Transfer a frozen surface and its changes without waiting for tessellation.
     * @param surface Current position and attribute snapshot.
     * @param ids Sparse edits since the previous submission, emptied on acceptance.
     * @param bits Dense changed vertex mask, emptied on acceptance.
     */
    void Submit(
        std::shared_ptr<const TS::Surface::Mesh> surface,
        std::vector<uint32_t>&                   ids,
        std::vector<uint64_t>&                   bits,
        SculptGeometry                           geometry = {});

    /**
     * @brief Drain accepted work before the stroke is committed.
     * @return Last complete display, or null when cancelled.
     */
    [[nodiscard]] SculptResult Finish();

private:

    void Run(std::stop_token shutdown);

    const std::shared_ptr<const Cage>        source_;
    const SculptResult                       original_;
    const std::function<void(SculptResult)>  preview_;
    const std::stop_token                    stop_;
    SculptResult                             latest_;
    std::mutex                               mutex_;
    std::condition_variable_any              ready_;
    std::exception_ptr                       failure_;
    std::shared_ptr<const TS::Surface::Mesh> pending_;
    SculptGeometry                           pending_geometry_;
    std::vector<uint32_t>                    touched_;
    std::vector<uint64_t>                    changed_;
    bool                                     finishing_ = false;
    // Destroy first so even an exceptional exit joins before releasing the snapshots.
    std::jthread worker_;
};

}
#endif
