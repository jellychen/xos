/**
 * @file
 * @brief Plans material-efficient mixtures of supported webs, forks, and inclined struts.
 */

#include "auto-supports.h"

#include "support-taper.h"

#include "../../geometry/ring-index.h"
#include "../../geometry/same-outlines.h"
#include "../../geometry/extrusion-segments.h"
#include "../../geometry/scan-line.h"
#include "../../geometry/segment-distance.h"
#include "support-route.h"
#include "support-run.h"
#include "support-rows.h"
#include "surface-contacts.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>

namespace XOS::PrinterSlicer::Detail {

namespace {

/**
 * @brief Cost and final route of a feasible partition of a contact row.
 */
struct Choice {
    /**
     * @brief Total deposited volume over the partition in cubic millimeters.
     */
    double volume_ = std::numeric_limits<double>::infinity();
    /**
     * @brief Lowest capacity margin across the selected structures in this partition.
     */
    double stability_margin_ = std::numeric_limits<double>::infinity();
    /**
     * @brief Separate extrusion starts, used when material and minimum capacity margins tie.
     */
    std::size_t strokes_ = 0;
    /**
     * @brief Last structure, whose contact count leads to the preceding partition.
     */
    SupportRoute route_{};

    /**
     * @brief Compares feasible partitions by volume, capacity margin, then stroke count.
     * @param other Incumbent candidate, possibly infeasible.
     * @return True if this partition should replace the incumbent.
     */
    bool Improves(const Choice& other) const noexcept {
        return volume_ < other.volume_ - 1e-9 ||
               (std::abs(volume_ - other.volume_) <= 1e-9 &&
                (stability_margin_ > other.stability_margin_ ||
                 (stability_margin_ == other.stability_margin_ && strokes_ < other.strokes_)));
    }
};

/**
 * @brief Finds material on a scan row that exceeds the permitted lateral growth.
 * @param current Upper model section.
 * @param previous Model section immediately below it.
 * @param start Row datum in local XY.
 * @param direction Unit row direction.
 * @param lateral Allowed unsupported horizontal growth in millimeters.
 * @return Disjoint unsupported intervals on the row.
 */
Intervals Unsupported(
    const EdgeIndex& current,
    const EdgeIndex& previous,
    glm::dvec2       start,
    glm::dvec2       direction,
    double           lateral) {
    const auto model = ScanInside(current, start, direction);
    if (model.empty() || previous.edges_.empty()) {
        return model;
    }
    const auto lower = ScanInside(previous, start, direction);
    const auto rim =
        ScanCapsules(previous, start, direction, {model.front().x, model.back().y}, lateral);
    return Subtract(Subtract(model, lower), rim);
}

/**
 * @brief Routes one complete job while reserving accepted support envelopes across regions.
 */
class Planner {
public:

    /**
     * @brief Borrows geometry and computes one lane pitch suitable for all adaptive layers.
     * @param sections Local model edge indices.
     * @param origin XY translation into input coordinates.
     * @param options Caller-owned support settings.
     * @param stop Cooperative cancellation token.
     * @param layers Job output during the support pass.
     */
    Planner(
        std::span<const EdgeIndex> sections,
        glm::dvec2                 origin,
        const SliceOptions&        options,
        StopToken                  stop,
        std::vector<Layer>&        layers)
        : sections_(sections),
          origin_(origin),
          options_(options),
          stop_(stop),
          layers_(layers),
          occupancy_(layers.size()) {
        double height = 0.0;
        for (const auto& layer : layers_) {
            height = std::max(height, layer.top_z_ - layer.bottom_z_);
        }
        pitch_ = options_.line_width_ - height * (1.0 - std::numbers::pi / 4.0);
        slope_ = std::min(0.65, 0.40 * options_.line_width_ / height);
        spacing_ =
            std::max(4.0 * options_.line_width_, options_.line_width_ / options_.support_density_);
    }

    /**
     * @brief Samples each changed outer island on rows along its long axis and plans its supports.
     * @param tips Mesh minima sorted by local Z.
     * @param timing Machine settings for selecting a load-qualified taper.
     * @return Failure or NONE when every requested contact has a route.
     */
    SliceError Run(std::span<const glm::dvec3> tips, const SupportTiming& timing) {
        for (const auto& edit : options_.support_contact_edits_) {
            if (!edits_.emplace(Key(edit.sampled_), edit.position_).second) {
                return {ErrorCode::INVALID_OPTIONS, "Duplicate automatic support contact edit."};
            }
        }
        const double gradient  = 1.0 / std::tan(options_.support_angle_ * std::numbers::pi / 180.0);
        const auto   advancing = [&](std::size_t upper) {
            const auto& a = sections_[upper - 1];
            const auto& b = sections_[upper];
            if (a.edges_.empty() || b.edges_.empty()) {
                return false;
            }
            return std::abs(b.material_area_ - a.material_area_) >
                       std::max(1e-8, a.material_area_ * 1e-10) ||
                   glm::length(a.boxes_[1][0] - b.boxes_[1][0]) > 1e-7 ||
                   glm::length(a.boxes_[1][1] - b.boxes_[1][1]) > 1e-7;
        };
        std::size_t nextTip = 0;
        for (roof_ = 1; roof_ < layers_.size(); ++roof_) {
            if (stop_.stop_requested()) {
                return {
                    ErrorCode::CANCELLED, "Cancelled while sampling automatic supports.", roof_};
            }
            while (nextTip < tips.size() && tips[nextTip].z < layers_[roof_ - 1].sample_z_) {
                ++nextTip;
            }
            const auto firstTip = nextTip;
            while (nextTip < tips.size() && tips[nextTip].z < layers_[roof_].sample_z_) {
                ++nextTip;
            }
            if (firstTip == nextTip && SameOutlines(layers_[roof_ - 1], layers_[roof_])) {
                continue;
            }
            sloping_ = advancing(roof_) && ((roof_ > 1 && advancing(roof_ - 1)) ||
                                            (roof_ + 1 < layers_.size() && advancing(roof_ + 1)));
            if (!sections_[roof_ - 1].edges_.empty() &&
                options_.support_placement_ == SupportPlacement::EVERYWHERE) {
                shelves_.push_back(roof_);
            }
            const double ceiling = layers_[roof_].bottom_z_ - options_.support_z_gap_ + 1e-9;
            while (top_ + 1 < roof_ && layers_[top_ + 1].top_z_ <= ceiling) {
                ++top_;
            }
            if (sections_[roof_].edges_.empty()) {
                continue;
            }
            cavity_rings_.reset();
            const auto& lowerRings = layers_[roof_ - 1].contours_;
            if (options_.cavity_bridge_span_mm_ > 0.0 && options_.detect_bridges_ &&
                std::ranges::any_of(
                    lowerRings, [](const Contour& ring) { return ring.sealed_void_; })) {
                cavity_rings_.emplace(lowerRings);
                IndexCavityBridges();
                if (error_.code_ != ErrorCode::NONE) {
                    return error_;
                }
            }
            const auto&              rings = layers_[roof_].contours_;
            std::optional<RingIndex> owners;
            if (std::count_if(rings.begin(), rings.end(), [](const Contour& ring) {
                    return !ring.hole_;
                }) > 1) {
                owners.emplace(rings);
            }
            const double lateral =
                (layers_[roof_].sample_z_ - layers_[roof_ - 1].sample_z_) * gradient;
            for (std::size_t i = 0; i < rings.size(); ++i) {
                if (!rings[i].hole_) {
                    SampleIsland(
                        i,
                        owners ? &*owners : nullptr,
                        lateral,
                        tips.subspan(firstTip, nextTip - firstTip));
                    if (error_.code_ != ErrorCode::NONE) {
                        return error_;
                    }
                }
            }
        }
        if (!edits_.empty()) {
            return {
                ErrorCode::INVALID_OPTIONS, "A support contact edit no longer matches this slice."};
        }
        return SelectSupportTaper(layers_, tapers_, timing, stop_);
    }

private:

