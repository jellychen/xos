/**
 * @file isolator.h
 * @brief Retains editable profile parameters between independent lathe previews.
 */

#ifndef TS_LATHE_ISOLATOR_H
#define TS_LATHE_ISOLATOR_H

#include "performer.h"

#include "base/containers/noncopyable.h"

namespace XOS::TS::Lathe {

/**
 * @brief Owns one profile and its two resolution controls at a stable address.
 */
class Isolator final : public Base::Noncopyable {
public:

    /**
     * @brief Exposes the stable handle used by the preview owner.
     * @return Borrowed pointer valid until destruction.
     */
    [[nodiscard]] Isolator* GetPtr() noexcept {
        return this;
    }

    /**
     * @brief Accesses the stored profile without permitting edits.
     * @return Borrowed profile valid for the lifetime of this object.
     */
    [[nodiscard]] const Path* GetConstPath() const noexcept {
        return &path_;
    }

    /**
     * @brief Exposes the profile for editing before the next build.
     * @return Borrowed profile valid for the lifetime of this object.
     */
    [[nodiscard]] Path* GetPath() noexcept {
        return &path_;
    }

    /**
     * @brief Sets the profile resolution for future previews.
     * @param count Uniform intervals per cubic, at least two for a valid surface.
     */
    void SetSegmentsCount(size_t count) noexcept {
        segments_count_ = count;
    }

    /**
     * @brief Sets the angular resolution for future previews.
     * @param steps Number of sectors per revolution, at least three.
     */
    void SetSteps(size_t steps) noexcept {
        steps_ = steps;
    }

    /**
     * @brief Builds a new surface without retaining its vertex or index buffers.
     * @return Owned mesh or null for an invalid profile or resolution.
     */
    [[nodiscard]] std::shared_ptr<Soup> Build() {
        return Performer::Do(path_, segments_count_, steps_);
    }

private:

    /**
     * @brief Profile owned by this preview session.
     */
    Path path_;

    /**
     * @brief Uniform intervals per cubic span.
     */
    size_t segments_count_ = 8;

    /**
     * @brief Angular sectors in one complete turn.
     */
    size_t steps_ = 8;
};

}

#endif
