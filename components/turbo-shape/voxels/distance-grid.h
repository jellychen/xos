/**
 * @file distance-grid.h
 * @brief Stores signed distances in sparse, sorted lattice columns.
 */

#ifndef TS_VOXELS_DISTANCE_GRID_H
#define TS_VOXELS_DISTANCE_GRID_H

#include <array>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

#include <glm/vec3.hpp>

namespace XOS::TS::Detail {

using Lattice   = glm::ivec3;
using Triangle3 = std::array<glm::dvec3, 3>;

/**
 * @brief Owns narrow-band samples and derives the sign of unsampled interior intervals.
 */
class DistanceGrid final {
public:

    using Sample  = std::pair<int, float>;
    using Line    = std::vector<Sample>;
    using Key     = uint64_t;
    using Columns = std::unordered_map<Key, Line>;

    /**
     * @brief Initializes the distance grid from the supplied parameters.
     * @param spacing Spacing.
     * @param band Half-width of the narrow band in voxels.
     */
    DistanceGrid(float spacing, float band) : spacing_(spacing), limit_(spacing * band) {
    }

    /**
     * @brief Computes the column result for level sets.
     * @param x X component.
     * @param y Y component.
     * @return Column.
     */
    static Key Column(int x, int y) noexcept {
        return (Key(uint32_t(x)) << 32) | uint32_t(y);
    }

    /**
     * @brief Computes the position result for level sets.
     * @param key Key identifying the stored element.
     * @param z Z component.
     * @return Position.
     */
    static Lattice Position(Key key, int z) noexcept {
        return {int32_t(key >> 32), int32_t(uint32_t(key)), z};
    }

    /**
     * @brief Retrieves the spacing of the distance grid.
     * @return Spacing.
     */
    [[nodiscard]] float Spacing() const noexcept {
        return spacing_;
    }

    /**
     * @brief Retrieves the limit of the distance grid.
     * @return Limit.
     */
    [[nodiscard]] float Limit() const noexcept {
        return limit_;
    }

    /**
     * @brief Checks whether the distance grid contains no elements.
     * @return True when the active range is empty.
     */
    [[nodiscard]] bool Empty() const noexcept {
        return lines_.empty();
    }

    /**
     * @brief Retrieves the lines of the distance grid.
     * @return Borrowed lines reference, valid while the underlying storage is unchanged.
     */
    [[nodiscard]] const Columns& Lines() const noexcept {
        return lines_;
    }

    /**
     * @brief Accesses the element at the requested position.
     * @param p Sample or position in model space.
     * @return Value at the specified index.
     */
    [[nodiscard]] float At(const Lattice& p) const;

    /**
     * @brief Tests whether the requested sample is in the active range.
     * @param p Sample or position in model space.
     * @return True if the requested operation succeeds.
     */
    [[nodiscard]] bool Active(const Lattice& p) const;

    /**
     * @brief Discards the current contents.
     */
    void Clear() {
        lines_.clear();
        interior_.clear();
    }

    /**
     * @brief Performs the rasterize step for level sets.
     * @param triangles Triangles in input order.
     * @param solid Classify from unbounded space instead of oriented crossings.
     */
    void Rasterize(const std::vector<Triangle3>& triangles, bool solid = false);

    /**
     * @brief Resolves alternating face signs and isolated body-diagonal pairs.
     * @return True after one or more bounded local sample corrections.
     */
    [[nodiscard]] bool ResolveAmbiguities();

    /**
     * @brief Refresh interior spans from the signed narrow band.
     */
    void FloodFill();

    /**
     * @brief Returns the current displacement.
     * @param distance Distance in model units.
     */
    void Offset(float distance);

    /**
     * @brief Applies a Laplacian smoothing step to the active distance field.
     */
    void Laplacian();

