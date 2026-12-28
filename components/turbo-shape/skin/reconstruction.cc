/**
 * @file reconstruction.cc
 * @brief Extracts a bounded quad surface from the union of intersecting rectangular spans.
 */

#include "mesh.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Skin::Detail {
namespace {

/**
 * @brief Samples signed half-space distances on a padded Cartesian lattice.
 */
struct Grid {
    /**
     * @brief Lower grid corner in model coordinates.
     */
    glm::dvec3 origin_;

    /**
     * @brief Sample spacing in model units.
     */
    double step_;

    /**
     * @brief Sample counts along the three world axes.
     */
    glm::uvec3 size_;

    /**
     * @brief Row-major field values in cell units, negative in the solid.
     */
    std::span<float> field_;
};

/**
 * @brief Rasterizes one tapered span into a narrow box around the edge.
 * @param grid Shared field, initialized to a positive distance.
 * @param network Indexed graph with transported section axes.
 * @param index Undirected edge index.
 * @return False when this edge has no interior samples at the chosen resolution.
 */
bool Rasterize(Grid& grid, const Network& network, size_t index) {
    /*
     * Work in grid units to keep interpolation independent of model scale.
     * Extend interior endpoints into their junction, retaining flat leaf caps.
     */
    const auto   edge = network.graph_.edges_[index];
    const auto&  a    = network.graph_.nodes_[edge.x];
    const auto&  b    = network.graph_.nodes_[edge.y];
    const auto&  port = network.ports_[2 * index];
    const auto   x = port.across_, z = port.axis_, y = glm::cross(z, x);
    const auto   start = (a.position_ - grid.origin_) / grid.step_;
    const auto   end   = (b.position_ - grid.origin_) / grid.step_;
    const auto   r = a.radius_ / grid.step_, s = b.radius_ / grid.step_;
    const double length = glm::distance(a.position_, b.position_) / grid.step_;
    const double before = network.Incident(edge.x).size() == 1 ? 0 : std::min(r.x, r.y);
    const double after  = network.Incident(edge.y).size() == 1 ? 0 : std::min(s.x, s.y);
    const auto   extent = glm::abs(x) * std::max(r.x, s.x) + glm::abs(y) * std::max(r.y, s.y) + 1.0;
    const auto   first = start - before * z, last = end + after * z;
    const glm::uvec3 low(glm::max(glm::floor(glm::min(first, last) - extent), glm::dvec3(0)));
    const glm::uvec3 high(
        glm::min(glm::ceil(glm::max(first, last) + extent), glm::dvec3(grid.size_) - 1.0));

    /*
     * Reuse row projections. The union takes the minimum of the signed box fields.
     */
    bool covered = false;
    for (uint32_t k = low.z; k <= high.z; ++k) {
        for (uint32_t j = low.y; j <= high.y; ++j) {
            const auto delta = glm::dvec3(low.x, j, k) - start;
            double     u = glm::dot(delta, x), v = glm::dot(delta, y), w = glm::dot(delta, z);
            size_t     offset = (size_t(k) * grid.size_.y + j) * grid.size_.x + low.x;
            for (uint32_t i = low.x; i <= high.x; ++i, ++offset, u += x.x, v += y.x, w += z.x) {
                const auto   radius = glm::mix(r, s, std::clamp(w / length, 0.0, 1.0));
                const double side   = std::max(std::abs(u) - radius.x, std::abs(v) - radius.y);
                const double cap    = std::max(-before - w, w - length - after);
                covered |= side < 0 && cap < 0;
                grid.field_[offset] = std::min(grid.field_[offset], float(std::max(side, cap)));
            }
        }
    }
    return covered;
}

/**
 * @brief Averages the zero crossings of the twelve cube edges.
 * @param values Corner samples in binary XYZ order.
 * @return Cell-local point strictly inside the cube.
 */
glm::dvec3 Crossing(const std::array<float, 8>& values) {
    /*
     * Each edge starts at the corner whose bit for the current axis is clear.
     */
    glm::dvec3 sum(0);
    unsigned   count = 0;
    for (unsigned i = 0; i < 7; ++i) {
        for (unsigned axis = 0; axis < 3; ++axis) {
            const unsigned bit = 1u << axis;
            if ((i & bit) || (values[i] < 0) == (values[i | bit] < 0)) {
                continue;
            }
            glm::dvec3 local(i & 1, (i >> 1) & 1, i >> 2);
            local[axis] = double(values[i]) / (double(values[i]) - values[i | bit]);
            sum += local;
            ++count;
        }
    }
    return glm::clamp(sum / double(count), glm::dvec3(0.001), glm::dvec3(0.999));
}

/**
 * @brief Connects four incident cell vertices around each sign-changing grid edge.
 * @param grid Padded union field with exterior boundary samples.
 * @param limit Maximum faces to stage.
 * @param mesh Private mesh buffers.
 * @return REBUILT for a complete candidate or an explicit failure status.
 */
Status Extract(const Grid& grid, size_t limit, Mesh& mesh) {
    /*
     * Only two Z slices of vertex IDs are needed. Every emitted face references
     * the current cell and three cells already visited in row-major order.
     */
    const size_t                row = grid.size_.x, plane = row * grid.size_.y;
    const std::array<size_t, 3> stride = {1, row, plane};
    const auto                  field  = grid.field_;
    std::vector<uint32_t>       ids(2 * plane, UINT32_MAX);
    for (uint32_t k = 0; k + 1 < grid.size_.z; ++k) {
        for (uint32_t j = 0; j + 1 < grid.size_.y; ++j) {
            for (uint32_t i = 0; i + 1 < grid.size_.x; ++i) {
                const size_t               base    = k * plane + j * row + i;
                const std::array<float, 8> samples = {
                    field[base],
                    field[base + 1],
                    field[base + row],
                    field[base + row + 1],
                    field[base + plane],
                    field[base + plane + 1],
                    field[base + plane + row],
                    field[base + plane + row + 1]};
                const bool inside = samples[0] < 0;
                if (std::all_of(samples.begin() + 1, samples.end(), [inside](float value) {
                        return (value < 0) == inside;
                    })) {
                    continue;
                }
                if (mesh.points_.size() >= 2 * limit) {
                    return Status::LIMIT;
                }
                ids[base % ids.size()] = uint32_t(mesh.points_.size());
                mesh.points_.emplace_back(
                    grid.origin_ + grid.step_ * (glm::dvec3(i, j, k) + Crossing(samples)));
                for (unsigned axis = 0; axis < 3; ++axis) {
                    if (inside == (samples[1u << axis] < 0)) {
                        continue;
                    }

                    /*
                     * Positive-axis edges owned by this cell need both lower neighbors.
                     * Changing the sign reverses the two transverse strides.
                     */
                    if (i == 0 || j == 0 || k == 0) {
                        return Status::UNSAFE;
                    }
                    if (mesh.quads_.size() / 4 >= limit) {
                        return Status::LIMIT;
                    }
                    const auto a = stride[(axis + (inside ? 1 : 2)) % 3],
                               b = stride[(axis + (inside ? 2 : 1)) % 3];
                    mesh.quads_.insert(
                        mesh.quads_.end(),
                        {ids[base % ids.size()],
                         ids[(base - a) % ids.size()],
                         ids[(base - a - b) % ids.size()],
                         ids[(base - b) % ids.size()]});
                }
            }
        }
    }
    return mesh.points_.empty() ? Status::UNSAFE : Status::REBUILT;
}

}

