/**
 * @file resident-bvh.h
 * @brief Retain a built hierarchy independently of its geometry.
 */

#ifndef PARALLIX_CORE_RESIDENT_BVH_H
#define PARALLIX_CORE_RESIDENT_BVH_H

#include <cstdint>
#include <memory>
#include <vector>

namespace XOS::Parallix {

class Bvh;
struct Value;

namespace IR {
class Builder;
}

namespace Detail {
struct BvhRefit;
struct DeviceMemory;
struct ResidentContext;
}

/**
 * @brief Share a scene built by Computer::Build. Copies see ordered refits on the same queue.
 */
class ResidentBvh final {
public:

    /**
     * @brief Bind the scene inside a node recording callback.
     * @return Handle for spatial operations.
     * @throws std::logic_error For a moved handle or an invalid recording.
     */
    [[nodiscard]] Value Bind() const;

    /**
     * @brief Bind the scene in a reusable explicit graph.
     * @param graph Destination builder.
     * @return ID for spatial operations.
     * @throws std::logic_error For a moved handle or exhausted IDs.
     */
    [[nodiscard]] std::uint32_t Bind(IR::Builder& graph) const;

    /**
     * @brief Wait for queued work and copy the packed hierarchy to the host.
     * @return Independent host snapshot.
     * @throws std::invalid_argument For an out-of-range resident vertex ID.
     * @throws std::logic_error For a moved handle.
     * @throws std::runtime_error On device failure.
     */
    [[nodiscard]] Bvh Get() const;

private:

    friend class Computer;

    /**
     * @brief Reserve creation for successful builds on an owning computer.
     */
    ResidentBvh() = default;

    /**
     * @brief Measure the packed layout in 32-bit words.
     * @return Number of words, including the header.
     * @throws std::logic_error For a moved handle.
     */
    [[nodiscard]] std::uint32_t Words() const;

    /**
     * @brief Submission queue shared by the builder and every consumer.
     */
    std::shared_ptr<Detail::ResidentContext> owner_;

    /**
     * @brief Layout and cached update programs shared across handle copies.
     */
    std::shared_ptr<Detail::BvhRefit> refit_;

    /**
     * @brief Device allocation for native compute adapters.
     */
    std::shared_ptr<Detail::DeviceMemory> native_;

    /**
     * @brief CPU executors require live uint32_t objects for atomic_ref.
     */
    std::shared_ptr<std::vector<std::uint32_t>> host_;
};

}  // namespace XOS::Parallix

#endif