    /**
     * @brief Combines the two inputs into a single result.
     * @param a First operand.
     * @param b Second operand.
     * @param intersection Flag controlling intersection.
     * @param difference Flag controlling difference.
     */
    void Combine(const DistanceGrid& a, const DistanceGrid& b, bool intersection, bool difference);

    /**
     * @brief Performs the visit step for level sets.
     * @param action Action.
     */
    template <class Action>
    void Visit(Action action) const {
        for (const auto& [key, line] : lines_) {
            for (const auto& [z, value] : line) {
                action(Position(key, z), value);
            }
        }
    }

    /**
     * @brief Scans six-neighbor stencils using monotone depth cursors.
     * @param action Receives position, value and three pairs of neighbors in axis order.
     * Each pair contains the positive and negative sample with their active flags.
     */
    template <class Action>
    void VisitNeighbors(Action action) const {
        using Runs    = std::vector<std::pair<int, int>>;
        using Reading = std::pair<float, bool>;
        constexpr std::array<Lattice, 6> directions{
            Lattice(1, 0, 0),
            Lattice(-1, 0, 0),
            Lattice(0, 1, 0),
            Lattice(0, -1, 0),
            Lattice(0, 0, 1),
            Lattice(0, 0, -1)};
        for (const auto& [key, line] : lines_) {
            const auto                 origin = Position(key, 0);
            std::array<const Line*, 6> neighbors{};
            std::array<const Runs*, 6> spans{};
            std::array<size_t, 6>      cursor{}, run{};
            for (size_t i = 0; i < directions.size(); ++i) {
                const auto q      = origin + directions[i];
                const auto column = Column(q.x, q.y);
                if (auto found = lines_.find(column); found != lines_.end()) {
                    neighbors[i] = &found->second;
                    if (auto range = interior_.find(column); range != interior_.end()) {
                        spans[i] = &range->second;
                    }
                }
            }
            for (const auto& [z, value] : line) {
                std::array<Reading, 6> samples;
                for (size_t i = 0; i < directions.size(); ++i) {
                    samples[i] = {limit_, false};
                    if (!neighbors[i]) {
                        continue;
                    }
                    const auto& column = *neighbors[i];
                    const int   depth  = z + directions[i].z;
                    auto&       index  = cursor[i];
                    while (index < column.size() && column[index].first < depth) {
                        ++index;
                    }
                    if (index < column.size() && column[index].first == depth) {
                        samples[i] = {column[index].second, true};
                    } else if (spans[i]) {
                        const auto& intervals = *spans[i];
                        auto&       active    = run[i];
                        while (active < intervals.size() && intervals[active].second < depth) {
                            ++active;
                        }
                        if (active < intervals.size() && intervals[active].first <= depth) {
                            samples[i].first = -limit_;
                        }
                    }
                }
                action(Position(key, z), value, samples);
            }
        }
    }

private:

    /**
     * @brief Adds the new entry at the specified position.
     * @param line Line in model coordinates.
     * @param z Z component.
     * @param value Value to store or compare.
     */
    static void Insert(Line& line, int z, float value);

    /**
     * @brief Scales a nonzero vector to unit length.
     * @param initial Flag controlling initial.
     */
    void Normalize(bool initial);

    /**
     * @brief Performs the track step for level sets.
     */
    void Track();

    /**
     * @brief Removes leading and trailing whitespace in place.
     */
    void Trim();

    /**
     * @brief Updates the interior.
     */
    void UpdateInterior();

    /** @brief Sign distances from six-connected exterior reachability across uncut lattice edges.
     */
    bool FillExterior(const std::vector<Triangle3>& triangles);

    /**
     * @brief Spacing.
     */
    float spacing_;

    /**
     * @brief Limit.
     */
    float limit_;

    /**
     * @brief Lines.
     */
    Columns lines_;

    /**
     * @brief Interior in storage order.
     */
    std::unordered_map<Key, std::vector<std::pair<int, int>>> interior_;
};

}

#endif