    /**
     * @brief Forms an exact key from the sampler coordinates supplied by the public result.
     * @param point Original input XY and bed-relative underside Z.
     * @return Comparable key for the user's contact edits.
     */
    static std::array<double, 3> Key(glm::dvec3 point) noexcept {
        return {point.z, point.y, point.x};
    }

    /**
     * @brief Tests the cancellation and bounded work limits of the automatic pass.
     * @return True while routing may continue.
     */
    bool CanContinue() {
        if (stop_.stop_requested()) {
            error_ = {
                ErrorCode::CANCELLED, "Cancelled while evaluating automatic supports.", roof_};
        } else if (work_ >= options_.max_support_search_steps_) {
            error_ = {
                ErrorCode::RESOURCE_LIMIT, "Automatic support search budget exceeded.", roof_};
        } else {
            ++work_;
        }
        return error_.code_ == ErrorCode::NONE;
    }

    /**
     * @brief Places rows within this island's own bounds so small detached features get sampled.
     * @param island Source outer contour index.
     * @param owners Optional index distinguishing nested and adjacent material islands.
     * @param lateral Maximum lateral growth already supported by the lower model.
     * @param tips Source mesh critical sites first appearing at this sample height.
     */
    void SampleIsland(
        std::size_t                 island,
        const RingIndex*            owners,
        double                      lateral,
        std::span<const glm::dvec3> tips) {
        runs_.clear();
        direction_        = SupportRowDirection(layers_[roof_].contours_[island]);
        const auto normal = Left(direction_);
        const auto rows   = SupportRowOffsets(
            layers_[roof_],
            layers_[roof_ - 1],
            sections_[roof_],
            sections_[roof_ - 1],
            island,
            origin_,
            normal,
            spacing_,
            sloping_ ? lateral : 0.0);
        if (!rows) {
            error_ = {ErrorCode::RESOURCE_LIMIT, "Automatic support row limit exceeded.", roof_};
            return;
        }
        for (const double y : *rows) {
            if (!CanContinue()) {
                return;
            }
            const auto start = normal * y;
            for (const auto span :
                 Unsupported(sections_[roof_], sections_[roof_ - 1], start, direction_, lateral)) {
                const auto middle = start + direction_ * (0.5 * (span.x + span.y));
                if ((owners && owners->FindIsland(middle + origin_) != island) ||
                    span.y - span.x < 1e-7) {
                    continue;
                }
                // A slender unsupported edge needs a continuous contact web along its length.
                const auto transverse = Unsupported(
                    sections_[roof_],
                    sections_[roof_ - 1],
                    direction_ * glm::dot(middle, direction_),
                    normal,
                    lateral);
                const bool continuous =
                    std::any_of(transverse.begin(), transverse.end(), [&](glm::dvec2 band) {
                        return band.x <= y && y <= band.y && band.y - band.x <= 1.5 * spacing_;
                    });
                PlanRow(start, span, lateral, continuous);
                if (error_.code_ != ErrorCode::NONE) {
                    return;
                }
            }
        }
        for (const auto tip : tips) {
            const glm::dvec2 point(tip);
            if (!CanContinue()) {
                return;
            }
            if (!Contains(sections_[roof_], point) || Contains(sections_[roof_ - 1], point) ||
                (owners && owners->FindIsland(point + origin_) != island)) {
                continue;
            }
            if (layers_[top_].top_z_ > layers_[roof_].bottom_z_ - options_.support_z_gap_ + 1e-9) {
                error_ = {
                    ErrorCode::SUPPORT_STABILITY_FAILED,
                    "No support layer fits below this mesh minimum.",
                    roof_};
                return;
            }
            if (!AddFeatureSite(point)) {
                return;
            }
        }
        if (runs_.empty()) {
            CheckIslandBirth(island, owners);
            if (error_.code_ != ErrorCode::NONE) {
                return;
            }
        }
        PlanRuns();
    }

    /**
     * @brief Detects an isolated first extrusion even when ordinary samples found no overhang.
     * @param island Current outer contour.
     * @param owners Optional owner lookup for a multi-island slice.
     */
    void CheckIslandBirth(std::size_t island, const RingIndex* owners) {
        // Material beneath a boundary point proves this is not the birth of a disconnected island.
        const auto& lower = sections_[roof_ - 1];
        for (const auto p : layers_[roof_].contours_[island].points_) {
            if (Contains(lower, p - origin_)) {
                return;
            }
        }
        std::optional<glm::dvec2> witness;
        for (const auto& path : layers_[roof_].paths_) {
            if (IsSupport(path.role_) || path.role_ == PathRole::IRONING) {
                continue;
            }
            const bool floating = VisitExtrusionSegments(
                path, false, [&](glm::dvec2 a, glm::dvec2 b, double length, double) {
                    if (!CanContinue()) {
                        return false;
                    }
                    const auto mid = a + (b - a) * 0.5;
                    if (owners && owners->FindIsland(mid) != island) {
                        return true;
                    }
                    if (!Intersect(
                             {
                                 {0.0, length}
                    },
                             ScanInside(lower, a - origin_, (b - a) / length))
                             .empty()) {
                        return false;
                    }
                    if (!witness) {
                        witness = mid - origin_;
                    }
                    return true;
                });
            if (!floating) {
                return;
            }
        }
        if (witness && !BridgedCavitySite(*witness)) {
            if (layers_[top_].top_z_ > layers_[roof_].bottom_z_ - options_.support_z_gap_ + 1e-9) {
                error_ = {
                    ErrorCode::SUPPORT_STABILITY_FAILED,
                    "No bearing layer fits below an isolated model island.",
                    roof_};
                return;
            }
            AddFeatureSite(*witness);
        }
    }

