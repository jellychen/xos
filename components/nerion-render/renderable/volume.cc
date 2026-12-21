/**
 * @file volume.cc
 * @brief Intersect instanced scalar grids and emit depth-correct samples for the point pipeline.
 */
#include "volume.h"
#include "../adapter/volume-draw.h"
#include "../core/parallel-work.h"
#include "../scene/geometry.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/matrix.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <limits>

namespace XOS::Nerion {

/**
 * @brief Validate before copying, including degenerate one-voxel axes.
 */
Volume::Volume(glm::ivec3 size, std::span<const float> values) : size_(size) {
    if (glm::any(glm::lessThan(size, glm::ivec3(1))) ||
        glm::any(glm::greaterThan(size, glm::ivec3(16384))) ||
        std::uint64_t(size.x) * size.y * size.z != values.size() ||
        !std::ranges::all_of(values, [](float x) { return std::isfinite(x); })) {
        throw std::invalid_argument("Invalid volume extent or scalar samples");
    }
    values_ = std::make_shared<const std::vector<float>>(values.begin(), values.end());
}

/**
 * @brief Build only on first oversampled linear projection.
 */
void Volume::BuildMaxima() const {
    /*
     * A trilinear sample cannot exceed its largest contributor. Include a
     * one-texel halo on both sides so skipping is safe at brick boundaries
     * and remains valid when the application changes its threshold.
     */
    if (values_->size() < 4096) {
        return;
    }
    bricks_ = (size_ + 3) / 4;
    std::vector<float> maxima(std::size_t(bricks_.x) * bricks_.y * bricks_.z);
    Detail::ParallelFor(0, bricks_.z, [&](int z) {
        for (int y = 0; y < bricks_.y; ++y) {
            for (int x = 0; x < bricks_.x; ++x) {
                const auto base = glm::ivec3(x, y, z) * 4;
                const auto lo   = glm::max(base - 1, glm::ivec3(0));
                const auto hi   = glm::min(base + 5, size_);
                float      peak = std::numeric_limits<float>::lowest();
                for (int k = lo.z; k < hi.z; ++k) {
                    for (int j = lo.y; j < hi.y; ++j) {
                        const auto row = (std::size_t(k) * size_.y + j) * size_.x;
                        for (int i = lo.x; i < hi.x; ++i) {
                            peak = std::max(peak, (*values_)[row + i]);
                        }
                    }
                }
                maxima[(std::size_t(z) * bricks_.y + y) * bricks_.x + x] = peak;
            }
        }
    });
    maxima_ = std::move(maxima);
}

/**
 * @brief Invalidate only the derived camera projection when controls change.
 */
void Volume::SetSampling(Mode mode, float threshold, unsigned steps, bool linear, bool refine) {
    if (mode < Mode::GRADIENT || mode > Mode::MAXIMUM || !std::isfinite(threshold) ||
        steps > 4096) {
        throw std::invalid_argument("Invalid volume sampling");
    }
    std::lock_guard lock(mutex_);
    /*
     * Reapplying unchanged controls during animation must not evict the
     * transfer ramp, instance buffers or the last completed projection.
     */
    if (mode_ == mode && threshold_ == threshold && steps_ == steps && linear_ == linear &&
        refine_ == refine) {
        return;
    }
    packet_.reset();
    mode_      = mode;
    threshold_ = threshold;
    steps_     = steps;
    linear_    = linear;
    refine_    = refine;
    raster_    = {};
}

/**
 * @brief Separate the rendered support from the scalar array's dimensions.
 */
void Volume::SetBounds(glm::vec3 minimum, glm::vec3 maximum, glm::vec3 offset) {
    for (int i = 0; i < 3; ++i) {
        if (!(minimum[i] < maximum[i]) || !std::isfinite(maximum[i] - minimum[i]) ||
            !std::isfinite(offset[i])) {
            throw std::invalid_argument("Invalid volume bounds");
        }
    }
    std::lock_guard lock(mutex_);
    if (minimum_ == minimum && maximum_ == maximum && offset_ == offset) {
        return;
    }
    packet_.reset();
    minimum_ = minimum;
    maximum_ = maximum;
    offset_  = offset;
    raster_  = {};
}

/**
 * @brief Store a one-dimensional transfer function independent of the scalar field.
 */
void Volume::SetColorMap(std::span<const Color> colors, float low, float high, bool mipmaps) {
    if (colors.size() > 1048576 || !(high > low) || !std::isfinite(high - low) ||
        !std::ranges::all_of(colors, [](Color color) {
            return std::isfinite(color.r_) && std::isfinite(color.g_) && std::isfinite(color.b_);
        })) {
        throw std::invalid_argument("Invalid transfer range");
    }
    std::vector<std::vector<glm::vec3>> levels;
    if (!colors.empty()) {
        auto& base = levels.emplace_back();
        base.reserve(colors.size());
        for (const auto& color : colors) {
            base.emplace_back(color.r_, color.g_, color.b_);
        }
        while (mipmaps && levels.back().size() > 1) {
            const auto&            source = levels.back();
            std::vector<glm::vec3> next(source.size() / 2);
            for (std::size_t i = 0; i < next.size(); ++i) {
                const float center = (i + 0.5f) * source.size() / next.size() - 0.5f;
                const auto  j      = std::size_t(center);
                next[i]            = glm::mix(source[j], source[j + 1], center - j);
            }
            levels.push_back(std::move(next));
        }
    }
    std::lock_guard lock(mutex_);
    packet_.reset();
    ramps_  = std::move(levels);
    low_    = low;
    high_   = high;
    raster_ = {};
}

/**
 * @brief Reject perspective transforms. Singular placements collapse to an empty volume.
 */
void Volume::SetInstances(std::span<const glm::mat4> instances) {
    for (const auto& matrix : instances) {
        for (int i = 0; i < 4; ++i) {
            if (matrix[i].w != float(i == 3) || glm::any(glm::isnan(matrix[i])) ||
                glm::any(glm::isinf(matrix[i]))) {
                throw std::invalid_argument("Expected a finite affine volume transform");
            }
        }
    }
    std::lock_guard lock(mutex_);
    packet_.reset();
    instances_.assign(instances.begin(), instances.end());
    if (instances_.empty()) {
        instances_.emplace_back(1.0f);
    }
    raster_ = {};
}

/**
 * @brief Sample with clamp-to-edge addressing. The first texel center is half a voxel in.
 */
float Volume::Sample(glm::vec3 uv) const noexcept {
    const auto limit = size_ - 1;
    const auto p     = glm::clamp(uv, 0.0f, 1.0f) * glm::vec3(size_);
    const auto index = [&](glm::ivec3 i) {
        return (std::size_t(i.z) * size_.y + i.y) * size_.x + i.x;
    };
    if (!linear_) {
        return (*values_)[index(glm::min(glm::ivec3(p), limit))];
    }
    const auto point  = glm::max(p - 0.5f, glm::vec3(0));
    const auto lo     = glm::ivec3(point);
    const auto hi     = glm::min(lo + 1, limit);
    const auto weight = point - glm::vec3(lo);
    const auto row    = [&](int y, int z) {
        return glm::mix((*values_)[index({lo.x, y, z})], (*values_)[index({hi.x, y, z})], weight.x);
    };
    const auto slice = [&](int z) { return glm::mix(row(lo.y, z), row(hi.y, z), weight.y); };
    return glm::mix(slice(lo.z), slice(hi.z), weight.z);
}

/**
 * @brief March in normalized coordinates, retaining the actual hit for cross-instance occlusion.
 */
bool Volume::Trace(
    glm::vec3  start,
    glm::vec3  end,
    glm::vec3& hit,
    Color&     color,
    glm::vec3& transfer) const {
    const auto length = glm::length((end - start) * glm::vec3(size_));
    if (!(length > 0) || !std::isfinite(length)) {
        return false;
    }
    const unsigned steps = steps_ ? steps_ : unsigned(std::clamp(length + 0.5f, 1.0f, 4096.0f));
    const auto     step  = (end - start) / float(steps);
    const float    cutoff =
        mode_ == Mode::ISOSURFACE && refine_ ? threshold_ - 0.02f * (high_ - low_) : threshold_;
    const bool skip = steps_ && linear_ && !maxima_.empty() && steps >= 12 && float(steps) > length;
    const auto slope   = step * glm::vec3(size_) * 0.25f;
    const auto inverse = 1.0f / glm::max(glm::abs(slope), glm::vec3(1e-15f));
    unsigned   next    = 0;
    float      density = -std::numeric_limits<float>::infinity();
    bool       found   = false;
    for (unsigned i = 0; i < steps; ++i) {
        const auto p = start + float(i) * step;
        /*
         * Advance by whole sample intervals. Keeping the original lattice
         * is essential for thin features and for sub-voxel refinement.
         */
        if (skip && i >= next) {
            const auto uv    = glm::clamp(p + offset_, 0.f, 1.f) * glm::vec3(size_) * 0.25f;
            const auto cell  = glm::min(glm::ivec3(uv), bricks_ - 1);
            const auto index = (std::size_t(cell.z) * bricks_.y + cell.y) * bricks_.x + cell.x;
            const auto edge  = glm::mix(
                                  uv - glm::vec3(cell),
                                  glm::vec3(cell + 1) - uv,
                                  glm::greaterThan(slope, glm::vec3(0))) *
                              inverse;
            const float distance = std::min({edge.x, edge.y, edge.z});
            next                 = i + unsigned(std::clamp(distance, 1.f, float(steps - i)));
            const float level    = mode_ == Mode::MAXIMUM ? density : cutoff;
            if (maxima_[index] < level - 1e-6f * std::max(1.f, std::abs(level))) {
                i = next - 1;
                continue;
            }
        }
        const float value = Sample(p + offset_);
        if (mode_ == Mode::MAXIMUM) {
            if (value > density) {
                density = value;
                hit     = p;
                found   = true;
            }
            continue;
        }
        if (mode_ == Mode::ISOSURFACE && refine_) {
            /*
             * A narrow peak can lie between coarse samples. Search the
             * neighboring half interval before accepting its first hit.
             */
            if (value <= cutoff) {
                continue;
            }
            for (int j = -2; j < 2; ++j) {
                hit     = p + float(j) * 0.25f * step;
                density = Sample(hit + offset_);
                if (density > threshold_) {
                    transfer.z = 4.f * i + float(j + 2);
                    found      = true;
                    break;
                }
            }
            if (found) {
                break;
            }
            continue;
        }
        if (value <= threshold_) {
            continue;
        }
        found   = true;
        hit     = p;
        density = value;
        if (refine_ && i) {
            /*
             * Bracket the crossing without moving an entry-face hit
             * behind the front of the proxy.
             */
            auto before = p - step;
            for (int j = 0; j < 4; ++j) {
                const auto mid = (before + hit) * 0.5f;
                if (Sample(mid + offset_) > threshold_) {
                    hit = mid;
                } else {
                    before = mid;
                }
            }
        }
        break;
    }
    if (!found) {
        return false;
    }
    glm::vec3 rgb{}, normal{};
    if (mode_ == Mode::POSITION) {
        rgb = hit * 2.0f - 1.0f;
    } else {
        const auto coord = hit + offset_;
        for (int i = 0; i < 3 && mode_ != Mode::MAXIMUM; ++i) {
            const bool gradient = mode_ == Mode::GRADIENT;
            if (gradient && (coord[i] < 0.0001f || coord[i] > 0.9999f)) {
                normal    = {};
                normal[i] = coord[i] < 0.5f ? 1.0f : -1.0f;
                break;
            }
            glm::vec3 delta{};
            delta[i]     = gradient ? 0.01f : 1.5f / size_[i];
            const auto a = Sample(coord - delta), b = Sample(coord + delta);
            normal[i] = a - b;
            density   = std::max({density, a, b});
        }
        normal /= std::max(glm::length(normal), 1e-12f);
        if (mode_ == Mode::GRADIENT) {
            rgb = 0.5f * normal + hit * 1.5f - 0.5f;
        } else {
            const float t = std::clamp((density - low_) / (high_ - low_), 0.0f, 1.0f);
            transfer.x    = t;
            transfer.y    = 1.f;
            if (mode_ == Mode::ISOSURFACE) {
                transfer.y = std::abs(
                    glm::dot(normal, glm::normalize((end - start) * (maximum_ - minimum_))));
            }
            return true;
        }
    }
    rgb   = glm::clamp(rgb, 0.0f, 1.0f);
    color = {rgb.r, rgb.g, rgb.b, 1};
    return true;
}

/**
 * @brief Convert the normalized scalar to a texel-center coordinate before filtering.
 */
Color Volume::Transfer(float t, float light, float footprint) const {
    glm::vec3 rgb(t);
    if (!ramps_.empty()) {
        const float extent = float(ramps_.front().size());
        const float u      = (t * (extent - 1) + 0.5f) / extent;
        const float lod =
            std::min(float(ramps_.size() - 1), std::log2(std::max(1.f, footprint * (extent - 1))));
        const auto lookup = [&](std::size_t level) {
            const auto& colors = ramps_[level];
            const float x      = std::clamp(u * colors.size() - .5f, 0.f, float(colors.size() - 1));
            const auto  i      = std::size_t(x);
            return glm::mix(colors[i], colors[std::min(i + 1, colors.size() - 1)], x - float(i));
        };
        const auto base = std::size_t(lod);
        rgb             = lookup(base);
        if (lod > base) {
            rgb = glm::mix(rgb, lookup(base + 1), lod - base);
        }
    }
    return {light * rgb.r, light * rgb.g, light * rgb.b, 1};
}

/**
 * @brief Bin projected boxes before scheduling independent pixel tiles.
 * @details Work scales with covered area. Empty tiles allocate no hit buffer,
 * and a second View cannot invalidate geometry still in use by the first.
 */
std::shared_ptr<const Geometry> Volume::Project(const glm::mat4& clip, PixelSize raster) const {
    std::lock_guard lock(mutex_);
    for (int column = 0; column < 4; ++column) {
        if (glm::any(glm::isnan(clip[column])) || glm::any(glm::isinf(clip[column]))) {
            throw std::invalid_argument("Invalid volume projection");
        }
    }
    if (raster.width_ <= 0 || raster.height_ <= 0) {
        return {};
    }
    if (raster == raster_ && clip == clip_) {
        return cached_;
    }
    if (raster.width_ > 16384 || raster.height_ > 16384 ||
        std::int64_t(raster.width_) * raster.height_ > 16777216) {
        throw std::length_error("Volume projection exceeds the supported raster extent");
    }
    if (steps_ >= 12 && linear_ && maxima_.empty()) {
        BuildMaxima();
    }
    constexpr int                         tile    = 16;
    const int                             columns = (raster.width_ + tile - 1) / tile;
    const int                             rows    = (raster.height_ + tile - 1) / tile;
    const glm::vec2                       extent{raster.width_, raster.height_};
    std::vector<std::vector<std::size_t>> bins(columns * rows);
    std::vector<glm::ivec4>               bounds;
    std::vector<glm::mat4>                forward, inverse;
    std::vector<float>                    nearest;
    std::vector<glm::mat3>                directions;
    const auto                            local = glm::inverse(glm::dmat4(clip));
    const auto                            span  = maximum_ - minimum_;
    glm::mat4                             domain{1};
    domain[3] = glm::vec4(minimum_, 1);
    for (int i = 0; i < 3; ++i) {
        domain[i][i] = span[i];
    }
    /*
     * Reserve once for visible placements. A single volume normally uses
     * only one slot and large fields often occupy a fraction of the view.
     */
    const auto capacity = std::min<std::size_t>(instances_.size(), 8192);
    forward.reserve(capacity);
    inverse.reserve(capacity);
    directions.reserve(capacity);
    nearest.reserve(capacity);
    bounds.reserve(capacity);
    std::size_t references = 0;
    for (const auto& placement : instances_) {
        const auto matrix = clip * placement * domain;
        /*
         * Test the six homogeneous half spaces before dividing by W.
         * A placement straddling the camera can still be entirely offscreen.
         */
        const auto center = matrix * glm::vec4(.5f, .5f, .5f, 1);
        const auto radius = .5f * (glm::abs(matrix[0]) + glm::abs(matrix[1]) + glm::abs(matrix[2]));
        const float farW  = center.w + radius.w;
        if (!(farW > 0) || std::abs(center.x) > farW + radius.x ||
            std::abs(center.y) > farW + radius.y || center.z + radius.z < 0 ||
            center.z - radius.z > farW) {
            continue;
        }
        const float determinant = glm::determinant(matrix);
        if (!std::isfinite(determinant) || determinant == 0) {
            continue;
        }
        float     nearDepth = 1.f;
        glm::vec2 lo{1}, hi{-1};
        bool      behind = false, ahead = false;
        for (unsigned c = 0; c < 8; ++c) {
            const auto p = matrix * glm::vec4(c & 1, (c >> 1) & 1, c >> 2, 1);
            if (p.w <= 0) {
                behind = true;
                continue;
            }
            nearDepth         = std::min(nearDepth, p.z / p.w);
            ahead             = true;
            const auto screen = glm::vec2(p.x, -p.y) / p.w;
            lo                = glm::min(lo, screen);
            hi                = glm::max(hi, screen);
        }
        if (!ahead) {
            continue;
        }
        /*
         * Crossing the eye plane invalidates projected corner bounds.
         * Keep all tiles for that box and let the slab test clip each ray.
         */
        if (behind) {
            lo = glm::vec2(-1);
            hi = glm::vec2(1);
        }
        /*
         * Clip before converting to integer tile indices. A box may straddle
         * any side of the viewport even when all corners are in front.
         */
        lo = glm::max(lo, glm::vec2(-1));
        hi = glm::min(hi, glm::vec2(1));
        if (glm::any(glm::greaterThanEqual(lo, hi))) {
            continue;
        }
        const auto a = glm::ivec2(glm::floor((lo + 1.0f) * 0.5f * extent));
        const auto b = glm::ivec2(glm::ceil((hi + 1.0f) * 0.5f * extent));
        if (a.x >= b.x || a.y >= b.y) {
            continue;
        }
        references +=
            std::size_t((b.x - 1) / tile - a.x / tile + 1) * ((b.y - 1) / tile - a.y / tile + 1);
        if (references > 16777216) {
            throw std::length_error("Excessive volume overlap");
        }
        for (int y = a.y / tile; y <= (b.y - 1) / tile; ++y) {
            for (int x = a.x / tile; x <= (b.x - 1) / tile; ++x) {
                bins[y * columns + x].push_back(bounds.size());
            }
        }
        nearest.push_back(behind ? 0.f : nearDepth - 1e-5f);
        bounds.emplace_back(a, b);
        forward.push_back(matrix);
        /*
         * Form the homogeneous derivative before rounding to float. Otherwise
         * the camera translation dominates the Z column for distant instances
         * and small holes disappear when a ray crosses the wrong voxel.
         */
        const auto inv = glm::inverse(glm::dmat4(placement) * glm::dmat4(domain)) * local;
        inverse.emplace_back(inv);
        const auto derivative = [&](int column) {
            return glm::vec3(inv[2] * inv[column].w - inv[column] * inv[2].w);
        };
        directions.emplace_back(derivative(0), derivative(1), derivative(3));
    }

    if (bounds.empty()) {
        cached_.reset();
        raster_ = raster;
        clip_   = clip;
        return {};
    }

    std::vector<std::vector<PointVertex>> output(bins.size());
    Detail::ParallelFor(std::size_t{0}, bins.size(), [&](std::size_t bucket) {
        if (bins[bucket].empty()) {
            return;
        }
        const int left = int(bucket % columns) * tile, top = int(bucket / columns) * tile;
        std::array<float, tile * tile>     depth;
        std::array<Color, tile * tile>     tint;
        std::array<glm::vec3, tile * tile> transfers;
        const bool mapped = mode_ == Mode::ISOSURFACE || mode_ == Mode::MAXIMUM;
        output[bucket].reserve(tile * tile);
        depth.fill(2);
        /*
         * Nearest first. An opaque hit excludes later boxes only when their
         * conservative front depth is already farther than that pixel.
         */
        auto& candidates = bins[bucket];
        std::sort(candidates.begin(), candidates.end(), [&](auto a, auto b) {
            return nearest[a] < nearest[b] || (nearest[a] == nearest[b] && a < b);
        });
        for (const auto index : bins[bucket]) {
            const auto  box = bounds[index];
            const auto& inv = inverse[index];
            for (int y = std::max(top, box.y); y < std::min(top + tile, box.w); ++y) {
                for (int x = std::max(left, box.x); x < std::min(left + tile, box.z); ++x) {
                    const auto id = (y - top) * tile + x - left;
                    if (depth[id] < nearest[index]) {
                        continue;
                    }
                    const auto xy =
                        ((glm::vec2(x, y) + 0.5f) / extent * 2.0f - 1.0f) * glm::vec2(1, -1);
                    /*
                     * Subtracting two near-plane positions loses direction
                     * precision at distant placements. The inverse Z column
                     * gives the homogeneous derivative directly.
                     */
                    const auto h      = inv * glm::vec4(xy, 0, 1);
                    const auto origin = glm::vec3(h) / h.w;
                    const auto ray    = directions[index] * glm::vec3(xy, 1);
                    if (glm::any(glm::isnan(ray)) || glm::any(glm::isinf(ray)) ||
                        glm::any(glm::isnan(origin)) || glm::any(glm::isinf(origin))) {
                        continue;
                    }
                    float entry = 0, exit = std::numeric_limits<float>::infinity();
                    for (int axis = 0; axis < 3; ++axis) {
                        if (ray[axis] == 0) {
                            if (origin[axis] < 0 || origin[axis] > 1) {
                                exit = -1;
                            }
                            continue;
                        }
                        const auto a = -origin[axis] / ray[axis];
                        const auto b = (1 - origin[axis]) / ray[axis];
                        entry        = std::max(entry, std::min(a, b));
                        exit         = std::min(exit, std::max(a, b));
                    }
                    if (!(exit > entry) || !std::isfinite(exit)) {
                        continue;
                    }
                    const auto start = origin + ray * entry;
                    const auto first = forward[index] * glm::vec4(start, 1);
                    if (!(first.w > 0) || first.z >= depth[id] * first.w) {
                        continue;
                    }
                    glm::vec3 hit{};
                    Color     color;
                    glm::vec3 transfer{};
                    if (!Trace(start, origin + ray * exit, hit, color, transfer)) {
                        continue;
                    }
                    const auto  p = forward[index] * glm::vec4(hit, 1);
                    const float z = p.z / p.w;
                    if (z >= 0 && z <= 1 && z < depth[id]) {
                        depth[id] = z;
                        if (mapped) {
                            transfers[id] = transfer;
                        } else {
                            tint[id] = color;
                        }
                    }
                }
            }
        }
        /*
         * Reconstruct at the exact pixel center to avoid losing coverage
         * when the nearest hit changes from one placement to another.
         */
        for (int i = 0; i < tile * tile; ++i) {
            if (depth[i] > 1) {
                continue;
            }
            if (mapped) {
                /*
                 * Estimate the footprint on the current sampling plane.
                 * A neighboring ray that misses this layer contributes zero
                 * density rather than the density of another surface.
                 * Paired lanes stay within this even-sized screen tile.
                 */
                const auto delta = [&](int lane) {
                    const float other = depth[lane] <= 1 && transfers[lane].z == transfers[i].z
                                            ? transfers[lane].x
                                            : 0.f;
                    return std::abs(transfers[i].x - other);
                };
                const float range = std::max(delta(i ^ 1), delta(i ^ tile));
                tint[i]           = Transfer(transfers[i].x, transfers[i].y, range);
            }
            const auto xy =
                (glm::dvec2(left + i % tile, top + i / tile) + 0.5) / glm::dvec2(extent) * 2.0 -
                1.0;
            const auto      p = local * glm::dvec4(xy.x, -xy.y, depth[i], 1);
            const glm::vec3 v{glm::dvec3(p) / p.w};
            output[bucket].push_back({
                {v.x, v.y, v.z},
                tint[i]
            });
        }
    });
    std::size_t count = 0;
    for (const auto& list : output) {
        count += list.size();
    }
    std::vector<PointVertex> vertices;
    vertices.reserve(count);
    for (const auto& list : output) {
        vertices.insert(vertices.end(), list.begin(), list.end());
    }
    cached_ = count ? std::make_shared<Geometry>(std::move(vertices)) : nullptr;
    clip_   = clip;
    raster_ = raster;
    return cached_;
}

/**
 * @brief Cache the immutable transforms outside the frame loop. The portable
 * projector remains available for grids beyond guaranteed device limits.
 */
std::shared_ptr<const Detail::VolumeDraw> Detail::VolumeDraw::Prepare(
    const Volume& volume,
    int           maxExtent) {
    /*
     * A shared node may already have a packet for a more capable device.
     * Always check the requesting context before consulting that cache.
     */
    if (glm::any(glm::greaterThan(volume.size_, glm::ivec3(maxExtent)))) {
        return {};
    }
    std::lock_guard lock(volume.mutex_);
    if (volume.packet_) {
        return volume.packet_;
    }
    if (volume.values_->size() > 64u * 1024 * 1024 || volume.instances_.size() > 1048576 ||
        (!volume.ramps_.empty() && volume.ramps_[0].size() > 4096)) {
        return {};
    }
    auto draw       = std::make_shared<VolumeDraw>();
    draw->samples_  = volume.values_;
    draw->size_     = volume.size_;
    draw->span_     = volume.maximum_ - volume.minimum_;
    draw->offset_   = volume.offset_;
    draw->range_    = {volume.threshold_, volume.low_, volume.high_};
    draw->settings_ = {unsigned(volume.mode_), volume.steps_, volume.linear_, volume.refine_};

    /*
     * Invert the normalized box in double precision once. Transforming a
     * camera ray then costs two matrix products even for a moving camera.
     */
    Matrix domain{1};
    domain[3] = glm::vec4(volume.minimum_, 1);
    for (int axis = 0; axis < 3; ++axis) {
        domain[axis][axis] = draw->span_[axis];
    }
    draw->transforms_.reserve(2 * volume.instances_.size());
    for (const auto& placement : volume.instances_) {
        const auto matrix = glm::dmat4(placement) * glm::dmat4(domain);
        if (glm::determinant(matrix) == 0) {
            continue;
        }
        draw->transforms_.emplace_back(matrix);
        draw->transforms_.emplace_back(glm::inverse(matrix));
    }
    for (const auto& level : volume.ramps_) {
        auto& colors = draw->colors_.emplace_back();
        colors.reserve(level.size());
        for (const auto& rgb : level) {
            colors.emplace_back(rgb, 1.f);
        }
    }
    volume.packet_ = draw;
    return draw;
}

/**
 * @brief Preserve the point material's ordering and depth policy on procedural draws.
 */
const std::shared_ptr<const Geometry>& Detail::VolumeDraw::Proxy() {
    static const std::shared_ptr<const Geometry> proxy =
        std::make_shared<Geometry>(std::vector<PointVertex>(1));
    return proxy;
}

/**
 * @brief Preserve exact data when compacting normalized grids on the upload path.
 * @return One byte per sample or an empty vector to keep the original float storage.
 */
std::vector<std::uint8_t> Detail::VolumeDraw::PackSamples() const {
    const auto exact = [](float value) {
        return value >= 0 && value <= 1 && std::round(value * 255.f) / 255.f == value;
    };
    if (!std::all_of(samples_->begin(), samples_->end(), exact)) {
        return {};
    }
    std::vector<std::uint8_t> bytes(samples_->size());
    std::transform(samples_->begin(), samples_->end(), bytes.begin(), [](float value) {
        return std::uint8_t(value * 255.f + .5f);
    });
    return bytes;
}

}  // namespace XOS::Nerion
