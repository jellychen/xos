/**
 * @file deform.cc
 * @brief Evaluates fixed-topology brushes and rejects invalid incident polygons.
 */

#include "operations.h"

#include "kernel.h"
#include "sculpter/stroke/batch.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

namespace XOS::TS::Sculpter::Detail {

namespace {

/**
 * @brief Reads the rest position of an original vertex or an interpolated density vertex.
 * @param mesh Current sculpt mesh.
 * @param origin Reference captured when the session opened.
 * @param vertex Active handle.
 * @return Local displacement from the reference geometry.
 */
glm::dvec3
Displacement(const SculptMesh& mesh, const SculptMesh::Positions& origin, Surface::Vertex vertex) {
    const auto& base  = mesh.base_;
    const auto& point = base ? (*base)[vertex.Index()] : origin[vertex.Index()];
    return Position(mesh, vertex) - glm::dvec3(point[0], point[1], point[2]);
}

/**
 * @brief Transports displacement upstream from a neighbor, or erases it toward the rest shape.
 * @param mesh Immutable source geometry.
 * @param origin Session rest positions.
 * @param footprint Sample direction and strength.
 * @param hit Affected vertex.
 * @return Displacement correction in the model frame.
 */
glm::dvec3 Transfer(
    const SculptMesh&            mesh,
    const SculptMesh::Positions& origin,
    const Footprint&             footprint,
    const Hit&                   hit) {
    const auto current = Displacement(mesh, origin, hit.vertex_);
    const auto scale =
        footprint.brush_.strength_ * footprint.sample_.pressure_ * hit.peak_ * hit.freedom_;
    if (footprint.brush_.tool_ == Tool::ERASE_DISPLACEMENT) {
        return -current * scale;
    }
    const auto drag = footprint.Reflect(hit, footprint.sample_.drag_);
    glm::dvec3 difference(0.0);
    double     total = 0.0;
    for (auto neighbor : mesh.Vertices(hit.vertex_)) {
        const auto   edge   = hit.point_ - Position(mesh, neighbor);
        const double weight = glm::dot(edge, drag) / glm::length(edge);
        if (weight > 0.0) {
            difference += (Displacement(mesh, origin, neighbor) - current) * weight;
            total += weight;
        }
    }
    return total > 0.0 ? difference * (scale / total) : glm::dvec3(0.0);
}

/**
 * @brief Map signed intensity and tablet pressure before spatial attenuation.
 * @param tool Active preset.
 * @param strength Signed user intensity.
 * @param pressure Normalized pressure, one for disabled pressure.
 * @return Signed contribution of this stamp.
 */
double Strength(Tool tool, double strength, double pressure) noexcept {
    const double squared   = strength * std::abs(strength);
    const double quadratic = squared * pressure;
    switch (tool) {
    case Tool::CLAY:              return 0.25 * squared * pressure * pressure * pressure * pressure;
    case Tool::CLAY_STRIPS:       return 0.3 * quadratic * std::sqrt(pressure);
    case Tool::CLAY_THUMB:        return 1.3 * quadratic * pressure;
    case Tool::PINCH:             return strength < 0 ? 0.25 * quadratic : quadratic;
    case Tool::SMOOTH:            return strength < 0 ? quadratic : std::min(1.0, 4.0 * quadratic);
    case Tool::PLATEAU:
    case Tool::FLATTEN:           return strength < 0 ? 0.5 * quadratic : quadratic;
    case Tool::RELAX_SLIDE:
    case Tool::RELAX_PINCH:       return 2.0 * quadratic;
    case Tool::NUDGE:
    case Tool::THUMB:
    case Tool::TWIST:
    case Tool::FILL:
    case Tool::TRIM:
    case Tool::SCRAPE:
    case Tool::SCRAPE_MULTIPLANE:
    case Tool::DRAW:
    case Tool::DRAW_SHARP:
    case Tool::INFLATE:
    case Tool::BLOB:
    case Tool::CREASE:
    case Tool::CREASE_SHARP:
    case Tool::LAYER:             return quadratic;
    default:                      return strength * pressure;
    }
}

/**
 * @brief Project a directional slide onto forward incident edges on the live surface.
 * @param mesh Immutable pre-dab mesh.
 * @param hit Current vertex and original footprint weights.
 * @param patch Brush centers, symmetry and tablet settings.
 * @return Displacement in model space.
 */
glm::dvec3 Slide(const SculptMesh& mesh, const Hit& hit, const Footprint& patch) {
    const auto& brush = patch.brush_;
    glm::dvec3  delta(0.);
    for (size_t j = 0; j < patch.count_; ++j) {
        if (!hit.weights_[j]) {
            continue;
        }
        const auto axis = BrushUnit(
            brush.tool_ == Tool::RELAX_SLIDE ? patch.signs_[j] * patch.sample_.drag_
                                             : patch.centers_[j] - hit.point_);
        for (auto neighbor : mesh.Vertices(hit.vertex_)) {
            const auto   edge = Position(mesh, neighbor) - hit.point_;
            const double span = glm::dot(edge, axis);
            if (span > 0.) {
                delta += BrushUnit(edge) * (span * hit.weights_[j]);
            }
        }
    }
    const double gain = Strength(brush.tool_, brush.strength_, patch.sample_.pressure_);
    return delta * (gain * hit.freedom_ * hit.peak_ / hit.sum_);
}

/**
 * @brief Sums reflected directions while limiting overlap to the strongest footprint.
 * @param hit Input measurements and output displacement of a single vertex.
 * @param start Geometry at the beginning of the stroke.
 * @param footprint Common fitted plane and brush settings.
 */
void Evaluate(Hit& hit, const SculptMesh& start, const Footprint& footprint) {
    const auto&  brush   = footprint.brush_;
    const auto&  sample  = footprint.sample_;
    const double buildup = brush.tool_ == Tool::CLAY_THUMB ? footprint.stabilized_ : 1.;
    const double amount =
        hit.freedom_ * buildup * Strength(brush.tool_, brush.strength_, sample.pressure_);
    const auto accumulated = brush.tool_ == Tool::LAYER && start.IsValid(hit.vertex_)
                                 ? hit.point_ - Position(start, hit.vertex_)
                                 : glm::dvec3(0.0);
    for (size_t j = 0; j < footprint.count_; ++j) {
        const double weight = hit.weights_[j];
        if (weight == 0.0) {
            continue;
        }
        const auto  sign   = footprint.signs_[j];
        const auto  offset = sign * (hit.point_ - footprint.centers_[j]);
        const Input input{
            offset,
            footprint.normal_,
            sign * hit.normal_,
            sign * hit.relaxation_,
            sample.drag_,
            glm::dot(offset, footprint.normal_) - footprint.plane_,
            brush.radius_,
            weight,
            amount * weight,
            brush.tool_,
            brush.tool_ == Tool::CLAY_THUMB ? footprint.tilt_ : sample.angle_,
            glm::dot(accumulated, hit.normal_),
            weight * sample.pressure_ * hit.freedom_,
            footprint.slopes_};
        hit.delta_ += sign * Relief(input) * (hit.peak_ / hit.sum_);
    }
}

/**
 * @brief Tests the entire face perimeter for collapsed sides and reversed area.
 * @param before Surface before the current dab.
 * @param after Candidate with changed positions only.
 * @param face Incident polygon that must remain oriented and nondegenerate.
 * @param longestSquared Conservative size bound for subsequent picks and refinement.
 * @return False for a zero-length edge, flipped face or newly inverted polygon corner.
 */
bool ValidPolygon(
    const SculptMesh& before,
    const SculptMesh& after,
    Surface::Face     face,
    double&           longestSquared) {
    const auto side      = before.First(face);
    const auto first     = before.rings_->ToVertex(side);
    const auto oldOrigin = Position(before, first), newOrigin = Position(after, first);
    longestSquared = std::max(longestSquared, FaceExtentSquared(after, face));
    glm::dvec3 oldArea(0.0), newArea(0.0), oldLast(0.0), newLast(0.0);
    size_t     degree = 0;
    for (auto vertex : before.Vertices(face)) {
        const auto a = Position(before, vertex) - oldOrigin;
        const auto b = Position(after, vertex) - newOrigin;
        if (degree && newLast == b) {
            return false;
        }
        oldArea += glm::cross(oldLast, a);
        newArea += glm::cross(newLast, b);
        oldLast = a;
        newLast = b;
        ++degree;
    }
    if (newLast == glm::dvec3(0.0) || !IsFinite(newArea) || !(glm::dot(oldArea, newArea) > 0.0) ||
        !(glm::dot(newArea, newArea) > 0.0)) {
        return false;
    }

    /*
     * A bow-tie quad may retain a nonzero area vector. Preserve the oriented turns
     * of convex and concave corners independently, allowing existing straight corners.
     */
    for (auto side : before.Corners(face)) {
        const auto a    = before.rings_->ToVertex(before.rings_->Prev(side)),
                   b    = before.rings_->ToVertex(side);
        const auto c    = before.rings_->ToVertex(before.rings_->Next(side));
        const auto turn = [&](const SculptMesh& mesh, const glm::dvec3& area) {
            const auto center = Position(mesh, b);
            return glm::dot(
                glm::cross(center - Position(mesh, a), Position(mesh, c) - center), area);
        };
        const auto original = turn(before, oldArea);
        const auto current  = turn(after, newArea);
        if ((original > 0.0 && current <= 0.0) || (original < 0.0 && current >= 0.0)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Validate changed polygons once after all packed positions have been written.
 * @param source Prior geometry with the same vertex and face identities.
 * @param target Isolated candidate containing the final coordinates.
 * @param footprint Stamp membership, cached rings and maximum squared edge length.
 * @return True if all incident polygons remain valid and consistently oriented.
 */
bool ValidatePatch(const SculptMesh& source, const SculptMesh& target, Footprint& footprint) {
    const auto& changed = footprint.changed_;
    const auto& words   = footprint.changed_bits_;
    /*
     * The lowest changed id of each polygon owns its validation. All workers
     * see final packed positions and read the same immutable membership bits.
     * No atomic face claims, duplicate checks or shared maxima are needed.
     */
    constexpr size_t    grain  = 1024;
    const auto&         blocks = footprint.blocks_;
    std::vector<double> maxima(
        blocks.ready_ ? blocks.active_.size() : (changed.size() + grain - 1) / grain);
    // Retain each face's canonical origin, including when the owning vertex changes.
    const auto triangle = [&](Surface::Vertex v,
                              Surface::Vertex b,
                              Surface::Vertex c,
                              unsigned        start,
                              double&         longest) {
        const auto a0    = start == 1 ? b : start == 2 ? c : v;
        const auto a1    = start == 1 ? c : start == 2 ? v : b;
        const auto a2    = start == 1 ? v : start == 2 ? b : c;
        const auto old   = Position(source, a0);
        const auto now   = Position(target, a0);
        const auto prior = glm::cross(Position(source, a1) - old, Position(source, a2) - old);
        const auto u = Position(target, a1) - now, w = Position(target, a2) - now;
        const auto normal = glm::cross(u, w);
        longest = std::max({longest, glm::dot(u, u), glm::dot(w, w), glm::dot(u - w, u - w)});
        return IsFinite(normal) && glm::dot(prior, normal) > 0. && glm::dot(normal, normal) > 0.;
    };
    const auto validate = [&](Surface::Vertex v, double& longest, const DrawFan* cached) {
        const auto precedes = [&](Surface::Vertex other) {
            const auto id = other.Index();
            return id < v.Index() && (words[id / 64] & (std::uint64_t{1} << (id % 64)));
        };
        if (cached) {
            const auto& fan = *cached;
            // The other corner is the next outgoing neighbor, including the wrap.
            auto c     = fan.neighbors_[0];
            bool owned = !precedes(c);
            for (unsigned j = 0; j < fan.count_; ++j) {
                const auto b     = c;
                const bool first = owned;
                c                = fan.neighbors_[j + 1 == fan.count_ ? 0 : j + 1];
                owned            = !precedes(c);
                if (first && owned && !triangle(v, b, c, (fan.starts_ >> (2 * j)) & 3, longest)) {
                    return false;
                }
            }
            return true;
        }
        for (auto edge : source.rings_->Fan(v)) {
            const auto face = edge.first;
            if (!face.IsValid()) {
                continue;
            }
            const auto b = source.rings_->ToVertex(edge);
            if (precedes(b)) {
                continue;
            }
            const auto next = source.rings_->Next(edge);
            const auto c    = source.rings_->ToVertex(next);
            if (precedes(c)) {
                continue;
            }
            const auto last  = source.rings_->Prev(edge);
            const auto third = source.rings_->Next(next);
            if (third != last) {
                auto side = third;
                while (side != last && !precedes(source.rings_->ToVertex(side))) {
                    side = source.rings_->Next(side);
                }
                if (side == last && !ValidPolygon(source, target, face, longest)) {
                    return false;
                }
                continue;
            }
            const auto head = source.First(face);
            if (!triangle(v, b, c, head == edge ? 1u : head == next ? 2u : 0u, longest)) {
                return false;
            }
        }
        return true;
    };
    SculptFor(maxima.size(), 1, [&](size_t range) {
        const size_t end     = std::min(changed.size(), (range + 1) * grain);
        double       longest = 0;
        if (blocks.ready_) {
            const auto& block = *blocks.active_[range];
            for (size_t i = block.first_; i < block.end_; ++i) {
                const auto local = i % DrawBlock::kSize;
                if (block.weights_[local] <= 0.) {
                    continue;
                }
                const auto& fan = block.fans_[local];
                if (!validate((*blocks.order_)[i], longest, fan.count_ ? &fan : nullptr)) {
                    maxima[range] = -1;
                    return;
                }
            }
            maxima[range] = longest;
            return;
        }
        for (size_t i = range * grain; i < end; ++i) {
            if (!validate(changed[i], longest, footprint.CachedFan(changed[i]))) {
                maxima[range] = -1;
                return;
            }
        }
        maxima[range] = longest;
    });
    double largest = footprint.longest_squared_;
    for (double longest : maxima) {
        if (longest < 0) {
            return false;
        }
        largest = std::max(largest, longest);
    }
    footprint.longest_squared_ = largest;
    return true;
}

/**
 * @brief Pin seam vertices and reject crossing from either side of a mirror.
 * @param brush Active symmetry planes.
 * @param prior Source position in model units.
 * @param point Candidate position to pin in place on the seam.
 * @return False when the whole candidate dab must be discarded.
 */
bool RespectMirrors(const Brush& brush, const glm::dvec3& prior, glm::dvec3& point) noexcept {
    for (int axis = 0; axis < 3; ++axis) {
        if (!brush.mirror_[axis]) {
            continue;
        }
        const double plane = brush.origin_[axis];
        if (prior[axis] == plane) {
            point[axis] = plane;
        } else if (
            (prior[axis] < plane && point[axis] >= plane) ||
            (prior[axis] > plane && point[axis] <= plane)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Evaluate the same Draw expression as the general relief kernel.
 * @param patch Shared plane and reflected centers.
 * @param live Original position in the current preview.
 * @param copies Nonempty mask of contributing brush tips.
 * @param weight Radial weight for one tip or peak-to-sum ratio for overlaps.
 * @param gain Signed pressure-adjusted brush strength.
 * @return Displacement in the mesh frame, accumulated in reflection order.
 */
glm::dvec3 ReflectedDraw(
    const Footprint&  patch,
    const glm::dvec3& live,
    unsigned          copies,
    double            weight,
    double            gain) {
    /*
     * Only overlapping tips need a second radial evaluation. This keeps the
     * common one-tip layout small without changing floating-point operation order.
     */
    const auto offset = [&](double w) {
        return patch.normal_ * (patch.brush_.radius_ * (gain * w));
    };
    if (std::has_single_bit(copies)) {
        return patch.signs_[std::countr_zero(copies)] * offset(weight);
    }
    glm::dvec3 delta(0.);
    for (unsigned bits = copies; bits; bits &= bits - 1) {
        const auto j = std::countr_zero(bits);
        delta += patch.signs_[j] * offset(patch.Weight(live, j)) * weight;
    }
    return delta;
}

/**
 * @brief Write each vertex once after detaching shared position pages.
 * @param target Private candidate. Discard on failure.
 * @param footprint Weights, mirror membership and changed-vertex output.
 * @param gain Signed pressure-adjusted strength.
 * @return True if at least one stored position changed and all writes were valid.
 */
bool WriteBlocks(SculptMesh& target, Footprint& footprint, double gain) {
    const auto&                  brush    = footprint.brush_;
    const auto                   offset   = footprint.normal_ * (brush.radius_ * gain);
    auto&                        blocks   = footprint.blocks_;
    const auto&                  order    = *blocks.order_;
    constexpr size_t             width    = DrawBlock::kSize;
    constexpr size_t             pageSize = SculptMesh::kPageSize;
    std::vector<Surface::Point*> pages((target.VerticesSize() + pageSize - 1) / pageSize);
    target.positions_.PrepareWritePages(
        blocks.pages_, pages, [](size_t n, const auto& body) { SculptFor(n, 2, body); });
    target.positions_.BuildAccessAccelerator();
    SculptFor(blocks.active_.size(), 1, [&](size_t index) {
        auto& block       = *blocks.active_[index];
        block.edit_count_ = 0;
        for (auto i = block.first_; i < block.end_; ++i) {
            auto& w = block.weights_[i % width];
            if (!(w > 0.)) {
                continue;
            }
            const auto       v     = order[i];
            const auto       id    = v.Index();
            auto&            prior = pages[id / pageSize][id % pageSize];
            const glm::dvec3 live(prior[0], prior[1], prior[2]);
            glm::dvec3       point;
            if (brush.tool_ == Tool::SMOOTH) {
                point = live + block.directions_[i % width] * (gain * w);
            } else if (footprint.count_ == 1) {
                point = live + offset * w;
            } else {
                point = live + ReflectedDraw(footprint, live, block.copies_[i % width], w, gain);
                if (!RespectMirrors(brush, live, point)) {
                    block.valid_ = false;
                    return;
                }
            }
            constexpr double limit = std::numeric_limits<Surface::Scalar>::max();
            if (!(std::abs(point.x) <= limit && std::abs(point.y) <= limit &&
                  std::abs(point.z) <= limit)) {
                block.valid_ = false;
                return;
            }
            const Surface::Point packed(point.x, point.y, point.z);
            if (packed[0] == prior[0] && packed[1] == prior[1] && packed[2] == prior[2]) {
                w = 0.;
                continue;
            }
            prior                             = packed;
            block.edits_[block.edit_count_++] = v;
        }
    });
    auto& changed = footprint.changed_;
    changed.reserve(blocks.capacity_);
    for (const auto& b : blocks.active_) {
        if (!b->valid_) {
            return false;
        }
        changed.insert(changed.end(), b->edits_.begin(), b->edits_.begin() + b->edit_count_);
        for (size_t j = 0; j < b->edit_count_; ++j) {
            const auto id = b->edits_[j].Index();
            footprint.changed_bits_[id / 64] |= std::uint64_t{1} << (id % 64);
        }
    }
    return !changed.empty();
}

/**
 * @brief Writes validated finite coordinates to the isolated COW candidate.
 * @param target Private output version.
 * @param source Prior geometry.
 * @param footprint Affected vertices and final displacements.
 * @param fraction Common displacement multiplier for every active reflection.
 * @return True for a complete, changed candidate awaiting orientation checks.
 */
bool WritePatch(
    SculptMesh&       target,
    const SculptMesh& source,
    Footprint&        footprint,
    double            fraction) {
    auto& changed = footprint.changed_;
    auto& words   = footprint.changed_bits_;
    // Reset only words touched by the previous sample for sparse brushes.
    if (changed.size() >= words.size() / 2) {
        std::fill(words.begin(), words.end(), 0);
    } else {
        for (auto v : changed) {
            words[v.Index() / 64] = 0;
        }
    }
    changed.clear();
    const size_t count = (source.VerticesSize() + 63) / 64;
    if (words.size() < count) {
        words.resize(count);
    }
    if (footprint.blocks_.ready_) {
        const auto&  brush = footprint.brush_;
        const double gain  = Strength(brush.tool_, brush.strength_, footprint.sample_.pressure_);
        return WriteBlocks(target, footprint, gain * fraction);
    }
    // A dense patch can write hundreds of points in one COW page. Acquire
    // the mutable page once and keep it local to this isolated candidate.
    // No snapshots or mesh resizes may intervene until validation.
    constexpr size_t pageSize  = SculptMesh::kPageSize;
    const size_t     pageCount = (source.VerticesSize() + pageSize - 1) / pageSize;
    const bool cachePages = footprint.draw_.size() >= 4096 && pageCount <= footprint.draw_.size();
    // A dense dab revisits these pages for orientation checks, refit and tile shading.
    // The directory updates its read pointers when a page detaches. Never retain raw
    // pointers across a version change, or build a full table for a fine brush.
    if (cachePages) {
        target.positions_.BuildAccessAccelerator();
    }
    std::vector<Surface::Point*> pages(cachePages ? pageCount : 0);
    // Validate the stored precision before recording a change. A sub-ULP
    // displacement must not detach a page or mark its polygons dirty.
    const auto write =
        [&](Surface::Vertex vertex, const glm::dvec3& prior, const glm::dvec3& point) {
            constexpr double limit = std::numeric_limits<Surface::Scalar>::max();
            if (!IsFinite(point) || std::abs(point.x) > limit || std::abs(point.y) > limit ||
                std::abs(point.z) > limit) {
                return false;
            }
            const Surface::Point packed(point.x, point.y, point.z);
            if (glm::dvec3(packed[0], packed[1], packed[2]) == prior) {
                return true;
            }
            const auto id = vertex.Index();
            if (pages.empty()) {
                target.SetPosition(vertex, packed);
            } else {
                auto& page = pages[id / pageSize];
                if (!page) {
                    page = &target.positions_(id - id % pageSize, true);
                }
                page[id % pageSize] = packed;
            }
            changed.push_back(vertex);
            words[id / 64] |= std::uint64_t{1} << (id % 64);
            return true;
        };
    const auto& brush = footprint.brush_;
    changed.reserve(footprint.draw_.size() + footprint.hits_.size());
    if (!footprint.draw_.empty()) {
        const double gain = Strength(brush.tool_, brush.strength_, footprint.sample_.pressure_);
        // The fitted plane supplies one common direction for the entire patch.
        const auto offset = footprint.normal_ * (brush.radius_ * (gain * fraction));
        for (const auto& hit : footprint.draw_) {
            if (!(hit.weight_ > 0.)) {
                continue;
            }
            // Gather emits a vertex only once. A detached page still contains
            // the original value at every slot that has not yet been visited.
            const auto       id    = hit.vertex_.Index();
            const auto*      page  = pages.empty() ? nullptr : pages[id / pageSize];
            const auto&      value = page ? page[id % pageSize] : source.GetPosition(hit.vertex_);
            const glm::dvec3 prior(value[0], value[1], value[2]);
            const auto       point = prior + offset * hit.weight_;
            if (!write(hit.vertex_, prior, point)) {
                return false;
            }
        }
    }
    for (const auto& hit : footprint.hits_) {
        auto point = hit.point_ + hit.delta_ * fraction;
        if (!RespectMirrors(brush, hit.point_, point) || !write(hit.vertex_, hit.point_, point)) {
            return false;
        }
    }
    return !changed.empty();
}

/**
 * @brief Keep reflected Draw continuous on surfaces with unequal local slopes.
 * @param target Private candidate, discarded on failure.
 * @param source Unmodified geometry for the entire dab.
 * @param footprint Shared measurements, directions and mirror weights.
 * @param stop Skip validation of discarded candidates and any remaining retries.
 * @return True only after every affected face passes validation.
 */
bool ApplyPatch(
    SculptMesh&            target,
    const SculptMesh&      source,
    Footprint&             footprint,
    const std::stop_token& stop) {
    const bool reflected = footprint.count_ > 1 && footprint.brush_.tool_ == Tool::DRAW;
    const int  retries   = reflected ? 3 : 0;
    double     fraction  = 1.;
    for (int attempt = 0; attempt <= retries && !stop.stop_requested(); ++attempt) {
        /*
         * Only a complete write that failed the face check can be retried.
         * Restore the COW snapshot before reducing all displacements together.
         * A nonfinite coordinate or a seam crossing still rejects the dab.
         */
        if (attempt) {
            target = source;
            fraction *= .5;
        }
        if (!WritePatch(target, source, footprint, fraction) || stop.stop_requested()) {
            return false;
        }
        if (ValidatePatch(source, target, footprint)) {
            return true;
        }
    }
    return false;
}
}

/**
 * @brief Samples a single immutable surface before applying any point updates.
 * @param target Private candidate.
 * @param source Surface queried by the current brush.
 * @param start Stroke baseline used for height limiting.
 * @param origin Session rest shape.
 * @param footprint Shared brush measurements and scratch space.
 * @param stop Stop between kernel evaluation, writing and validation.
 * @return True if the affected polygons and changed positions pass inspection.
 */
bool Deform(
    SculptMesh&                  target,
    const SculptMesh&            source,
    const SculptMesh&            start,
    const SculptMesh::Positions& origin,
    Footprint&                   footprint,
    const std::stop_token&       stop) {
    if (footprint.blocks_.ready_ || !footprint.draw_.empty()) {
        return ApplyPatch(target, source, footprint, stop);
    }
    const auto tool     = footprint.brush_.tool_;
    const bool boundary = tool == Tool::BOUNDARY || tool == Tool::BEND_BOUNDARY_CLOTH ||
                          tool == Tool::TWIST_BOUNDARY_CLOTH;
    SculptFor(footprint.hits_.size(), 512, [&](size_t i) {
        auto& hit = footprint.hits_[i];
        if (tool == Tool::BOUNDARY || tool == Tool::DENSITY) {
            return;
        }
        if (tool == Tool::ERASE_DISPLACEMENT || tool == Tool::SMEAR_DISPLACEMENT) {
            hit.delta_ = Transfer(source, origin, footprint, hit);
        } else if (tool == Tool::RELAX_SLIDE || tool == Tool::RELAX_PINCH) {
            hit.delta_ = Slide(source, hit, footprint);
        } else {
            Evaluate(hit, start, footprint);
        }
    });
    if (stop.stop_requested()) {
        return false;
    }
    if (boundary) {
        PropagateBoundary(source, footprint);
    }
    const double pressure = footprint.sample_.pressure_;
    const double strength = footprint.brush_.strength_;
    if (tool == Tool::SMOOTH && strength > 0.) {
        SmoothIterations(source, footprint, 4. * strength * strength * pressure - 1.);
    } else if (tool == Tool::CLAY) {
        // A quarter-strength inverse-pressure finish acts on the displaced surface.
        SmoothIterations(source, footprint, 1. - pressure);
    } else if (tool == Tool::DENSITY) {
        SmoothIterations(source, footprint, .4);
    }
    if (IsCloth(tool)) {
        SolveCloth(source, footprint, stop);
        if (stop.stop_requested()) {
            return false;
        }
    }
    if (ApplyPatch(target, source, footprint, stop)) {
        return true;
    }
    if (tool != Tool::RELAX_PINCH && tool != Tool::RELAX_SLIDE) {
        return false;
    }
    // Edges converging on one point can fold a single polygon. Back off the
    // step as a unit, retaining the mask and mirror ratios. Never publish a
    // partially written candidate or accept a reversed face.
    for (int retry = 0; retry < 3 && !footprint.changed_.empty() && !stop.stop_requested();
         ++retry) {
        for (auto vertex : footprint.changed_) {
            target.SetPosition(vertex, source.GetPosition(vertex));
        }
        for (auto& hit : footprint.hits_) {
            hit.delta_ *= .5;
        }
        if (ApplyPatch(target, source, footprint, stop)) {
            return true;
        }
    }
    return false;
}
}