    /**
     * @brief Adds an independently detected critical site to a load-sized contact group.
     * @param point Mesh tip or sharp ridge site in local XY.
     * @return True on success or when the same site is already required.
     */
    bool AddFeatureSite(glm::dvec2 point) {
        const auto   normal  = Left(direction_);
        const double y       = glm::dot(normal, point);
        SupportRun*  nearest = nullptr;
        double       best    = spacing_ * spacing_;
        for (auto& run : runs_) {
            if (std::abs(run.offset_ - y) > spacing_) {
                continue;
            }
            for (const auto site : run.contacts_) {
                if (!CanContinue()) {
                    return false;
                }
                const auto   delta    = site - point;
                const double distance = glm::dot(delta, delta);
                if (distance <= 1e-16) {
                    return true;
                }
                if (distance < best &&
                    FitsSupportSection(sections_[roof_], {site, point, 1e-8}, 0.0, true)) {
                    best    = distance;
                    nearest = &run;
                }
            }
        }
        if (++contact_count_ > 200000) {
            error_ = {
                ErrorCode::RESOURCE_LIMIT, "Automatic support contact limit exceeded.", roof_};
            return false;
        }
        if (nearest) {
            const auto project = [&](glm::dvec2 site) { return glm::dot(site, direction_); };
            const auto pos =
                std::ranges::lower_bound(nearest->contacts_, project(point), {}, project);
            nearest->contacts_.insert(pos, point);
        } else {
            const auto pos = std::ranges::lower_bound(runs_, y, {}, &SupportRun::offset_);
            runs_.insert(pos, SupportRun{{point}, y, false});
        }
        const auto site = point + origin_;
        layers_[roof_].support_contacts_.push_back(
            {glm::dvec3(site, layers_[roof_].bottom_z_), site, top_});
        return true;
    }

    /**
     * @brief Groups consecutive nearby rows with overlapping longitudinal contact ranges.
     * @details A failed group can replay the same sites as shared webs without changing the
     * sampler.
     */
    void PlanRuns() {
        for (std::size_t first = 0; first < runs_.size();) {
            std::size_t last = first + 1;
            while (last < runs_.size()) {
                const auto&  a        = runs_[last - 1];
                const auto&  b        = runs_[last];
                const double distance = b.offset_ - a.offset_;
                if (distance <= 1e-8 || distance > 1.5 * spacing_ ||
                    glm::dot(a.contacts_.back() - b.contacts_.front(), direction_) < -1e-8 ||
                    glm::dot(b.contacts_.back() - a.contacts_.front(), direction_) < -1e-8) {
                    break;
                }
                ++last;
            }

            const auto checkpoint = tapers_.size();
            slab_axis_            = direction_;
            for (std::size_t i = first; i < last && error_.code_ == ErrorCode::NONE; ++i) {
                RouteContacts(runs_[i].contacts_, runs_[i].continuous_);
            }
            // Give the opposite edge first choice of ledges when a diagonal footing
            // from an earlier row reserved the only exit from a later one.
            if (error_.code_ == ErrorCode::SUPPORT_STABILITY_FAILED && last - first > 1 &&
                !shelves_.empty()) {
                occupancy_.Rollback(layers_);
                tapers_.resize(checkpoint);
                error_ = {};
                for (std::size_t i = last; i > first && error_.code_ == ErrorCode::NONE; --i) {
                    RouteContacts(runs_[i - 1].contacts_, runs_[i - 1].continuous_);
                }
            }
            if (error_.code_ == ErrorCode::SUPPORT_STABILITY_FAILED) {
                occupancy_.Rollback(layers_);
                tapers_.resize(checkpoint);
                error_     = {};
                slab_axis_ = Left(direction_);
                PlanBands(std::span<const SupportRun>(runs_).subspan(first, last - first));
            }
            if (error_.code_ != ErrorCode::NONE) {
                return;
            }
            occupancy_.Commit();
            first = last;
        }
    }

    /**
     * @brief Finds the least-volume partition among the tested disjoint transverse bands.
     * @param runs Adjacent rows on the same roof with a common longitudinal direction.
     */
    void PlanBands(std::span<const SupportRun> runs) {
        std::vector<Choice>      best(runs.size() + 1);
        std::vector<std::size_t> previous(best.size());
        best.front().volume_ = 0.0;
        capacity_limited_    = false;
        for (std::size_t begin = 0; begin < runs.size() && CanContinue(); ++begin) {
            if (!std::isfinite(best[begin].volume_)) {
                continue;
            }
            std::vector<glm::dvec2> contacts;
            for (std::size_t end = begin + 1; end <= runs.size() && CanContinue(); ++end) {
                const auto& row = runs[end - 1].contacts_;
                contacts.insert(contacts.end(), row.begin(), row.end());
                const glm::dvec2 slab{
                    begin ? 0.5 * (runs[begin - 1].offset_ + runs[begin].offset_)
                          : -std::numeric_limits<double>::infinity(),
                    end < runs.size() ? 0.5 * (runs[end - 1].offset_ + runs[end].offset_)
                                      : std::numeric_limits<double>::infinity()};
                Choice candidate;
                auto   route = MakeRoute(contacts);
                // Further rows can only increase the required width of this continuous band.
                if (route.transverse_span_ > route.MaximumThickness(options_) + 1e-9) {
                    break;
                }
                for (auto it = shelves_.rbegin(); it != shelves_.rend(); ++it) {
                    if (!CanContinue()) {
                        return;
                    }
                    if (*it <= top_) {
                        route.bottom_ = *it;
                        FitBandBase(route, contacts, slab, best[begin], candidate);
                    }
                }
                route.bottom_ = 0;
                FitBandBase(route, contacts, slab, best[begin], candidate);
                if (error_.code_ != ErrorCode::NONE) {
                    return;
                }
                if (candidate.Improves(best[end])) {
                    best[end]     = candidate;
                    previous[end] = begin;
                }
            }
        }
        if (error_.code_ != ErrorCode::NONE) {
            return;
        }
        if (!std::isfinite(best.back().volume_)) {
            error_ =
                capacity_limited_
                    ? SliceError{ErrorCode::RESOURCE_LIMIT, "Automatic support path limit exceeded.", top_}
                    : SliceError{
                          ErrorCode::SUPPORT_STABILITY_FAILED,
                          "No admissible support route covers the requested contacts.",
                          roof_};
            return;
        }
        for (std::size_t end = runs.size(); end && error_.code_ == ErrorCode::NONE;
             end             = previous[end]) {
            Emit(best[end].route_);
        }
    }

