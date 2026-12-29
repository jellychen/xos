/**
 * @file footprint.cc
 * @brief Computes one immutable neighborhood and blends the active mirror copies.
 */

#include "footprint.h"

#include "batch.h"
#include "falloff.h"
#include "reach.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <limits>

namespace XOS::TS::Sculpter::Detail {

namespace {

/** @brief Radius of the surface normal sample, independent of the falloff curve. */
double NormalRadius(Tool tool) noexcept {
    switch (tool) {
    case Tool::THUMB:
    case Tool::NUDGE:       return .3;
    case Tool::CLAY:
    case Tool::FLATTEN:     return .75;
    case Tool::CLAY_THUMB:
    case Tool::FILL:        return 1.;
    case Tool::CLAY_STRIPS: return 1.2;
    default:                return .5;
    }
}

/** @brief Plane tools can measure height over a wider area than orientation. */
double CenterRadius(Tool tool) noexcept {
    switch (tool) {
    case Tool::FLATTEN:
    case Tool::PLATEAU: return 1.;
    default:            return NormalRadius(tool);
    }
}

/** @brief Smoothly approach one at the center and zero at the outer ring. */
double CenterWeight(double distance) noexcept {
    const double t = std::max(0., 1. - distance);
    return t * t * (3. - 2. * t);
}

/**
 * @brief Measures the corner normals and boundary-aware one-ring displacement in one pass.
 * @param mesh Fixed source version for this dab.
 * @param hit Vertex and position to measure.
 */
void Measure(const SculptMesh& mesh, Hit& hit) {
    const bool rim   = mesh.rings_->IsBoundary(hit.vertex_);
    unsigned   count = 0;
    for (auto edge : mesh.rings_->Fan(hit.vertex_)) {
        const auto next = Position(mesh, mesh.rings_->ToVertex(edge)) - hit.point_;
        if (edge.first.IsValid()) {
            const auto prev =
                Position(mesh, mesh.rings_->ToVertex(mesh.rings_->Prev(mesh.rings_->Prev(edge)))) -
                hit.point_;
            hit.normal_ += glm::cross(next, prev);
        }

        /*
         * Boundary smoothing must not shrink a rim toward its interior neighbors.
         */
        if (!rim || mesh.rings_->RimEdge(hit.vertex_, edge)) {
            hit.relaxation_ += next;
            ++count;
        }
    }
    hit.normal_ = BrushUnit(hit.normal_);
    if (count) {
        hit.relaxation_ /= static_cast<double>(count);
    }
}

/**
 * @brief Measure a live Laplacian and facing normal without freezing the preceding dab.
 * @param mesh Previous accepted preview.
 * @param vertex Slot in the immutable topology.
 * @param p Position in this preview.
 * @param fan Complete circular triangle fan, or an empty fallback marker.
 * @param relaxation Receives the simultaneous one-ring displacement.
 * @return Unit normal in the same winding and summation order as the general kernel.
 */
glm::dvec3 MeasureSmooth(
    const SculptMesh& mesh,
    Surface::Vertex   vertex,
    const glm::dvec3& p,
    const DrawFan&    fan,
    glm::dvec3&       relaxation) {
    if (!fan.count_) {
        /*
         * Open rims average only their boundary neighbors. Non-triangular faces
         * also need their actual previous corner, not a cached triangle edge.
         */
        Hit hit;
        hit.vertex_ = vertex;
        hit.point_  = p;
        Measure(mesh, hit);
        relaxation = hit.relaxation_;
        return hit.normal_;
    }

    /*
     * The next outgoing neighbor closes the current triangle. Visit each
     * position once while accumulating both the area and the relaxation.
     */
    const auto first = Position(mesh, fan.neighbors_[0]) - p;
    auto       edge  = first;
    glm::dvec3 area(0.);
    relaxation = first;
    for (unsigned j = 1; j < fan.count_; ++j) {
        const auto next = Position(mesh, fan.neighbors_[j]) - p;
        area += glm::cross(edge, next);
        relaxation += next;
        edge = next;
    }
    area += glm::cross(edge, first);
    relaxation /= static_cast<double>(fan.count_);
    return BrushUnit(area);
}

/**
 * @brief Filter facing and accumulate the shared plane in reflection order.
 * @param patch Brush, centers and view for this dab.
 * @param block Exclusively owned block with surface membership already resolved.
 * @param local Slot in this block.
 * @param p Frozen position used for orientation.
 * @param live Current position used for radial falloff.
 * @param normalRadius Radius of the area-normal sample in model units.
 * @return True when at least one tip contributes to the vertex.
 */
bool WeighReflections(
    const Footprint&  patch,
    DrawBlock&        block,
    size_t            local,
    const glm::dvec3& p,
    const glm::dvec3& live,
    double            normalRadius) {
    /*
     * Do not count back faces in a blend. Retain the general kernel's peak
     * strength through the mirror seam instead of adding all tip strengths.
     */
    auto&       copies = block.copies_[local];
    const auto& normal = block.directions_[local];
    double      sum = 0., peak = 0.;
    for (unsigned bits = copies; bits; bits &= bits - 1) {
        const auto j = std::countr_zero(bits);
        const auto w = patch.Weight(live, j);
        if (!(w > 0.) || (patch.brush_.front_faces_only_ &&
                          glm::dot(normal * patch.signs_[j], patch.view_) <= 0.)) {
            copies &= ~(1u << j);
            continue;
        }
        sum += w;
        peak = std::max(peak, w);
    }
    if (!copies) {
        return false;
    }
    const auto blend      = peak / sum;
    block.weights_[local] = std::has_single_bit(copies) ? peak : blend;

    /*
     * The reduction runs in spatial order after all workers finish. Keep the
     * order of mirror copies within each slot deterministic as well.
     */
    for (unsigned bits = copies; bits; bits &= bits - 1) {
        const auto j     = std::countr_zero(bits);
        const auto delta = p - patch.centers_[j];
        const auto d2    = glm::dot(delta, delta);
        if (d2 < normalRadius * normalRadius) {
            const auto influence = blend * CenterWeight(std::sqrt(d2) / normalRadius);
            const auto reflected = patch.signs_[j] * normal;
            block.contributions_.push_back(
                {reflected * influence, glm::dot(reflected, patch.view_) > 0.});
        }
    }
    return true;
}

}

/**
 * @brief Applies the same selection to deformation, coloring and edge refinement.
 * @param weight Painted vertex weight or zero on a surface without a mask.
 * @return Allowed strength at this vertex.
 */
double Footprint::Freedom(double weight) const noexcept {
    if (brush_.tool_ == Tool::MASK || mask_mode_ == MaskMode::DISABLED) {
        return 1.0;
    }
    switch (mask_mode_) {
    case MaskMode::INSIDE:  return weight > 0.0 ? 1.0 : 0.0;
    case MaskMode::OUTSIDE: return weight <= 0.0 ? 1.0 : 0.0;
    default:                return 1.0 - std::clamp(weight, 0.0, 1.0);
    }
}

/**
 * @brief Evaluates tip shape in the original stroke frame.
 * @param point Model-space query.
 * @param copy Active reflection index.
 * @return Weight before pressure, masking and symmetry feathering.
 */
double Footprint::Weight(const glm::dvec3& point, size_t copy) const noexcept {
    const auto local    = signs_[copy] * (point - centers_[copy]) / brush_.radius_;
    double     distance = glm::length(local);
    if (brush_.tool_ == Tool::ELASTIC_GRAB || brush_.tool_ == Tool::ELASTIC_SNAKE_HOOK) {
        /*
         * Keep the long-range elastic response out to three radii and blend
         * smoothly to rest in the fourth, so querying a small tip stays local.
         */
        const double t = std::clamp(4.0 - distance, 0.0, 1.0);
        return t * t * (3.0 - 2.0 * t);
    }
    switch (brush_.tool_) {
    case Tool::GRAB_2D:      distance = glm::length(local - view_ * glm::dot(local, view_)); break;
    case Tool::BLEND_SQUARE:
    case Tool::PAINT_SQUARE:
    case Tool::PAINT_BLEND:  {
        const bool paint = brush_.tool_ == Tool::PAINT_SQUARE;
        const auto right = sample_.right_ == glm::dvec3(0.) ? glm::dvec3(1, 0, 0) : sample_.right_;
        auto       up    = BrushUnit(glm::cross(normal_, right));
        if (up == glm::dvec3(0.)) {
            up = BrushUnit(glm::cross(
                normal_, std::abs(normal_.z) < .9 ? glm::dvec3(0, 0, 1) : glm::dvec3(0, 1, 0)));
        }
        const double x = std::abs(glm::dot(local, glm::cross(up, normal_))) / (paint ? .7 : 1.);
        const double y = std::abs(glm::dot(local, up));
        if (std::abs(glm::dot(local, normal_)) >= 1.) {
            return 0.;
        }
        // The rounded rectangle has a flat core and a separate depth clip.
        const double rim = paint ? .17613636 : .4;
        distance         = std::hypot(std::max(0., x + rim - 1.), std::max(0., y + rim - 1.)) / rim;
        break;
    }
    case Tool::CLAY_STRIPS: {
        const auto tangent = sample_.drag_ - normal_ * glm::dot(sample_.drag_, normal_);
        const auto axis =
            glm::length(tangent) > 0.0
                ? BrushUnit(tangent)
                : BrushUnit(glm::cross(
                      normal_,
                      std::abs(normal_.z) < 0.9 ? glm::dvec3(0, 0, 1) : glm::dvec3(0, 1, 0)));
        const double x = std::abs(glm::dot(local, axis));
        const double y = std::abs(glm::dot(local, glm::cross(normal_, axis)));
        distance       = std::hypot(std::max(0., x - .85), std::max(0., y - .85)) / .15;
        break;
    }
    default: break;
    }
    return TipWeight(brush_.tool_, distance, brush_.falloff_);
}

/**
 * @brief Applies directional feathering without multiplying pressure at a symmetry plane.
 * @param hit Accepted vertex with positive total weight.
 * @param direction Direction expressed in the brush's original local frame.
 * @return Symmetric weighted direction.
 */
glm::dvec3 Footprint::Reflect(const Hit& hit, const glm::dvec3& direction) const noexcept {
    glm::dvec3 result(0.0);
    for (size_t i = 0; i < count_; ++i) {
        result += signs_[i] * direction * hit.weights_[i];
    }
    return result / hit.sum_;
}

/**
 * @brief Gathers each affected slot once and fits the plane in a common coordinate frame.
 * @param mesh Validated immutable surface.
 * @param tree Point hierarchy indexing this version.
 * @param brush Requested preset and symmetry.
 * @param sample Absolute hit and pressure.
 * @param refinement Collect potential midpoint owners instead of weighted vertices.
 * @param reference Optional stroke-start mesh for original-position falloff.
 * @param stop Abandon this query without retrying a cancelled block gather.
 * @return False on cancellation or when no vertex is eligible.
 */
bool Footprint::Prepare(
    const SculptMesh&      mesh,
    const VertexTree&      tree,
    const Brush&           brush,
    const Sample&          sample,
    bool                   refinement,
    const SculptMesh*      reference,
    const std::stop_token& stop) {
    blocks_.ready_   = false;
    longest_squared_ = 0;
    brush_           = brush;
    sample_          = sample;
    normal_          = BrushUnit(sample.normal_);
    if (normal_ == glm::dvec3(0.0)) {
        if (brush.front_faces_only_) {
            return false;
        }
        normal_ = glm::dvec3(0, 0, 1);
    }

    /*
     * Reflect only enabled components. Unchanged coordinates retain their original bits.
     */
    view_       = sample.view_ == glm::dvec3(0.0) ? normal_ : BrushUnit(sample.view_);
    signs_[0]   = glm::dvec3(1.0);
    centers_[0] = sample.center_;
    count_      = 1;
    for (int axis = 0; axis < 3; ++axis) {
        if (!brush.mirror_[axis]) {
            continue;
        }
        const double flipped = brush.origin_[axis] + (brush.origin_[axis] - sample.center_[axis]);
        if (!std::isfinite(flipped)) {
            return false;
        }
        for (size_t i = 0; i < count_; ++i) {
            signs_[i + count_]         = signs_[i];
            signs_[i + count_][axis]   = -1.0;
            centers_[i + count_]       = centers_[i];
            centers_[i + count_][axis] = flipped;
        }
        count_ *= 2;
    }

    /*
     * Square tips require a circumscribed sphere. Projected grabs include the full depth.
     */
    const bool square = brush.tool_ == Tool::PAINT_SQUARE || brush.tool_ == Tool::BLEND_SQUARE ||
                        brush.tool_ == Tool::PAINT_BLEND || brush.tool_ == Tool::CLAY_STRIPS;
    std::array<glm::dvec3, 8> axes;
    size_t                    axisCount = 0;
    if (brush.tool_ == Tool::GRAB_2D) {
        axisCount = count_;
        for (size_t j = 0; j < count_; ++j) {
            axes[j] = signs_[j] * view_;
        }
    }
    double radius = brush.radius_ * (square ? std::sqrt(3.0) : 1.0);
    if (!refinement &&
        (brush.tool_ == Tool::ELASTIC_GRAB || brush.tool_ == Tool::ELASTIC_SNAKE_HOOK)) {
        radius *= 4.0;
    }
    if (refinement) {
        /*
         * An endpoint of a covered midpoint lies in this expanded sphere.
         * Preserve a projected grab's unlimited depth along the view axis.
         */
        radius =
            std::nextafter(radius + tree.MidpointReach(), std::numeric_limits<double>::infinity());
    }
    // Keep bounds, ray hits and the geodesic budget in the same frame. A ridge
    // raised by this stroke must not cut off its own remaining samples.
    const auto& support = reference ? *reference : mesh;
    const auto  mask    = mesh.GetVertexProperty<float>("v:sculpt:mask");
    /*
     * The simultaneous single-pass Smooth case needs only a live one-ring
     * displacement. Stronger smoothing keeps the full multi-pass kernel.
     */
    const bool draw = reference && brush.tool_ == Tool::DRAW;
    const bool smooth =
        !reference && brush.tool_ == Tool::SMOOTH && count_ == 1 &&
        (brush.strength_ <= 0. || 4. * brush.strength_ * brush.strength_ * sample.pressure_ <= 1.);
    const bool compact = !refinement && !mask && !brush.lock_boundary_ &&
                         mask_mode_ != MaskMode::INSIDE && sample.view_ != glm::dvec3(0.);
    if (compact && (draw || smooth) && mesh.VerticesSize() >= 65536 &&
        PrepareBlocks(mesh, support, tree, stop)) {
        return true;
    }
    if (stop.stop_requested()) {
        return false;
    }
    tree.Gather(
        support,
        {centers_.data(), count_},
        radius,
        {axes.data(), axisCount},
        candidates_,
        visited_);
    if (brush.connected_only_) {
        LimitToSurface(support, tree, radius, stop);
    }
    if (stop.stop_requested()) {
        return false;
    }
    if (refinement) {
        return !candidates_.empty();
    }

    if (compact && draw && count_ == 1 &&
        (mesh.VerticesSize() >= 65536 || draw_slots_.Size() >= mesh.VerticesSize()) &&
        candidates_.size() >= 1024 && candidates_.size() <= 512 * 1024) {
        return PrepareDraw(mesh, *reference);
    }
    draw_.clear();
    const bool strips = brush.tool_ == Tool::CLAY_STRIPS && sample.view_ != glm::dvec3(0.);
    hits_.resize(candidates_.size());
    SculptFor(candidates_.size(), 512, [&](size_t i) {
        auto& hit   = hits_[i];
        hit         = Hit{};
        hit.vertex_ = candidates_[i].first;
        if (brush.lock_boundary_ && mesh.rings_->IsBoundary(hit.vertex_)) {
            return;
        }
        if (mask || mask_mode_ == MaskMode::INSIDE) {
            hit.freedom_ = Freedom(mask ? mask[hit.vertex_] : 0.0);
            if (!(hit.freedom_ > 0.0)) {
                return;
            }
        }
        hit.point_ = Position(mesh, hit.vertex_);
        if (reference && reference->IsValid(hit.vertex_)) {
            const auto live = hit.point_;
            hit.point_      = Position(*reference, hit.vertex_);
            Measure(*reference, hit);
            hit.point_ = live;
        } else {
            Measure(mesh, hit);
        }
        for (unsigned bits = candidates_[i].second; bits; bits &= bits - 1) {
            const auto j = std::countr_zero(bits);
            if (brush.front_faces_only_ && glm::dot(hit.normal_ * signs_[j], view_) <= 0.0) {
                continue;
            }
            const bool fixed = brush.tool_ == Tool::LAYER || brush.tool_ == Tool::DRAW_SHARP ||
                               brush.tool_ == Tool::RELAX_SLIDE || brush.tool_ == Tool::RELAX_PINCH;
            const auto tip = fixed && reference && reference->IsValid(hit.vertex_)
                                 ? Position(*reference, hit.vertex_)
                                 : hit.point_;
            // Orient square tips from the surface neighborhood before clipping the square.
            double weight = strips ? 1. : Weight(tip, j);
            if (brush.tool_ == Tool::GRAB_SILHOUETTE) {
                const double side = glm::dot(sample.drag_, normal_);
                const auto   axis = BrushUnit(sample.drag_) * double((side > 0.) - (side < 0.));
                weight *= std::max(0.0, glm::dot(axis, hit.normal_ * signs_[j]));
            }
            hit.weights_[j] = weight;
            hit.sum_ += weight;
            hit.peak_ = std::max(hit.peak_, weight);
        }
    });
    std::erase_if(hits_, [](const Hit& hit) { return !(hit.sum_ > 0.0); });
    if (hits_.empty()) {
        return brush.tool_ == Tool::DENSITY;
    }

    return FitPlane(reference, strips);
}

/**
 * @brief Evaluate disjoint spatial blocks, reusing only those from the preceding stamp.
 * @param mesh Current geometry for the live falloff.
 * @param start Frozen geometry for normals and path validation.
 * @param tree Spatial index matching the frozen geometry.
 * @param stop Skip remaining blocks if the user has cancelled the stroke.
 * @return True for a complete block patch. False requests cancellation or a general gather.
 */
bool Footprint::PrepareBlocks(
    const SculptMesh&      mesh,
    const SculptMesh&      start,
    const VertexTree&      tree,
    const std::stop_token& stop) {
    constexpr size_t width  = DrawBlock::kSize;
    auto&            blocks = blocks_;
    const double     radius = brush_.radius_;
    /*
     * Two symmetry planes can produce four disjoint tips. Budget their union
     * by block storage, including partially occupied leaves. Keep the smaller
     * single-plane limit and allocate only the blocks actually touched.
     */
    constexpr size_t reflectedLimit = (64u * 1024 * 1024) / sizeof(DrawBlock);
    const size_t     limit          = count_ >= 4 ? reflectedLimit : 1024;
    const auto       count          = tree.GatherBlocks(
        {centers_.data(), count_}, radius, width, width * limit, blocks.ranges_, visited_);
    if (count < 8192 || count < mesh.positions_.CountOfCells() || blocks.ranges_.size() > limit) {
        return false;
    }
    blocks.pages_.assign(mesh.positions_.CountOfCells(), 0);
    blocks.capacity_ = count;
    if (!blocks.Bind(tree)) {
        return false;
    }
    auto&       active       = blocks.active_;
    const auto& vertices     = *blocks.order_;
    const auto  normalRadius = radius * NormalRadius(Tool::DRAW);
    const bool  mirrored     = count_ > 1;
    const bool  smooth       = brush_.tool_ == Tool::SMOOTH;
    if (mirrored && !GatherReflections(start, tree, *this, stop)) {
        return false;
    }
    const auto fill = [&](const auto& reaches) {
        SculptFor(active.size(), 1, [&](size_t index) {
            auto& block  = *active[index];
            block.valid_ = false;
            if (stop.stop_requested()) {
                return;
            }
            block.contributions_.clear();
            size_t budget = 0;
            for (auto i = block.first_; i < block.end_; ++i) {
                const auto local      = i % DrawBlock::kSize;
                block.weights_[local] = 0.;
                if (mirrored && !block.copies_[local]) {
                    continue;
                }
                const auto v = vertices[i];
                const auto p = Position(start, v);
                if (mirrored) {
                    if (!WeighReflections(
                            *this, block, local, p, Position(mesh, v), normalRadius)) {
                        continue;
                    }
                } else {
                    const auto delta = p - centers_[0];
                    const auto d2    = glm::dot(delta, delta);
                    if (!(d2 < radius * radius)) {
                        continue;
                    }
                    /*
                     * Each slot has a single writer. Retain the first successful neighbor
                     * in the byte that also records initialization of the immutable fan.
                     */
                    auto& fan       = block.fans_[local];
                    auto& direction = block.directions_[local];
                    auto& first     = block.first_neighbor_[local];
                    if (!first) {
                        direction = DrawNormal(start, v, p, fan);
                        first     = 1;
                    }
                    if (!reaches(0, v, p, budget, fan.count_ ? &fan : nullptr, first)) {
                        return;
                    }
                    const auto normal =
                        smooth ? MeasureSmooth(mesh, v, p, fan, direction) : direction;
                    const bool front = glm::dot(normal, view_) > 0.;
                    if (brush_.front_faces_only_ && !front) {
                        continue;
                    }
                    const auto   live = smooth ? p : Position(mesh, v);
                    const double w    = brush_.falloff_ == 1.
                                            ? CenterWeight(glm::length((live - centers_[0]) / radius))
                                            : Weight(live, 0);
                    if (!(w > 0.)) {
                        continue;
                    }
                    block.weights_[local] = w;

                    if (!smooth && d2 < normalRadius * normalRadius) {
                        const auto influence = CenterWeight(std::sqrt(d2) / normalRadius);
                        if (influence > 0.) {
                            block.contributions_.push_back({normal * influence, front});
                        }
                    }
                }
                /*
                 * Different blocks can reference one storage page. Mark it for
                 * detachment before the parallel write phase.
                 */
                std::atomic_ref page(blocks.pages_[v.Index() / SculptMesh::kPageSize]);
                if (!page.load(std::memory_order_relaxed)) {
                    page.store(1, std::memory_order_relaxed);
                }
            }
            block.valid_ = true;
        });
        return std::ranges::all_of(active, [](const auto& b) { return b->valid_; });
    };
    if (brush_.connected_only_ && !mirrored) {
        if (!CheckPaths(start, tree, *this, radius, count, fill)) {
            return false;
        }
    } else if (!fill([](const auto&...) { return true; })) {
        return false;
    }

    /*
     * Retain the general Draw kernel's summation order for identical normals.
     */
    glm::dvec3 area(0.), rear(0.);
    for (const auto& block : active) {
        for (const auto& [value, front] : block->contributions_) {
            (front ? area : rear) += value;
        }
    }
    const auto direction = BrushUnit(area == glm::dvec3(0.) ? rear : area);
    if (direction != glm::dvec3(0.)) {
        normal_ = direction;
    }
    draw_.clear();
    hits_.clear();
    blocks.ready_ = true;
    return true;
}

/**
 * @brief Reuse stroke-start normals while sampling the moving surface for Draw.
 * @param mesh Current preview, including relief deposited by earlier dabs.
 * @param start Frozen surface used by the brush for orientation.
 * @return True when the tip covers a visible, nonzero weight.
 */
bool Footprint::PrepareDraw(const SculptMesh& mesh, const SculptMesh& start) {
    hits_.clear();
    previous_draw_.swap(draw_);
    previous_fans_.swap(draw_fans_);
    draw_.resize(candidates_.size());
    draw_fans_.resize(candidates_.size());
    const double radius = NormalRadius(Tool::DRAW) * brush_.radius_;
    const bool   smooth = brush_.falloff_ == 1.;
    if (draw_slots_.Size() < mesh.VerticesSize()) {
        draw_slots_.Resize(mesh.VerticesSize());
    }
    for (const auto& candidate : candidates_) {
        draw_slots_.Touch(candidate.first.Index());
    }
    // Gather emits each live vertex once. A worker owns its directory slot
    // and can publish the next lookup while reading immutable previous hits.
    SculptFor(draw_.size(), 512, [&](size_t i) {
        const auto vertex = candidates_[i].first;
        auto&      slot   = draw_slots_.Prepared(vertex.Index());
        const auto point  = Position(start, vertex);
        auto&      hit    = draw_[i];
        auto&      fan    = draw_fans_[i];
        hit.vertex_       = vertex;
        if (slot < previous_draw_.size() && previous_draw_[slot].vertex_ == vertex) {
            hit.normal_ = previous_draw_[slot].normal_;
            fan         = previous_fans_[slot];
        } else {
            hit.normal_ = DrawNormal(start, vertex, point, fan);
        }
        slot             = static_cast<std::uint32_t>(i);
        const bool front = glm::dot(hit.normal_, view_) > 0.;
        if (brush_.front_faces_only_ && !front) {
            hit.weight_ = hit.influence_ = 0.;
            return;
        }
        const auto live = Position(mesh, vertex);
        hit.weight_     = smooth ? CenterWeight(glm::length((live - centers_[0]) / brush_.radius_))
                                 : Weight(live, 0);
        const auto   delta   = point - centers_[0];
        const double squared = glm::dot(delta, delta);
        hit.influence_       = hit.weight_ > 0. && squared < radius * radius
                                   ? CenterWeight(std::sqrt(squared) / radius)
                                   : 0.;
    });
    // Preserve the full kernel's summation order across worker counts.
    glm::dvec3 area(0.), rear(0.);
    bool       active = false;
    for (const auto& hit : draw_) {
        active |= hit.weight_ > 0.;
        if (hit.influence_ > 0.) {
            auto& sum = brush_.front_faces_only_ || glm::dot(hit.normal_, view_) > 0. ? area : rear;
            sum += hit.normal_ * hit.influence_;
        }
    }
    const auto direction = BrushUnit(area == glm::dvec3(0.) ? rear : area);
    if (direction != glm::dvec3(0.)) {
        normal_ = direction;
    }
    return active;
}

/**
 * @brief Reduce in stable tree order so serial and parallel evaluation fit the same plane.
 * @param reference Optional stroke-start coordinates for non-accumulating tools.
 * @param strips Orient a rounded square after measuring its support.
 * @return True when the final support is usable.
 */
bool Footprint::FitPlane(const SculptMesh* reference, bool strips) {
    const auto& brush  = brush_;
    const auto& sample = sample_;
    glm::dvec3  normals(0.0), rear(0.0), center(0.0);
    double      total = 0.0;
    const auto  tool  = brush.tool_;
    /*
     * Broad hard tips anchor to the actual weighted contact. Estimating
     * their plane from a small central disk amplifies local ridges.
     */
    const bool fit = sample.view_ != glm::dvec3(0.) && tool != Tool::PLATEAU &&
                     tool != Tool::TRIM &&
                     (RequiresMotion(tool) || tool == Tool::CLAY || tool == Tool::DRAW ||
                      tool == Tool::THUMB || tool == Tool::BLOB || tool == Tool::CREASE ||
                      tool == Tool::CREASE_SHARP || tool == Tool::DRAW_SHARP);
    const double orientation = NormalRadius(tool) * brush.radius_;
    const double height      = CenterRadius(tool) * brush.radius_;
    for (const auto& hit : hits_) {
        for (size_t j = 0; j < count_; ++j) {
            if (hit.weights_[j] == 0.0) {
                continue;
            }
            const double weight   = hit.weights_[j] * hit.peak_ / hit.sum_ * hit.freedom_;
            const auto   location = reference && reference->IsValid(hit.vertex_)
                                        ? Position(*reference, hit.vertex_)
                                        : hit.point_;
            const auto   p        = signs_[j] * (location - centers_[j]);
            if (fit) {
                const double distance  = glm::length(p);
                const double influence = hit.peak_ / hit.sum_ * hit.freedom_;
                // Opposite sides of a thin sheet must not cancel the Draw direction.
                const auto normal = signs_[j] * hit.normal_;
                auto& sum = tool == Tool::DRAW && glm::dot(normal, view_) <= 0. ? rear : normals;
                sum += normal * (influence * CenterWeight(distance / orientation));
                if (distance <= height * (1. + 1.e-10)) {
                    center += p * ((1. - CenterWeight(distance / height)) * influence);
                    total += influence;
                }
            } else {
                normals += weight * signs_[j] * hit.normal_;
                center += weight * p;
                total += weight;
            }
        }
    }
    const auto area = BrushUnit(normals == glm::dvec3(0.) ? rear : normals);
    if ((sample.normal_ == glm::dvec3(0.0) || fit ||
         (sample.view_ != glm::dvec3(0.) && (tool == Tool::TRIM || tool == Tool::PLATEAU))) &&
        area != glm::dvec3(0.)) {
        normal_ = area;
    }
    plane_ = total > 0 ? glm::dot(center / total, normal_) : 0.;
    if (!std::isfinite(plane_)) {
        return false;
    }
    if (strips) {
        return ClipStrips(total > 0. ? center / total : glm::dvec3(0.));
    }
    return tool != Tool::SCRAPE_MULTIPLANE || FitScraper(orientation);
}

/**
 * @brief Clip the square tip after establishing its local axes.
 * @param offset Center of the contact relative to the cursor.
 * @return True when vertices remain.
 */
bool Footprint::ClipStrips(const glm::dvec3& offset) {
    for (auto& hit : hits_) {
        hit.sum_ = hit.peak_ = 0.;
        for (size_t j = 0; j < count_; ++j) {
            if (hit.weights_[j] > 0.) {
                const auto weight = Weight(hit.point_ - signs_[j] * offset, j);
                hit.weights_[j]   = weight;
                hit.sum_ += weight;
                hit.peak_ = std::max(hit.peak_, weight);
            }
        }
    }
    std::erase_if(hits_, [](const Hit& hit) { return hit.sum_ <= 0.; });
    return !hits_.empty();
}

/**
 * @brief Sample local curvature and narrow the blade along its travel.
 * @param orientation Radius for sampling the two halves.
 * @return False when the blade misses the surface.
 */
bool Footprint::FitScraper(double orientation) {
    /*
     * Fit both sides of the tip independently. A crest bends the blade
     * downwards. A valley reverses the bend. Inverse strokes flatten.
     */
    const auto                across = BrushUnit(glm::cross(normal_, sample_.drag_));
    const auto                along  = glm::cross(normal_, across);
    std::array<glm::dvec3, 2> average{glm::dvec3(0.), glm::dvec3(0.)};
    glm::dvec2                heightSum(0.), count(0.);
    for (auto& hit : hits_) {
        hit.sum_ = hit.peak_ = 0.;
        for (size_t j = 0; j < count_; ++j) {
            if (hit.weights_[j] <= 0.) {
                continue;
            }
            const auto   p = signs_[j] * (hit.point_ - centers_[j]);
            const double d = glm::length(p) / orientation;
            if (d < 1.) {
                const int side = glm::dot(across, p) > 0 ? 1 : 0;
                average[side] += hit.normal_ * signs_[j] * (CenterWeight(d) * hit.freedom_);
                heightSum[side] += glm::dot(normal_, p);
                count[side] += 1.;
            }
            const auto shifted = hit.point_ + signs_[j] * along * glm::dot(along, p);
            hit.weights_[j]    = Weight(shifted, j);
            hit.peak_          = std::max(hit.peak_, hit.weights_[j]);
            hit.sum_ += hit.weights_[j];
        }
    }
    std::erase_if(hits_, [](const Hit& hit) { return hit.sum_ <= 0.; });
    if (hits_.empty()) {
        return false;
    }
    double angle = 0.;
    if (brush_.strength_ > 0.) {
        plane_ = 0.;
        if (count.x > 0. && count.y > 0.) {
            const double cosine = glm::dot(BrushUnit(average[0]), BrushUnit(average[1]));
            const double bend   = std::acos(std::clamp(cosine, -1., 1.));
            angle = std::copysign(bend, -(heightSum.x / count.x + heightSum.y / count.y));
        }
    }
    scrape_angle_      = std::lerp(scrape_angle_, angle, .8);
    const double slope = std::tan(std::clamp(scrape_angle_ * .5, -1.45, 1.45));
    slopes_            = {slope, -slope};
    return true;
}

}
