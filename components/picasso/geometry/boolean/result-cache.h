/**
 * @file result-cache.h
 * @brief Bounded per-thread reuse for repeated small path operations.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_RESULT_CACHE_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_RESULT_CACHE_H

#include "../path-operation.h"

#include <array>
#include <bit>
#include <cstdint>
#include <deque>

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Retain successful results only after seeing a small input more than once.
 * @details The two paths and the returned path are copied. No caller storage is borrowed
 * beyond a lookup. Full geometry comparison prevents collisions and stale address reuse.
 */
class ResultCache {
public:

    /**
     * @brief Decide whether this pair fits the lookup budget.
     * @param first First operand.
     * @param second Second operand.
     * @return True for pairs small enough to validate on each hit.
     */
    static bool Eligible(const Path& first, const Path& second) noexcept {
        return first.Commands().size() + second.Commands().size() <= 64;
    }

    /**
     * @brief Look up an exact pair and compute it on a miss.
     * @param first Left operand.
     * @param second Right operand.
     * @param operation Normalized set predicate.
     * @param left Resolved left fill rule.
     * @param right Resolved right fill rule.
     * @param solve Computes an independent result or an explicit failure.
     * @return A new, independently mutable result or no value on solver failure.
     * @throws std::bad_alloc On result or cache allocation failure.
     */
    std::optional<Path> Get(
        const Path&   first,
        const Path&   second,
        PathOperation operation,
        FillRule      left,
        FillRule      right,
        const auto&   solve) {
        const unsigned mode = static_cast<unsigned>(operation) * 4 +
                              (left == FillRule::EVEN_ODD ? 2 : 0) +
                              (right == FillRule::EVEN_ODD ? 1 : 0);
        const auto signature = Digest(second, Digest(first, mode + 1));
        for (auto it = entries_.rbegin(); it != entries_.rend(); ++it) {
            if (it->signature_ == signature && it->mode_ == mode && Same(first, it->first_) &&
                Same(second, it->second_)) {
                return it->result_;
            }
        }
        auto output = solve();
        if (!output) {
            return output;
        }

        /*
         * Filter single-use inputs before copying any commands. A collision
         * here can only admit an extra entry, never return another path.
         */
        auto& recent = recent_[signature % recent_.size()];
        if (recent != signature) {
            recent = signature;
            return output;
        }
        const size_t     cost   = sizeof(Entry) + sizeof(PathCommand) * (first.Commands().size() +
                                                                   second.Commands().size() +
                                                                   output->Commands().size());
        constexpr size_t kLimit = 128 * 1024;
        if (cost > kLimit / 4) {
            return output;
        }
        while (bytes_ + cost > kLimit || entries_.size() >= 128) {
            bytes_ -= entries_.front().cost_;
            entries_.pop_front();
        }
        entries_.push_back({signature, mode, cost, first, second, *output});
        bytes_ += cost;
        return output;
    }

private:

    /**
     * @brief A fully owned input pair, resolved predicate and its output.
     */
    struct Entry {
        /**
         * @brief Digest used to reject unrelated command streams before comparison.
         */
        std::uint64_t signature_;

        /**
         * @brief Packed operation and resolved fill rules for both operands.
         */
        unsigned mode_;

        /**
         * @brief Storage charged to this entry in bytes.
         */
        size_t cost_;

        /**
         * @brief Owned left operand snapshot.
         */
        Path first_;

        /**
         * @brief Owned right operand snapshot.
         */
        Path second_;

        /**
         * @brief Independent output snapshot copied on a cache hit.
         */
        Path result_;
    };

    /**
     * @brief Mix all meaningful coordinate bits, including the sign of zero.
     * @param path Input geometry.
     * @param seed Previous operand digest or operation tag.
     * @return Non-authoritative lookup key.
     */
    static std::uint64_t Digest(const Path& path, std::uint64_t seed) noexcept {
        constexpr std::uint64_t kMix = 0x9e3779b97f4a7c15ULL;
        for (const auto& command : path.Commands()) {
            seed = (seed ^ static_cast<unsigned>(command.verb_)) * kMix;
            for (size_t i = 0; i < command.PointCount(); ++i) {
                const auto p = command.points_[i];
                seed         = std::rotl(seed ^ std::bit_cast<std::uint64_t>(p.x_), 23) * kMix;
                seed         = std::rotl(seed ^ std::bit_cast<std::uint64_t>(p.y_), 29) * kMix;
            }
        }
        return seed ^ (seed >> 32);
    }

    /**
     * @brief Confirm every command and coordinate bit before reusing an entry.
     * @param a Current input.
     * @param b Stored input.
     * @return True if both paths supply the same geometry.
     */
    static bool Same(const Path& a, const Path& b) noexcept {
        const auto x = a.Commands(), y = b.Commands();
        if (x.size() != y.size()) {
            return false;
        }
        for (size_t i = 0; i < x.size(); ++i) {
            if (x[i].verb_ != y[i].verb_) {
                return false;
            }
            for (size_t j = 0; j < x[i].PointCount(); ++j) {
                const auto p = x[i].points_[j], q = y[i].points_[j];
                if (std::bit_cast<std::uint64_t>(p.x_) != std::bit_cast<std::uint64_t>(q.x_) ||
                    std::bit_cast<std::uint64_t>(p.y_) != std::bit_cast<std::uint64_t>(q.y_)) {
                    return false;
                }
            }
        }
        return true;
    }

    /**
     * @brief Admission history, independent of result ownership.
     */
    std::array<std::uint64_t, 1024> recent_{};

    /**
     * @brief Oldest admitted entry first.
     */
    std::deque<Entry> entries_;

    /**
     * @brief Current entry and command payload size in bytes.
     */
    size_t bytes_ = 0;
};

}

#endif