    /**
     * @brief Verifies every depositing stroke across a sealed opening before substituting bridges.
     * @details One unanchored or overlong crossing disqualifies the entire cavity on this roof.
     */
    void IndexCavityBridges() {
        const auto& lower = layers_[roof_ - 1];
        cavity_beads_.assign(lower.contours_.size(), {});
        std::vector<bool> invalid(lower.contours_.size());
        for (const auto& path : layers_[roof_].paths_) {
            if (IsSupport(path.role_) || path.role_ == PathRole::IRONING) {
                continue;
            }
            const bool complete = VisitExtrusionSegments(
                path, false, [&](glm::dvec2 from, glm::dvec2 to, double length, double width) {
                    if (!CanContinue()) {
                        return false;
                    }
                    const auto a = from - origin_, unit = (to - from) / length;
                    const auto backing = Intersect(
                        {
                            {0, length}
                    },
                        ScanInside(sections_[roof_ - 1], a, unit));
                    for (const auto gap : Subtract(
                             {
                                 {0, length}
                    },
                             backing)) {
                        if (gap.y - gap.x < 1e-8) {
                            continue;
                        }
                        const auto ring =
                            cavity_rings_->FindContaining(from + unit * (0.5 * (gap.x + gap.y)));
                        if (ring == kNoContour || !lower.contours_[ring].sealed_void_ ||
                            invalid[ring]) {
                            continue;
                        }
                        const auto   left = from + unit * gap.x, right = from + unit * gap.y;
                        const double overlap = std::max(width, options_.bridge_anchor_mm_);
                        if (path.role_ != PathRole::BRIDGE ||
                            gap.y - gap.x > options_.cavity_bridge_span_mm_ + 1e-8 ||
                            gap.x + 1e-8 < overlap || length - gap.y + 1e-8 < overlap ||
                            !HasDepositedFooting(
                                lower, left - unit * overlap, left - unit * (width * 0.5)) ||
                            !HasDepositedFooting(
                                lower, right + unit * (width * 0.5), right + unit * overlap)) {
                            invalid[ring] = true;
                        } else {
                            cavity_beads_[ring].push_back(
                                {left - origin_, right - origin_, width * 0.5});
                        }
                    }
                    return true;
                });
            if (!complete) {
                return;
            }
        }
        for (std::size_t i = 0; i < invalid.size(); ++i) {
            if (invalid[i]) {
                cavity_beads_[i].clear();
            }
        }
    }

