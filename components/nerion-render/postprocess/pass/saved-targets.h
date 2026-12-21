/**
 * @file saved-targets.h
 * @brief Retains post-processing checkpoint images for one renderer.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_SAVED_TARGETS_H
#define NXR_RENDER_POSTPROCESS_PASS_SAVED_TARGETS_H

#include "saved-target.h"

#include <map>
#include <vector>

namespace XOS::Nerion {

class PostCapture;

namespace Detail {

struct Frame;

/**
 * @brief Records GPU save operations and publishes them when their submission is accepted.
 */
class SavedTargets final {
public:

    /**
     * @brief Start recording and release images whose last capture owner expired.
     * @param preview True when exporting a scene without replacing its saved checkpoints.
     */
    void Begin(bool preview);

    /**
     * @brief Check whether any live capture has allocated state on this renderer.
     */
    [[nodiscard]] bool Empty() const noexcept {
        return images_.empty();
    }

    /**
     * @brief Copy the stack's current color into the capture's writable image.
     * @param frame Submission that owns the ordered resources and operations.
     * @param source Working image to preserve at this point in the stack.
     * @param capture Logical name to update on this renderer.
     * @param srgb Whether the copied color values already use the sRGB transfer function.
     */
    void Append(Frame& frame, unsigned source, const PostCapture& capture, bool srgb);

    /**
     * @brief Reserve a writable image while retaining the last successful version.
     * @param frame Submission planning the attachment and its writes.
     * @param size Extent in physical pixels.
     * @param hdr Whether the staged target stores half-float color.
     * @param capture Shared identity to publish after submission.
     * @param srgb Whether the staged image contains display-encoded color.
     * @return Frame target index to fill before the submission ends.
     */
    [[nodiscard]] unsigned
    Stage(Frame& frame, PixelSize size, bool hdr, const PostCapture& capture, bool srgb);

    /**
     * @brief Resolve the latest preceding save or the image published in a previous submission.
     * @param frame Submission that will sample the resolved image.
     * @param capture Logical name in the renderer-local cache.
     * @param includeStaged Whether to resolve writes already planned in this submission.
     * @return Sampleable frame target, or no index before the first save.
     */
    [[nodiscard]] std::optional<unsigned>
    Sample(Frame& frame, const PostCapture& capture, bool includeStaged = true) const;

    /**
     * @brief Look up the most recently accepted snapshot independently of this frame's plan.
     * @param capture Logical name in the renderer-local cache.
     * @return Retained record, or null when the renderer has no published image.
     */
    [[nodiscard]] const SavedTarget* Published(const PostCapture& capture) const;

    /**
     * @brief Publish staged copies on success and discard scratch writes after failure.
     * @param frame Submission holding the staged images.
     * @param submitted Whether the backend accepted this frame.
     * @param mayHaveFailedWrites Whether an unsuccessful submission could have modified the spare.
     */
    void Finish(const Frame& frame, bool submitted, bool mayHaveFailedWrites) noexcept;

private:

    /**
     * @brief Cache keyed by the shared handle lifetime, independent of Views and scopes.
     */
    std::map<std::weak_ptr<const std::byte>, SavedTarget, std::owner_less<>> images_;

    /**
     * @brief Stable cache entries with writes planned in the current submission.
     */
    std::vector<SavedTarget*> pending_;

    /**
     * @brief Preview writes are visible inside the frame and discarded when it ends.
     */
    bool preview_{};
};

}  // namespace Detail
}  // namespace XOS::Nerion
#endif