/**
 * @brief Samples all components together so collisions are resolved across the entire graph.
 * @param network Validated section frames.
 * @param options Hard face and sample caps.
 * @param attempt Sample phase index in the range zero through two.
 * @param mesh Scratch buffers for this phase only.
 * @return Candidate kind or the reason construction stopped.
 */
Status Reconstruct(const Network& network, const Options& options, unsigned attempt, Mesh& mesh) {
    /*
     * A box corner extended by one interior radius lies within twice the maximum half width.
     * Refuse grids that would require silently dropping small branches.
     */
    glm::dvec3 low(std::numeric_limits<double>::max()), high(-low);
    double     radius = low.x;
    for (const auto& node : network.graph_.nodes_) {
        const double margin = 2 * std::max(node.radius_.x, node.radius_.y);
        low                 = glm::min(low, node.position_ - margin);
        high                = glm::max(high, node.position_ + margin);
        radius              = std::min({radius, node.radius_.x, node.radius_.y});
    }
    const double     step       = radius / 3;
    const glm::dvec3 dimensions = glm::ceil((high - low) / step) + 6.0;
    if (!(dimensions.x * dimensions.y * dimensions.z <= options.max_samples_)) {
        return Status::LIMIT;
    }

    /*
     * Stagger lattice phases to avoid ties at section planes without perturbing the skeleton.
     */
    constexpr std::array<glm::dvec3, 3> kPhases = {
        glm::dvec3(0.31, 0.43, 0.23), glm::dvec3(0.73, 0.17, 0.61), glm::dvec3(0.51, 0.79, 0.39)};
    const glm::uvec3   size(dimensions);
    std::vector<float> field(size_t(size.x) * size.y * size.z, 1);
    Grid               grid{low - step * (2.0 + kPhases[attempt]), step, size, field};
    for (size_t i = 0; i < network.graph_.edges_.size(); ++i) {
        if (!Rasterize(grid, network, i)) {
            return Status::UNSAFE;
        }
    }
    return Extract(grid, std::min(options.max_faces_, UINT32_MAX / 4 - 1), mesh);
}

}
