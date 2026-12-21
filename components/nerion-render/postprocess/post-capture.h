/**
 * @file post-capture.h
 * @brief Identifies a retained image captured between ordered image effects.
 */

#ifndef NXR_RENDER_POSTPROCESS_POST_CAPTURE_H
#define NXR_RENDER_POSTPROCESS_POST_CAPTURE_H

#include <cstddef>
#include <memory>

namespace XOS::Nerion {
namespace Detail {
class SavedTargets;
}

/**
 * @brief Shared name for one checkpoint in a post-process stack.
 * @details Add PostEffect::Save(capture) to publish a GPU image on the renderer executing
 * that stack. Copies share a name. Each Isolated instance owns its own image for that name.
 */
class PostCapture final {
public:

    /**
     * @brief Create a handle that initially has no image on any renderer.
     */
    PostCapture() : key_(std::make_shared<const std::byte>()) {
    }

    /**
     * @brief Share the same capture identity.
     */
    PostCapture(const PostCapture&) noexcept = default;

    /**
     * @brief Share the assigned identity and release this handle's previous reference.
     */
    PostCapture& operator=(const PostCapture&) noexcept = default;

private:

    friend class Detail::SavedTargets;

    /**
     * @brief Stable lifetime shared by each handle or effect that uses this capture.
     */
    std::shared_ptr<const std::byte> key_;
};

}  // namespace XOS::Nerion
#endif
