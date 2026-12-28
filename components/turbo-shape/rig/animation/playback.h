/**
 * @file playback.h
 * @brief Bounds reuse of validated playback meshes across exact frame requests.
 */

#ifndef TS_RIG_ANIMATION_PLAYBACK_H
#define TS_RIG_ANIMATION_PLAYBACK_H

#include "soup/soup.h"

#include <list>
#include <map>
#include <memory>

namespace XOS::TS::Rig::Detail {

/**
 * @brief Least-recently-used previews for a single unchanged binding and action.
 */
class Playback final {
public:

    /**
     * @brief Creates an empty playback cache.
     * @param bytes Budget for packed mesh data and tracked entries.
     */
    explicit Playback(size_t bytes);

    /**
     * @brief Borrows a checked preview and promotes its timestamp.
     * @param frame Exact finite frame time.
     * @return Retained mesh or null on a miss.
     */
    [[nodiscard]] std::shared_ptr<const Soup> Find(double frame);

    /**
     * @brief Adds a newly validated frame if it fits within the byte budget.
     * @param frame Time of the completed evaluation.
     * @param mesh Immutable result of the solid check.
     */
    void Remember(double frame, const std::shared_ptr<const Soup>& mesh);

    /**
     * @brief Drops retained frames on every change to geometry or animation inputs.
     */
    void Clear() noexcept;

    /**
     * @brief Reports the estimated size of retained mesh data and entries.
     * @return Bytes charged against this cache.
     */
    [[nodiscard]] size_t Bytes() const noexcept;

private:

    /**
     * @brief Time, charged bytes and validated geometry for one sampled frame.
     */
    struct Entry {
        /**
         * @brief Exact timeline key and charged memory.
         */
        double frame_;
        size_t bytes_;

        /**
         * @brief Retained immutable result, released on eviction.
         */
        std::shared_ptr<const Soup> mesh_;
    };

    /**
     * @brief Charge limit and current usage, excluding allocator overhead.
     */
    size_t budget_;
    size_t used_ = 0;

    /**
     * @brief Stable list nodes ordered from most recent to least recent.
     */
    std::list<Entry>                             entries_;
    std::map<double, std::list<Entry>::iterator> index_;
};

}

#endif