    /**
     * @brief Tests whether a roof site's actual bridge bead belongs to a fully qualified opening.
     * @param sample Proposed roof contact in local XY.
     * @return True for a covered site in a sealed opening with verified bridges and anchors.
     */
    bool BridgedCavitySite(glm::dvec2 sample) {
        if (!cavity_rings_) {
            return false;
        }
        const auto ring = cavity_rings_->FindContaining(sample + origin_);
        if (ring == kNoContour) {
            return false;
        }
        for (const auto& bead : cavity_beads_[ring]) {
            if (!CanContinue()) {
                return false;
            }
            if (PointDistanceSquared(sample, bead.a_, bead.b_) <= bead.radius_ * bead.radius_) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Samples an unsupported interval and applies individually requested contact moves.
     * @param start Row datum in local coordinates.
     * @param span Unsupported longitudinal interval.
     * @param lateral Clearance from already-supported material on the preceding layer.
     * @param continuous Whether all contacts must share an uninterrupted roof web.
     */
    void PlanRow(glm::dvec2 start, glm::dvec2 span, double lateral, bool continuous) {
        const auto count = static_cast<std::size_t>(
            std::max(1.0, std::ceil((span.y - span.x) / spacing_ - 1e-12)));
        if (count > 200000 - contact_count_) {
            error_ = {
                ErrorCode::RESOURCE_LIMIT, "Automatic support contact limit exceeded.", roof_};
            return;
        }
        contact_count_ += count;
        std::vector<glm::dvec2> contacts;
        contacts.reserve(count);
        const double cell = (span.y - span.x) / count;
        for (std::size_t i = 0; i < count; ++i) {
            const auto       sample = start + direction_ * (span.x + (i + 0.5) * cell);
            const glm::dvec3 key(sample + origin_, layers_[roof_].bottom_z_);
            if (!edits_.contains(Key(key)) &&
                (BridgedCavitySite(sample) ||
                 (sloping_ &&
                  (surface_.Samples(sample, roof_, spacing_, sections_, layers_, stop_) ||
                   ModelBacksSlope(sample))))) {
                if (!contacts.empty()) {
                    runs_.push_back(
                        {std::move(contacts), glm::dot(start, Left(direction_)), continuous});
                    contacts.clear();
                }
                continue;
            }
            if (layers_[top_].top_z_ > layers_[roof_].bottom_z_ - options_.support_z_gap_ + 1e-9) {
                error_ = {
                    ErrorCode::SUPPORT_STABILITY_FAILED,
                    "No printable support layer fits below this overhang at the requested Z gap.",
                    roof_};
                return;
            }
            auto point = sample;
            if (auto edit = edits_.find(Key(key)); edit != edits_.end()) {
                point = edit->second - origin_;
                const SupportFootprint move{sample, point, 1e-8};
                if (glm::length(point - sample) >= 0.5 * cell ||
                    !FitsSupportSection(sections_[roof_], move, 0.0, true) ||
                    !FitsSupportSection(sections_[roof_ - 1], move, lateral, false)) {
                    error_ = {
                        ErrorCode::INVALID_OPTIONS,
                        "Edited support contact leaves its unsupported sampling cell.",
                        roof_};
                    return;
                }
                edits_.erase(edit);
            }
            if (sloping_) {
                surface_.Add(point, roof_, spacing_);
            }
            contacts.push_back(point);
            layers_[roof_].support_contacts_.push_back({key, point + origin_, top_});
        }

        if (!contacts.empty()) {
            runs_.push_back({std::move(contacts), glm::dot(start, Left(direction_)), continuous});
        }
    }

    /**
     * @brief Tests a slope toe inside the support exclusion gap against an actual model wall.
     * @param sample Proposed site in local XY.
     * @return True when the adjacent, already-printed part anchors this sub-bead extension.
     */
    bool ModelBacksSlope(glm::dvec2 sample) const {
        const double reach    = std::min(options_.support_xy_gap_, 0.75 * options_.line_width_);
        const auto&  model    = sections_[top_];
        bool         anchored = false;
        VisitEdges(
            model,
            [&](const Bounds& box) {
                return !anchored && glm::all(glm::lessThanEqual(sample - reach, box[1])) &&
                       glm::all(glm::lessThanEqual(box[0], sample + reach));
            },
            [&](const Edge& edge) {
                const auto   run = edge.b_ - edge.a_;
                const double t =
                    std::clamp(glm::dot(sample - edge.a_, run) / glm::dot(run, run), 0.0, 1.0);
                const auto near = edge.a_ + run * t;
                if (anchored || glm::length(sample - near) > reach) {
                    return;
                }
                const auto normal = Left(glm::normalize(run));
                const auto anchor = near + normal * (0.25 * options_.line_width_);
                for (std::size_t i = top_ + 1; i < roof_; ++i) {
                    if (!Contains(sections_[i], anchor)) {
                        return;
                    }
                }
                anchored =
                    FitsSupportSection(sections_[roof_], {anchor, sample, 1e-8}, 0.0, true) &&
                    HasDepositedFooting(
                        layers_[top_],
                        origin_ + anchor,
                        origin_ + anchor + normal * (0.05 * options_.line_width_));
            });
        return anchored;
    }

    /**
     * @brief Optimizes one uninterrupted run of required roof sites.
     * @param contacts Retained physical contact locations in local XY.
     * @param continuous Require a continuous bearing line along a narrow edge.
     */
    void RouteContacts(std::span<const glm::dvec2> contacts, bool continuous) {
        const auto count = contacts.size();

        // Shortest path on the ordered contacts. Adjacent groups own disjoint longitudinal
        // slabs, so their individually qualified routes can be combined without overlap.
        std::vector<Choice> best(count + 1);
        best[0].volume_   = 0.0;
        capacity_limited_ = false;
        for (std::size_t begin = 0; begin < count && CanContinue(); ++begin) {
            if (!std::isfinite(best[begin].volume_)) {
                continue;
            }
            const auto evaluate = [&](std::size_t end) {
                glm::dvec2 slab(
                    -std::numeric_limits<double>::infinity(),
                    std::numeric_limits<double>::infinity());
                if (begin) {
                    slab.x = 0.5 * glm::dot(contacts[begin - 1] + contacts[begin], direction_);
                }
                if (end < count) {
                    slab.y = 0.5 * glm::dot(contacts[end - 1] + contacts[end], direction_);
                }
                Select(
                    contacts.subspan(begin, end - begin), slab, continuous, best[begin], best[end]);
            };
            if (continuous) {
                evaluate(count);
                break;
            }
            const auto last = std::min(begin + kMaxForkTips, count);
            for (std::size_t end = begin + 1; end <= last; ++end) {
                evaluate(end);
                if (error_.code_ != ErrorCode::NONE) {
                    return;
                }
            }
            if (begin == 0 && last < count) {
                evaluate(count);
            }
        }
        if (error_.code_ != ErrorCode::NONE) {
            return;
        }
        if (!std::isfinite(best.back().volume_)) {
            error_ =
                capacity_limited_
                    ? SliceError{ErrorCode::RESOURCE_LIMIT, "Automatic support path limit exceeded.", top_}
                    : SliceError{
                          ErrorCode::SUPPORT_STABILITY_FAILED,
                          "No admissible support route covers the requested contacts.",
                          roof_};
            return;
        }

        std::vector<std::size_t> chosen;
        for (std::size_t end = count; end; end -= best[end].route_.contacts_) {
            chosen.push_back(end);
        }
        for (auto it = chosen.rbegin(); it != chosen.rend(); ++it) {
            Emit(best[*it].route_);
            if (error_.code_ != ErrorCode::NONE) {
                return;
            }
        }
    }

    /**
     * @brief Measures the longitudinal and transverse extent of the immutable contact set.
     * @param contacts Nonempty group in local coordinates.
     * @return Route with an upright centroid, interface ceiling, and process pitch.
     */
    SupportRoute MakeRoute(std::span<const glm::dvec2> contacts) const {
        SupportRoute route;
        route.top_                 = top_;
        route.contacts_            = contacts.size();
        route.direction_           = direction_;
        route.pitch_               = pitch_;
        route.slope_               = slope_;
        const auto interfaceLayers = std::max<std::size_t>(1, options_.support_interface_layers_);
        route.interface_z_         = layers_[top_ + 1 - std::min(top_ + 1, interfaceLayers)].top_z_;
        const auto normal          = Left(direction_);
        const auto project         = [&](glm::dvec2 point) {
            return glm::dvec2(glm::dot(point, direction_), glm::dot(point, normal));
        };
        auto low = project(contacts.front()), high = low;
        for (const auto point : contacts) {
            const auto local = project(point);
            low              = glm::min(low, local);
            high             = glm::max(high, local);
        }
        const auto mid         = 0.5 * (low + high);
        route.center_          = direction_ * mid.x + normal * mid.y;
        route.span_            = high.x - low.x;
        route.transverse_span_ = high.y - low.y;
        return route;
    }

    /**
     * @brief Evaluates a proposed route at its maximum and gentler printable branch angles.
     * @param route Shape and footing to evaluate.
     * @param contacts Required sites.
     * @param slab Reserved interval along the current partition axis.
     * @param prefix Cost of preceding groups.
     * @param best Best qualifying combination for this endpoint.
     * @return True when the route passes or exceeds an existing solution's volume.
     */
    bool TrySlopes(
        SupportRoute                route,
        std::span<const glm::dvec2> contacts,
        glm::dvec2                  slab,
        const Choice&               prefix,
        Choice&                     best) {
        bool feasible = Evaluate(route, contacts, slab, prefix, best);
        if (contacts.size() > 1 &&
            (route.form_ == SupportForm::TREE || route.form_ == SupportForm::FAN)) {
            route.slope_ *= 0.5;
            feasible |= Evaluate(route, contacts, slab, prefix, best);
        }
        return feasible;
    }

    /**
     * @brief Fits a continuous web to one or more rows by moving its body under the fixed sites.
     * @param route Measured contact group with its candidate base layer already selected.
     * @param contacts Required sites of all participating rows.
     * @param slab Permitted transverse interval for the complete structure.
     * @param prefix Cost of preceding bands.
     * @param best Best qualifying combination for this endpoint.
     */
    void FitBandBase(
        SupportRoute                route,
        std::span<const glm::dvec2> contacts,
        glm::dvec2                  slab,
        const Choice&               prefix,
        Choice&                     best) {
        const auto form = contacts.size() == 1 ? SupportForm::TREE : SupportForm::FAN;
        route.form_     = form;
        if (!route.Size(options_, layers_)) {
            route.form_ = SupportForm::RIB;
            if (!route.Size(options_, layers_)) {
                return;
            }
        }
        // Shift the head along its stroke or across its bonded lanes. The contact checker
        // verifies all requested sites against the actual beads after each load-aware sizing.
        const auto   center = route.center_;
        const auto   normal = Left(direction_);
        const double along  = 0.5 * std::max(1.5, static_cast<double>(route.lanes_)) * pitch_;
        const double across = std::max(
            0.0,
            0.5 * ((route.lanes_ - 1) * pitch_ - route.transverse_span_) +
                0.4 * route.Width(layers_[top_]));
        const double reach = slope_ * (layers_[top_].top_z_ - layers_[route.bottom_].top_z_);
        for (const double y : {0.0, -0.5, 0.5, -1.0, 1.0}) {
            if (y != 0.0 && across == 0.0) {
                continue;
            }
            for (const double x : {0.0, 0.5, -0.5, 1.0, -1.0}) {
                if (!CanContinue()) {
                    return;
                }
                route.head_offset_ = direction_ * (x * along) + normal * (y * across);
                route.center_      = center + route.head_offset_;
                route.base_shift_  = {0.0, 0.0};
                route.form_        = form;
                bool upright       = TrySlopes(route, contacts, slab, prefix, best);
                if (contacts.size() > 1) {
                    route.form_ = SupportForm::RIB;
                    upright |= Evaluate(route, contacts, slab, prefix, best);
                }
                if (route.bottom_) {
                    ModelFootings(route, route.bottom_, contacts, slab, prefix, best);
                } else if (!upright) {
                    // An intermediate shelf can obstruct an upright base even with a clear roof.
                    route.form_ = contacts.size() == 1 ? SupportForm::GUSSET : SupportForm::FAN;
                    for (const double distance : {pitch_, spacing_, 2.0 * spacing_, reach}) {
                        if (distance > 0.0 && distance <= reach) {
                            for (const auto axis : {normal, -normal, direction_, -direction_}) {
                                route.base_shift_ = axis * distance;
                                TrySlopes(route, contacts, slab, prefix, best);
                            }
                        }
                    }
                }
            }
        }
    }

    /**
     * @brief Evaluates compatible geometries and build-plate or model footings for one group.
     * @param contacts Ordered local roof contacts in this group.
     * @param slab Collision-free partition interval along the row.
     * @param continuous Whether the gap between contacts must also be covered.
     * @param prefix Accepted cost of earlier contacts.
     * @param best Lowest cost for this prefix endpoint so far.
     */
    void Select(
        std::span<const glm::dvec2> contacts,
        glm::dvec2                  slab,
        bool                        continuous,
        const Choice&               prefix,
        Choice&                     best) {
        SupportRoute route   = MakeRoute(contacts);
        const auto   normal  = Left(direction_);
        const auto   attempt = [&](SupportForm form, std::size_t base, glm::dvec2 shift) {
            route.form_       = form;
            route.bottom_     = base;
            route.base_shift_ = shift;
            route.slope_      = slope_;
            return TrySlopes(route, contacts, slab, prefix, best);
        };
        const auto straight = [&](std::size_t base) {
            bool feasible = false;
            if ((!continuous || contacts.size() == 1) && contacts.size() <= kMaxForkTips) {
                feasible = attempt(SupportForm::TREE, base, {0, 0});
            }
            if (contacts.size() > 1) {
                feasible |= attempt(SupportForm::RIB, base, {0, 0});
                feasible |= attempt(SupportForm::FAN, base, {0, 0});
            }
            return feasible;
        };

        // Try nearby model surfaces first. Their shorter load paths often use less material.
        for (auto it = shelves_.rbegin(); it != shelves_.rend(); ++it) {
            const auto base = *it;
            if (!CanContinue()) {
                return;
            }
            if (base > top_) {
                continue;
            }
            if (Contains(sections_[base - 1], route.center_)) {
                straight(base);
            }
            if (contacts.size() == 1 || continuous) {
                ModelFootings(route, base, contacts, slab, prefix, best);
            }
        }
        if (straight(0) || error_.code_ != ErrorCode::NONE) {
            return;
        }
        /*
         * Near a bridge pier the length of a single stroke may violate the
         * clearance even though its width fits. Keep the sampled contact and
         * slab fixed and validate the perpendicular stroke on every layer.
         */
        if (!sloping_ && contacts.size() == 1) {
            route.direction_ = normal;
            const bool fits = straight(0);
            route.direction_ = direction_;
            if (fits || error_.code_ != ErrorCode::NONE) {
                return;
            }
        }
        if (sloping_) {
            // A roof site near an inclined face can bear on the side of a printable head.
            // Retain the original site and account for this eccentricity in mechanical sizing.
            const auto center    = route.center_;
            const auto shiftHead = [&](glm::dvec2 offset) {
                route.head_offset_ = offset;
                route.center_      = center + offset;
                return straight(0);
            };
            bool shifted = false;
            for (const double scale : {0.24, -0.24, 0.48, -0.48, 0.72, -0.72, 0.96, -0.96}) {
                shifted |= shiftHead(normal * (scale * options_.line_width_));
                shifted |= shiftHead(direction_ * (2.0 * scale * options_.line_width_));
            }
            route.center_      = center;
            route.head_offset_ = {0, 0};
            if (contacts.size() == 1 && !shifted) {
                route.direction_ = normal;
                shifted          = straight(0);
                for (const double scale : {-0.24, 0.24, -0.48, 0.48, -0.72, 0.72, -0.9, 0.9}) {
                    shifted |= shiftHead(direction_ * (scale * options_.line_width_));
                }
                route.direction_   = direction_;
                route.center_      = center;
                route.head_offset_ = {0, 0};
            }
            if (shifted) {
                return;
            }
        }
        if (!continuous && contacts.size() != 1) {
            return;
        }

        // A tilted bed foot can escape an intervening model when the vertical route is blocked.
        const double reach = slope_ * (layers_[top_].top_z_ - layers_.front().top_z_);
        for (const double distance :
             {std::min(reach, options_.line_width_), std::min(reach, spacing_), reach}) {
            if (distance > 1e-8) {
                for (const glm::dvec2 direction : {
                         glm::dvec2{          1,           0},
                         {         -1,           0},
                         {          0,           1},
                         {          0,          -1},
                         { 0.70710678,  0.70710678},
                         {-0.70710678,  0.70710678},
                         { 0.70710678, -0.70710678},
                         {-0.70710678, -0.70710678}
                }) {
                    attempt(
                        contacts.size() == 1 ? SupportForm::GUSSET : SupportForm::FAN,
                        0,
                        (direction_ * direction.x + normal * direction.y) * distance);
                }
            }
        }
    }

    /**
     * @brief Finds nearby model ledges using inward offsets of their actual boundary edges.
     * @param route Discrete-contact or continuous-web route template.
     * @param base First layer deposited above the shelf.
     * @param contacts Requested sites.
     * @param slab Assigned longitudinal interval.
     * @param prefix Accumulated partition cost.
     * @param best Best admissible alternative.
     */
    void ModelFootings(
        SupportRoute                route,
        std::size_t                 base,
        std::span<const glm::dvec2> contacts,
        glm::dvec2                  slab,
        const Choice&               prefix,
        Choice&                     best) {
        const double reach = slope_ * (layers_[top_].top_z_ - layers_[base].top_z_);
        if (reach <= 0.0) {
            return;
        }
        route.form_       = contacts.size() == 1 ? SupportForm::GUSSET : SupportForm::FAN;
        route.slope_      = slope_;
        route.bottom_     = base;
        route.base_shift_ = {0, 0};
        if (!route.Size(options_, layers_)) {
            return;
        }
        const auto                                 center = route.center_;
        std::array<SupportFootprint, kMaxForkTips> caps;
        (void)route.Sections(layers_, base, caps);
        const auto& shelf = sections_[base - 1];
        VisitEdges(
            shelf,
            [&](const Bounds& box) {
                return error_.code_ == ErrorCode::NONE &&
                       glm::all(glm::lessThanEqual(center - reach, box[1])) &&
                       glm::all(glm::lessThanEqual(box[0], center + reach));
            },
            [&](const Edge& edge) {
                if (!CanContinue()) {
                    return;
                }
                const auto run = edge.b_ - edge.a_;
                const auto nearest =
                    edge.a_ +
                    run *
                        std::clamp(glm::dot(center - edge.a_, run) / glm::dot(run, run), 0.0, 1.0);
                const auto   normal = Left(glm::normalize(run));
                const double inset  = caps[0].radius_ +
                                     0.5 * std::abs(glm::dot(caps[0].b_ - caps[0].a_, normal)) +
                                     0.05 * options_.line_width_;
                for (const double margin : {inset, 2.0 * inset}) {
                    const auto foot   = nearest + normal * margin;
                    route.base_shift_ = foot - center;
                    if (glm::length(route.base_shift_) <= reach && Contains(shelf, foot)) {
                        Evaluate(route, contacts, slab, prefix, best);
                    }
                }
            });
    }

    /**
     * @brief Checks actual contacts, layer envelopes, root anchoring, volume and output budgets.
     * @param route Candidate route.
     * @param contacts Required roof sites.
     * @param slab Space reserved for this contact group.
     * @param prefix Cost before this route.
     * @param best Best admissible route so far.
     * @return True for a feasible route or one pruned only on cost.
     */
    bool Evaluate(
        SupportRoute                route,
        std::span<const glm::dvec2> contacts,
        glm::dvec2                  slab,
        const Choice&               prefix,
        Choice&                     best) {
        if (!CanContinue() || !route.Size(options_, layers_)) {
            return false;
        }
        std::array<SupportFootprint, kMaxForkTips> caps;
        const auto                                 head      = route.Sections(layers_, top_, caps);
        const double                               headWidth = route.Width(layers_[top_]);
        for (const auto point : contacts) {
            if (!CanContinue()) {
                return false;
            }
            bool covered = false;
            for (std::size_t j = 0; j < head && !covered; ++j) {
                for (std::size_t lane = 0; lane < route.lanes_ && !covered; ++lane) {
                    const auto bead = route.Bead(caps[j], lane, headWidth);
                    covered         = PointDistanceSquared(point, bead.a_, bead.b_) <=
                              bead.radius_ * bead.radius_;
                }
            }
            if (!covered) {
                return false;
            }
        }
        double      volume  = prefix.volume_;
        std::size_t strokes = prefix.strokes_;
        for (std::size_t i = route.top_ + 1; i-- > route.bottom_;) {
            if (!CanContinue()) {
                return false;
            }
            const auto n = route.Sections(layers_, i, caps);
            if (layers_[i].paths_.size() + n * route.lanes_ > options_.max_paths_per_layer_) {
                capacity_limited_ = true;
                return false;
            }
            const double height = layers_[i].top_z_ - layers_[i].bottom_z_;
            for (std::size_t j = 0; j < n; ++j) {
                const auto& cap = caps[j];
                for (std::size_t lane = 0; lane < route.lanes_; ++lane) {
                    const auto   bead = route.Bead(cap, lane, route.Width(layers_[i]));
                    const double a    = glm::dot(bead.a_, slab_axis_),
                                 b    = glm::dot(bead.b_, slab_axis_);
                    if (std::min(a, b) - bead.radius_ < slab.x ||
                        std::max(a, b) + bead.radius_ > slab.y ||
                        !FitsSupportSection(sections_[i], bead, options_.support_xy_gap_, false) ||
                        occupancy_.Overlaps(i, bead)) {
                        return false;
                    }
                    if (i == route.bottom_ && i &&
                        (!FitsSupportSection(sections_[i - 1], bead, 0.0, true) ||
                         !HasDepositedFooting(
                             layers_[i - 1], bead.a_ + origin_, bead.b_ + origin_))) {
                        return false;
                    }
                    if (i == top_) {
                        for (std::size_t gap = i + 1; gap < roof_; ++gap) {
                            if (!FitsSupportSection(sections_[gap], bead, 0.0, false)) {
                                return false;
                            }
                        }
                    }
                }
                volume +=
                    glm::dot(cap.b_ - cap.a_, route.direction_) * route.lanes_ * pitch_ * height;
            }
            strokes += n * route.lanes_;
            if (volume > best.volume_ + 1e-9) {
                return true;
            }
        }
        const Choice candidate{
            volume, std::min(prefix.stability_margin_, route.stability_margin_), strokes, route};
        if (candidate.Improves(best)) {
            best = candidate;
        }
        return true;
    }

    /**
     * @brief Appends only the chosen geometry and reserves it for subsequent regions.
     * @param route Size-checked and collision-checked route.
     */
    void Emit(const SupportRoute& route) {
        auto        compact   = route;
        const auto* mechanics = options_.ActiveSupportMechanics();
        const bool  compare   = mechanics && mechanics->web_sizing_ == SupportWebSizing::BALANCED &&
                             compact.Size(options_, layers_, true) &&
                             compact.core_length_ < route.core_length_;
        std::array<SupportFootprint, kMaxForkTips> narrower;
        std::array<SupportFootprint, kMaxForkTips> caps;
        for (std::size_t i = route.bottom_; i <= route.top_; ++i) {
            if (!CanContinue()) {
                return;
            }
            const auto n = route.Sections(layers_, i, caps);
            // Forks begin narrowing only after all tips have merged into one connected stroke.
            const bool shrinks = compare && compact.Sections(layers_, i, narrower) == n;
            auto&      layer   = layers_[i];
            if (layer.paths_.size() + n * route.lanes_ > options_.max_paths_per_layer_) {
                error_ = {ErrorCode::RESOURCE_LIMIT, "Automatic support path limit exceeded.", i};
                return;
            }
            const auto role = options_.support_interface_layers_ &&
                                      route.top_ - i < options_.support_interface_layers_
                                  ? PathRole::SUPPORT_INTERFACE
                                  : PathRole::SUPPORT;
            for (std::size_t j = 0; j < n; ++j) {
                for (std::size_t lane = 0; lane < route.lanes_; ++lane) {
                    const auto bead = route.Bead(caps[j], lane, route.Width(layer));
                    occupancy_.Add(i, bead);
                    Toolpath path{
                        {bead.a_ + origin_, bead.b_ + origin_},
                        role, route.Width(layer), false
                    };
                    if (lane % 2) {
                        std::swap(path.points_[0], path.points_[1]);
                    }
                    if (shrinks && glm::dot(
                                       caps[j].b_ - caps[j].a_ - (narrower[j].b_ - narrower[j].a_),
                                       route.direction_) > 1e-8) {
                        const auto alternate = route.Bead(narrower[j], lane, route.Width(layer));
                        const auto start     = lane % 2 ? alternate.b_ : alternate.a_;
                        const auto end       = lane % 2 ? alternate.a_ : alternate.b_;
                        tapers_.push_back({i, layer.paths_.size(), start + origin_, end + origin_});
                    }
                    path.support_form_ = route.form_;
                    layer.paths_.push_back(std::move(path));
                }
            }
        }
    }

    /**
     * @brief Borrowed section geometry, coordinate translation, settings, and destination.
     */
    std::span<const EdgeIndex> sections_;
    glm::dvec2                 origin_;
    const SliceOptions&        options_;
    StopToken                  stop_;
    std::vector<Layer>&        layers_;
    /**
     * @brief Spatial reservations and candidate model landing layers discovered so far.
     */
    SupportOccupancy         occupancy_;
    SurfaceContacts          surface_;
    std::vector<std::size_t> shelves_;
    /**
     * @brief Narrower alternatives for committed or pending strokes, rolled back with their region.
     */
    std::vector<SupportTaper> tapers_;
    /**
     * @brief Unconsumed contact edits in original sampling coordinates.
     */
    std::map<std::array<double, 3>, glm::dvec2> edits_;
    /**
     * @brief Process pitch, permitted lateral slope and contact sampling pitch in millimeters.
     */
    double pitch_, slope_, spacing_;
    /**
     * @brief Current roof, its support ceiling, longitudinal axis, and work counters.
     */
    std::size_t roof_ = 0, top_ = 0, contact_count_ = 0, work_ = 0;
    glm::dvec2  direction_{1.0, 0.0};
    /**
     * @brief Axis of the disjoint partitions, longitudinal for individual rows and transverse for
     * bands.
     */
    glm::dvec2 slab_axis_{1.0, 0.0};
    /**
     * @brief Required sites on the current island, kept for joint routing after a conflict.
     */
    std::vector<SupportRun> runs_;
    /**
     * @brief Enclosing lower rings when calibrated bridging is enabled on a sealed cavity.
     */
    std::optional<RingIndex> cavity_rings_;
    /**
     * @brief Qualified bridge sweeps indexed by the enclosed air region they cross.
     */
    std::vector<std::vector<SupportFootprint>> cavity_beads_;
    /**
     * @brief Records resource exhaustion separately from absence of a stable route.
     */
    bool       capacity_limited_ = false;
    bool       sloping_          = false;
    SliceError error_{};
};

}

/**
 * @brief Selects support forms for the unsupported regions of this mesh.
 * @param sections Layer edge hierarchies.
 * @param origin Translation to original XY coordinates.
 * @param options Sampling, load, and placement settings.
 * @param stop Cancellation token.
 * @param layers Destination for contacts and deposited support paths.
 * @param timing Machine settings for checking the full and tapered alternatives.
 * @param tips Elevated point minima and hanging ridge samples from the original welded mesh, in
 * local coordinates.
 * @return Failure or NONE.
 */
SliceError BuildAutoSupports(
    std::span<const EdgeIndex>  sections,
    glm::dvec2                  origin,
    const SliceOptions&         options,
    StopToken                   stop,
    std::vector<Layer>&         layers,
    std::span<const glm::dvec3> tips,
    const SupportTiming&        timing) {
    if (layers.size() < 2 || options.support_density_ == 0.0) {
        return options.support_contact_edits_.empty()
                   ? SliceError{}
                   : SliceError{
                         ErrorCode::INVALID_OPTIONS,
                         "No automatic contacts exist for these edits."};
    }
    return Planner(sections, origin, options, stop, layers).Run(tips, timing);
}
}
