/**
 * @file topology-order.h
 * @brief Maps sparse handles to first-encounter indices and back.
 * @details C++20 adaptation of SolidCraft kernel-api topology. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_TOPOLOGY_ORDER_H
#define TS_SOLID_TOPO_TOPOLOGY_ORDER_H

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief Bidirectional numbering of one kind of topological entity.
 */
class TopologyOrder {
public:

    /**
     * @brief Looks up a native handle.
     * @param id Native entity identifier.
     * @return Zero-based canonical index or no value for a missing identifier.
     */
    [[nodiscard]] std::optional<std::uint32_t> Index(std::uint64_t id) const noexcept {
        if (id < ids_.size() && ids_[id] == id) {
            return std::uint32_t(id);
        }
        if (index_.empty()) {
            const auto it = std::find(ids_.begin(), ids_.end(), id);
            if (it == ids_.end()) {
                return {};
            }
            return std::uint32_t(it - ids_.begin());
        }
        const auto it = index_.find(id);
        if (it == index_.end()) {
            return {};
        }
        return it->second;
    }

    /**
     * @brief Exposes canonical index to native identifier lookup.
     * @return Borrowed table in first-encounter order.
     */
    [[nodiscard]] std::span<const std::uint64_t> Ids() const noexcept {
        return ids_;
    }

private:

    friend class Topology;

    /**
     * @brief Preallocates both sides for a known number of entities.
     * @param count Expected unique identifiers.
     */
    void Reserve(std::size_t count) {
        ids_.reserve(count);
        if (count > scan_limit_) {
            index_.reserve(count);
        }
    }

    /**
     * @brief Registers an identifier at its first occurrence.
     * @param id Native identifier.
     * @return Canonical number or no value for a new entity outside the index space.
     */
    [[nodiscard]] std::optional<std::uint32_t> Meet(std::uint64_t id) {
        /*
         * Small faces keep a single contiguous list. Promote once, in encounter order.
         */
        if (index_.empty()) {
            if (const auto known = Index(id)) {
                return known;
            }
            if (ids_.size() < scan_limit_) {
                ids_.push_back(id);
                return std::uint32_t(ids_.size() - 1);
            }
            for (std::uint32_t i = 0; i < ids_.size(); ++i) {
                index_.emplace(ids_[i], i);
            }
        }
        if (ids_.size() > UINT32_MAX) {
            return Index(id);
        }
        const auto [it, first] = index_.try_emplace(id, std::uint32_t(ids_.size()));
        if (first) {
            ids_.push_back(id);
        }
        return it->second;
    }

    /**
     * @brief Maximum number of identifiers searched without allocating hash nodes.
     */
    static constexpr std::size_t scan_limit_ = 16;

    /**
     * @brief Inverse and forward number tables.
     */
    std::unordered_map<std::uint64_t, std::uint32_t> index_;
    std::vector<std::uint64_t>                       ids_;
};

}

#endif
