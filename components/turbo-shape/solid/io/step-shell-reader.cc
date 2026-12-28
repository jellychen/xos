/**
 * @file step-shell-reader.cc
 * @brief Reconstructs planar, spline and round solids with shared STEP edges.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "step-contact.h"
#include "step-rim.h"
#include "step-sheet.h"
#include "step-space.h"

#include "solid/runtime/work-scope.h"
#include "solid/surface/cylinder.h"

#include <algorithm>
#include <array>
#include <limits>
#include <numbers>
#include <unordered_set>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using EdgeTable   = std::unordered_map<unsigned, const CurveEdge*>;
using Ring        = std::vector<std::uint32_t>;
using Identifiers = std::unordered_set<unsigned>;
using View        = std::string_view;

/**
 * @brief Reads only the explicit members of a geometric set, excluding B-rep support records.
 * @param model Indexed STEP document.
 * @param id Set in a three-dimensional product representation.
 * @param scale Representation length factor in millimeters.
 * @param used Shared record ownership check.
 * @param budget Remaining spline control budget.
 * @param result Transactional import destination.
 * @return Failure if any member cannot be preserved.
 */
ReadStatus ReadSet(
    const StepModel& model,
    unsigned         id,
    double           scale,
    Identifiers&     used,
    std::size_t&     budget,
    Geometry&        result) {
    const auto row = model.Get(id);
    StepCursor fields(row.fields_);
    View       items;
    if (!fields.Label() || !fields.Group(items) || !fields.Done()) {
        return ReadStatus::INVALID;
    }
    StepCursor list(items);
    StepSpace  space(model, scale);
    do {
        if (WorkScope::Cancelled()) {
            return ReadStatus::CANCELLED;
        }
        unsigned member;
        if (!list.Reference(member) || !used.insert(member).second) {
            return ReadStatus::INVALID;
        }
        const auto entity = model.Get(member);
        View       args;
        const bool axial =
            entity.type_ == "SPHERICAL_SURFACE" || entity.type_ == "TOROIDAL_SURFACE";
        const bool surface = axial || entity.Part("B_SPLINE_SURFACE_WITH_KNOTS", args);
        if (surface && row.type_ == "GEOMETRIC_CURVE_SET") {
            return ReadStatus::INVALID;
        }
        if (axial) {
            StepCursor input(entity.fields_);
            unsigned   placement;
            glm::dmat4 matrix;
            AxialForm  form{};
            form.kind_ = entity.type_ == "TOROIDAL_SURFACE" ? AxialKind::TORUS : AxialKind::SPHERE;
            if (!input.Label() || !input.Reference(placement) ||
                model.Get(placement).type_ != "AXIS2_PLACEMENT_3D" ||
                !space.Frame(placement, matrix) || !input.Take(",") ||
                !Number(input.Next(), form.radius_) ||
                (form.kind_ == AxialKind::TORUS &&
                 (!input.Take(",") || !Number(input.Next(), form.end_radius_))) ||
                !input.Done()) {
                return ReadStatus::INVALID;
            }
            form.origin_ = glm::dvec3(matrix[3]);
            form.x_      = glm::dvec3(matrix[0]);
            form.z_      = glm::dvec3(matrix[2]);
            form.radius_ *= scale;
            form.end_radius_ *= scale;
            auto patch = Surface::Axial(form);
            if (!patch) {
                return ReadStatus::INVALID;
            }
            result.surfaces_.push_back(std::move(patch));
        } else {
            if (!surface && !entity.Part("B_SPLINE_CURVE_WITH_KNOTS", args)) {
                return ReadStatus::UNSUPPORTED;
            }
            if (!space.SplineEntity(member, surface, budget, result)) {
                return ReadStatus::INVALID;
            }
        }
    } while (list.Take(","));
    return list.Done() ? ReadStatus::SUCCESS : ReadStatus::INVALID;
}

/**
 * @brief Shared STEP edge with native endpoints and the surfaces using it.
 */
struct EdgeRecord {
    /**
     * @brief Dense start and end vertices, supporting curve and parameter orientation.
     */
    unsigned start_, end_, curve_;
    bool     same_;
    /**
     * @brief Exactly two incident surfaces are required before publication.
     */
    glm::uvec2 supports_{};

    /**
     * @brief Extra vertex and edge IDs when one closed rim is split into two uses.
     */
    unsigned opposite_ = 0, other_ = 0;
};

/**
 * @brief Builds one body while preserving explicit vertex and edge identities.
 */
class ShellReader {
public:

    /**
     * @brief Opens a private shell candidate.
     * @param model Exchange table.
     * @param scale Millimeters per length unit.
     * @param angle Radians per native angle.
     * @param used Topology records already consumed anywhere in this document.
     * @param budget Remaining spline controls for all roots.
     */
    ShellReader(
        const StepModel& model,
        double           scale,
        double           angle,
        Identifiers&     used,
        std::size_t&     budget)
        : model_(model), space_(model, scale, angle), used_(used), budget_(budget) {
    }

    /**
     * @brief Traverses one closed shell and validates its boundary before publication.
     * @param id Body root.
     * @param bodies Complete earlier solids in a private document.
     * @return Diagnostic for this root.
     */
    ReadStatus Read(unsigned id, std::vector<Body>& bodies) {
        const auto root    = model_.Get(id);
        const bool faceted = root.type_ == "FACETED_BREP";
        StepCursor fields(root.fields_);
        unsigned   shell;
        if (!fields.Label() || !fields.Reference(shell) || !fields.Done() ||
            !used_.insert(shell).second) {
            return ReadStatus::INVALID;
        }
        bool flip = false;
        if (model_.Get(shell).type_ == "ORIENTED_CLOSED_SHELL" && !Oriented(shell, flip)) {
            return ReadStatus::INVALID;
        }
        auto closed = model_.Args(shell, "CLOSED_SHELL");
        View ids;
        if (!closed.Label() || !closed.Group(ids) || !closed.Done()) {
            return ReadStatus::INVALID;
        }
        if (!faceted && !flip && !model_.Patches().empty()) {
            const auto status = ReadStepContacts(model_, space_, ids, used_, budget_, bodies);
            if (status != ReadStatus::EMPTY) {
                return status;
            }
        }
        StepCursor              list(ids);
        std::vector<PlanarFace> faces;
        std::size_t             visited = 0;
        do {
            if (++visited % 64 == 0 && WorkScope::Cancelled()) {
                return ReadStatus::CANCELLED;
            }
            unsigned face;
            if (!list.Reference(face) || !used_.insert(face).second) {
                return ReadStatus::INVALID;
            }
            bool reversed = flip;
            for (unsigned depth = 0; model_.Get(face).type_ == "ORIENTED_FACE"; ++depth) {
                if (depth >= 4 || !Oriented(face, reversed)) {
                    return ReadStatus::INVALID;
                }
            }
            const auto status = Face(face, faceted, reversed, faces);
            if (status != ReadStatus::SUCCESS) {
                return status;
            }
        } while (list.Take(","));
        if (!list.Done()) {
            return ReadStatus::INVALID;
        }
        auto curves   = std::move(rims_);
        bool circular = false;
        for (const auto& [key, edge] : edges_) {
            if (!edge.supports_.y) {
                return ReadStatus::INVALID;
            }
            const auto type = model_.Get(edge.curve_).type_;
            circular |= type == "CIRCLE";
            if (edge.other_) {
                if (!Round(edge.supports_.x) && !Round(edge.supports_.y)) {
                    return ReadStatus::UNSUPPORTED;
                }
                continue;
            }
            const auto a = edge.same_ ? edge.start_ : edge.end_;
            const auto b = edge.same_ ? edge.end_ : edge.start_;
            if (edge.curve_ && (type == "B_SPLINE_CURVE_WITH_KNOTS" || type.empty())) {
                Geometry data;
                if (!space_.SplineEntity(edge.curve_, false, budget_, data)) {
                    return ReadStatus::INVALID;
                }
                auto segment =
                    TrimStepCurve(std::move(data.curves_.front()), points_[a], points_[b]);
                if (!segment) {
                    return ReadStatus::INVALID;
                }
                curves.push_back({
                    {a, b},
                    std::move(*segment), model_.Patches().empty() ? 0u : key
                });
            } else if (type == "CIRCLE") {
                auto arc = space_.Arc(edge.curve_, points_[a], points_[b]);
                if (!arc) {
                    return ReadStatus::INVALID;
                }
                curves.push_back({
                    {a, b},
                    std::move(*arc), model_.Patches().empty() ? 0u : key
                });
            } else {
                glm::dvec2 interval{};
                if (!space_.Edge(edge.curve_, points_[a], points_[b], edge.supports_, interval)) {
                    return ReadStatus::INVALID;
                }

                /*
                 * The two wall charts can use different U coordinates at
                 * one generator. Preserve the shared line's own STEP parameter
                 * so both side maps refer to the same increasing interval.
                 */
                if (Round(edge.supports_.x) || Round(edge.supports_.y)) {
                    const auto knots = std::array{interval.x, interval.x, interval.y, interval.y};
                    const auto basis = Basis::Create(1, knots);
                    const std::array endpoints{
                        glm::dvec4(points_[a], 1.), glm::dvec4(points_[b], 1.)};
                    auto line = basis ? Curve::Create(*basis, endpoints) : std::nullopt;
                    if (!line) {
                        return ReadStatus::INVALID;
                    }
                    curves.push_back({
                        {a, b},
                        std::move(*line), key
                    });
                }
            }
        }
        if (!cuts_.empty() && !ApplyRimCuts(space_, cuts_, points_, curves, faces, edge_ids_)) {
            return ReadStatus::INVALID;
        }
        if (circular && !AlignRims(curves)) {
            return ReadStatus::INVALID;
        }
        Body body;
        if (patches_.empty() && curves.empty()) {
            body = Body::FromFaces(points_, faces);
        } else {
            std::vector<TrimmedFace> inputs(faces.size());
            for (auto& [index, surface] : patches_) {
                inputs[index].surface_ = std::move(surface);
            }
            for (std::size_t i = 0; i < faces.size(); ++i) {
                auto& out = inputs[i];
                auto& in  = faces[i];
                if (in.plane_) {
                    out.surface_ = Surface::Plane(*in.plane_);
                }
                if (!out.surface_ && screws_.empty()) {
                    return ReadStatus::UNSUPPORTED;
                }
                if (!edge_ids_.empty()) {
                    out.edge_ids_ = std::move(edge_ids_[i]);
                }
                out.uncertainty_ = model_.Uncertainty(id);
                out.reversed_    = in.reversed_;
                out.outer_       = std::move(in.outer_);
                out.holes_       = std::move(in.holes_);
            }
            if (!screws_.empty() && !BindScrews(curves, inputs)) {
                return ReadStatus::UNSUPPORTED;
            }
            body = Body::FromPatches(points_, inputs, curves);

            /*
             * Recover single-span circular meridians before replacing any adjacent
             * cylinder chart. Changing both at once can discard the exact trim
             * that separates a quarter cylinder from a toroidal fillet.
             */
            if (circular && !body && body.Status() == BodyStatus::INVALID_PROFILE) {
                bool changed = false;
                for (auto& arc : curves) {
                    const auto found = edges_.find(arc.id_);
                    if (found == edges_.end()) {
                        continue;
                    }
                    const auto& edge = found->second;
                    if (model_.Get(edge.curve_).type_ != "CIRCLE" || Round(edge.supports_.x) ||
                        Round(edge.supports_.y)) {
                        continue;
                    }
                    auto uniform = space_.Arc(
                        edge.curve_, points_[arc.vertices_.x], points_[arc.vertices_.y], 0, true);
                    if (uniform) {
                        arc.curve_ = std::move(*uniform);
                        changed    = true;
                    }
                }
                if (changed) {
                    body = Body::FromPatches(points_, inputs, curves);
                }
            }

            /*
             * A STEP spline can traverse exactly the same circle with
             * unrelated knots or weights. Only a failed natural-side fit
             * warrants retrying on the original periodic support. Attach
             * and certify all four spatial curves again before publication.
             */
            if (!body && body.Status() == BodyStatus::INVALID_PROFILE) {
                bool changed = false;
                for (auto& input : inputs) {
                    const auto* axis = input.surface_.LinearSupport();
                    if (!axis || !std::get_if<Tensor>(input.surface_.Form())) {
                        continue;
                    }
                    auto wall = *axis;
                    wall.origin_ += input.surface_.Domain().range_[1]->x * wall.z_;
                    input.surface_ = Surface::Axial(wall);
                    changed        = true;
                }
                if (changed) {
                    body = Body::FromPatches(points_, inputs, curves);
                }
            }
        }
        if (!body) {
            return body.Status() == BodyStatus::LIMIT ? ReadStatus::LIMIT : ReadStatus::INVALID;
        }
        bodies.push_back(std::move(body));
        return ReadStatus::SUCCESS;
    }

private:

    /**
     * @brief Resolves possible screw walls only after the shared spatial edges have been decoded.
     * @param curves Original bounded edge definitions.
     * @param inputs Destination tensor or analytic charts.
     * @return False if no bounded chart exists for a deferred cylinder.
     */
    bool BindScrews(std::span<const CurveEdge> curves, std::vector<TrimmedFace>& inputs) {
        EdgeTable table;
        table.reserve(curves.size());
        for (const auto& c : curves) {
            table.emplace(c.id_, &c);
        }
        for (const auto& [index, support] : screws_) {
            auto&       face  = inputs[index];
            const auto& ids   = face.edge_ids_;
            auto&       chart = face.surface_;
            if (ids.size() != 4 || face.outer_.size() != 4) {
                return false;
            }
            for (unsigned i = 0; i < 4; ++i) {
                const auto a = table.find(ids[i]), b = table.find(ids[(i + 2) % 4]);
                if (a == table.end() || b == table.end() ||
                    a->second->vertices_.x != face.outer_[(i + 1) % 4] ||
                    b->second->vertices_.x != face.outer_[(i + 2) % 4]) {
                    continue;
                }
                auto wall =
                    space_.ScrewWall(support, a->second->curve_, b->second->curve_, face.reversed_);
                if (wall) {
                    const auto controls = 2 * a->second->curve_.Controls().size();
                    if (controls > budget_) {
                        return false;
                    }
                    budget_ -= controls;
                    chart          = std::move(wall);
                    face.reversed_ = false;
                    break;
                }
            }
            if (!chart) {
                return false;
            }
        }
        for (std::size_t i = 0, count = inputs.size(); i < count; ++i) {
            const auto& face = inputs[i];
            if (!face.surface_) {
                return false;
            }
            const auto* net = std::get_if<Tensor>(face.surface_.Form());
            if (net && face.outer_.size() > 4 && net->basis_[0].Count() == 2 &&
                net->basis_[1].Degree() == 2 && !SplitFlank(inputs, i, *net, table)) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Cuts a joined ruled flank at the existing double knots of its two helical rails.
     * @param inputs Bounded charts with shared edge identities.
     * @param index Long flank to replace with adjacent natural patches.
     * @param net Original ruled surface with a quadratic angular basis.
     * @param table Native curves keyed by STEP edge identity.
     * @return False for inconsistent rail orientation, coverage or knot multiplicities.
     */
    bool SplitFlank(
        std::vector<TrimmedFace>& inputs,
        std::size_t               index,
        const Tensor&             net,
        const EdgeTable&          table) {
        const auto& face  = inputs[index];
        const auto& ring  = face.outer_;
        const auto& ids   = face.edge_ids_;
        const auto  size  = ring.size();
        const auto& space = net.basis_[1];
        if (size % 2 || ids.size() != size || !face.holes_.empty() || face.reversed_ ||
            !space.IsClamped()) {
            return false;
        }
        std::size_t base = 0;
        for (; base < size; ++base) {
            const auto i  = (base + 1) % size;
            const auto it = table.find(ids[i]);
            if (it != table.end() && it->second->vertices_.x == ring[i] &&
                it->second->curve_.Space().Degree() == 2 &&
                it->second->curve_.Space().Range().x == space.Range().x) {
                break;
            }
        }
        const auto count = size / 2 - 1;
        if (base == size || count > (space.Count() - 1) / 2 || 2 * (count - 1) > budget_) {
            return false;
        }

        /*
         * Removing the two redundant end knots of each clamped rail leaves
         * consecutive slices of the original knot vector. The shared row
         * becomes a single new edge with opposite uses in adjacent patches.
         */
        const auto               knots = space.Knots();
        std::vector<TrimmedFace> pieces;
        pieces.reserve(count);
        auto        previous = ids[base];
        std::size_t row      = 0;
        for (std::size_t j = 0; j < count; ++j) {
            const auto a = (base + size - j) % size, b = (base + j + 1) % size;
            const auto c = (b + 1) % size, e = (a + size - 1) % size;
            const auto right = table.find(ids[b]), left = table.find(ids[e]);
            if (right == table.end() || left == table.end() ||
                right->second->vertices_ != glm::uvec2(ring[b], ring[c]) ||
                left->second->vertices_ != glm::uvec2(ring[a], ring[e])) {
                return false;
            }
            const auto& rail = right->second->curve_.Space();
            if (rail.Degree() != 2 || !rail.IsClamped() || rail != left->second->curve_.Space() ||
                row + rail.Count() > space.Count() ||
                !std::ranges::equal(
                    rail.Knots().subspan(1, rail.Count() + 1),
                    knots.subspan(row + 1, rail.Count() + 1))) {
                return false;
            }
            const auto start = net.controls_.begin() + 2 * row;
            Tensor     part{
                {net.basis_[0],                     rail},
                {        start, start + 2 * rail.Count()}
            };
            row += rail.Count() - 1;
            const auto next = j + 1 == count ? ids[c] : ExtraEdge();
            auto&      out  = pieces.emplace_back();
            out.surface_    = Surface::Nurbs(std::move(part));
            if (!out.surface_) {
                return false;
            }
            out.outer_       = {ring[a], ring[b], ring[c], ring[e]};
            out.edge_ids_    = {previous, ids[b], next, ids[e]};
            out.uncertainty_ = face.uncertainty_;
            previous         = next;
        }
        if (row + 1 != space.Count()) {
            return false;
        }
        budget_ -= 2 * (count - 1);
        inputs[index] = std::move(pieces.front());
        for (std::size_t i = 1; i < count; ++i) {
            inputs.push_back(std::move(pieces[i]));
        }
        return true;
    }

    /**
     * @brief Gives every analytic arc the longitude origin of the incident wall.
     * @param curves Spatial curves after all splits in the original parametrization.
     * @return False for a missing source edge or an unresolved arc.
     */
    bool AlignRims(std::vector<CurveEdge>& curves) {
        for (const auto& [id, chain] : cuts_) {
            const auto source = arc_sources_.find(id);
            const auto key    = source == arc_sources_.end() ? id : source->second;
            for (std::size_t i = 1; i + 1 < chain.size(); ++i) {
                arc_sources_.emplace(chain[i].y, key);
            }
        }
        for (auto& arc : curves) {
            const auto source = arc_sources_.find(arc.id_);
            const auto it = edges_.find(source == arc_sources_.end() ? arc.id_ : source->second);
            if (it == edges_.end()) {
                return false;
            }
            const auto& edge = it->second;
            if (model_.Get(edge.curve_).type_ != "CIRCLE") {
                continue;
            }
            const auto support = Round(edge.supports_.x) ? edge.supports_.x : edge.supports_.y;
            if (!Round(support)) {
                continue;
            }
            auto aligned = space_.Arc(
                edge.curve_, points_[arc.vertices_.x], points_[arc.vertices_.y], support);
            if (!aligned) {
                return false;
            }
            arc.curve_ = std::move(*aligned);
        }
        return true;
    }

    /**
     * @brief Recognizes a straight-sided surface of revolution.
     * @param id Support identifier.
     * @return True for analytic cylinders and cones.
     */
    bool Round(unsigned id) const noexcept {
        const auto type = model_.Get(id).type_;
        return type == "CYLINDRICAL_SURFACE" || type == "CONICAL_SURFACE";
    }

    /**
     * @brief Composes the orientation of a shell or face wrapper with its parent.
     * @param id Wrapper, replaced by the referenced entity.
     * @param flip Accumulated reversal.
     * @return True for a complete reference with an unused child.
     */
    bool Oriented(unsigned& id, bool& flip) {
        StepCursor args(model_.Get(id).fields_);
        bool       same;
        if (!args.Label() || !args.Take("*") || !args.Link(id) || !args.Take(",") ||
            !args.Flag(same) || !args.Done() || !used_.insert(id).second) {
            return false;
        }
        flip = flip == same;
        return true;
    }

    /**
     * @brief Resolves the support and all oriented bounds of one face.
     * @param id Face reference.
     * @param faceted Whether polygon vertices are supplied directly.
     * @param reversed Orientation inherited from the containing shell and face wrappers.
     * @param faces Candidate faces in shell order, including split walls.
     * @return Failure if the support, bound references or orientations are invalid.
     */
    ReadStatus Face(unsigned id, bool faceted, bool reversed, std::vector<PlanarFace>& faces) {
        const auto index  = unsigned(faces.size());
        auto&      face   = faces.emplace_back();
        const auto record = model_.Get(id);
        StepCursor fields(record.fields_);
        View       bounds;
        unsigned   support = 0;
        bool       wall    = false;
        if (!fields.Label() || !fields.Group(bounds)) {
            return ReadStatus::INVALID;
        }
        if (record.type_ == "ADVANCED_FACE" || record.type_ == "FACE_SURFACE") {
            bool same;
            if (!fields.Link(support) || !fields.Take(",") || !fields.Flag(same)) {
                return ReadStatus::INVALID;
            }
            if (model_.Get(support).type_ == "PLANE") {
                if (!space_.Plane(support, face.plane_.emplace())) {
                    return ReadStatus::INVALID;
                }
            } else if (Round(support)) {
                wall = true;
                used_.insert(support);
            } else {
                Geometry data;
                if (!space_.SplineEntity(support, true, budget_, data)) {
                    return ReadStatus::UNSUPPORTED;
                }
                used_.insert(support);
                patches_.emplace_back(index, std::move(data.surfaces_.front()));
            }
            face.reversed_ = !same;
        } else if (!faceted || record.type_ != "FACE") {
            return ReadStatus::UNSUPPORTED;
        }
        if (!fields.Done()) {
            return ReadStatus::INVALID;
        }
        face.reversed_ = face.reversed_ != reversed;
        std::vector<Ring> identities;
        StepCursor        list(bounds);
        bool              explicitOuter = false;
        std::size_t       corners       = 0;
        do {
            unsigned bound, loop;
            bool     forward;
            if (!list.Reference(bound) || !used_.insert(bound).second) {
                return ReadStatus::INVALID;
            }
            const auto row   = model_.Get(bound);
            const bool outer = row.type_ == "FACE_OUTER_BOUND";
            StepCursor args(row.fields_);
            if ((outer ? explicitOuter : row.type_ != "FACE_BOUND") || !args.Label() ||
                !args.Reference(loop) || !args.Take(",") || !args.Flag(forward) || !args.Done() ||
                !used_.insert(loop).second) {
                return ReadStatus::INVALID;
            }
            if (face.holes_.size() >= 64) {
                return ReadStatus::LIMIT;
            }
            auto&      ring   = corners ? face.holes_.emplace_back() : face.outer_;
            auto*      ids    = model_.Patches().empty() ? nullptr : &identities.emplace_back();
            const auto status = Loop(loop, faceted ? 0 : support, ring, ids, 4096 - corners);
            if (status != ReadStatus::SUCCESS) {
                return status;
            }
            corners += ring.size();
            if (forward == reversed) {
                std::reverse(ring.begin() + 1, ring.end());
                if (ids) {
                    std::reverse(ids->begin(), ids->end());
                }
            }
            if (outer && &ring != &face.outer_) {
                face.outer_.swap(ring);
                if (ids) {
                    identities.front().swap(*ids);
                }
            }
            explicitOuter |= outer;
        } while (list.Take(","));
        if (!explicitOuter && !face.holes_.empty()) {
            double largest = Area(face.outer_);
            for (std::size_t i = 0; i < face.holes_.size(); ++i) {
                auto&      hole = face.holes_[i];
                const auto area = Area(hole);
                if (area > largest) {
                    face.outer_.swap(hole);
                    if (!identities.empty()) {
                        identities.front().swap(identities[i + 1]);
                    }
                    largest = area;
                }
            }
        }
        if (!identities.empty()) {
            auto& ids = edge_ids_.emplace_back();
            ids       = std::move(identities.front());
            ids.reserve(corners);
            for (std::size_t i = 1; i < identities.size(); ++i) {
                ids.insert(ids.end(), identities[i].begin(), identities[i].end());
            }
        }
        if (!list.Done()) {
            return ReadStatus::INVALID;
        }
        if (wall) {
            if (face.outer_.size() >= 6 && face.holes_.empty()) {
                std::unordered_set<unsigned> visited;
                for (const auto key : edge_ids_.back()) {
                    const auto edge = edges_.find(key);
                    if (edge != edges_.end() && edge->second.supports_ == glm::uvec2(support) &&
                        !visited.insert(key).second) {
                        return SplitWall(support, faces, key);
                    }
                }
            }
            auto chart = space_.Wall(support, face.outer_, points_, face.reversed_);
            /*
             * A pitched cylinder can have four distinct axial levels.
             * Its two rational traces identify the chart after edge binding.
             */
            const bool screw = model_.Get(support).type_ == "CYLINDRICAL_SURFACE" &&
                               face.outer_.size() == 4 && index < edge_ids_.size() &&
                               edge_ids_[index].size() == 4 &&
                               std::ranges::count_if(
                                   edge_ids_[index],
                                   [&](unsigned key) {
                                       const auto edge = edges_.find(key);
                                       return edge != edges_.end() && edge->second.curve_ &&
                                              model_.Get(edge->second.curve_).type_.empty();
                                   }) == 2;
            if (screw) {
                screws_.emplace_back(index, support);
            }
            if ((!chart && !screw) || !face.holes_.empty()) {
                return ReadStatus::UNSUPPORTED;
            }
            patches_.emplace_back(index, std::move(chart));
        }
        return ReadStatus::SUCCESS;
    }

    /**
     * @brief Reserves a new edge ID without shadowing an existing STEP record.
     * @return Fresh, nonzero key. The record and corner limits bound the number of IDs.
     */
    unsigned ExtraEdge() {
        while (model_.Contains(extra_)) {
            --extra_;
        }
        return extra_--;
    }

    /**
     * @brief Replaces a periodic seam with a ring of adjacent charts.
     * @details A whole turn at each end gives A B B' B A A'. Separate it into
     * two half turns directly. Pre-split circular sides use their common refinement.
     * @param support Common cylinder or cone.
     * @param faces Current candidate with the whole wall at the end.
     * @param repeated Edge traversed twice by this specific loop.
     * @return Success only for complete charts with opposite seam traversal.
     */
    ReadStatus SplitWall(unsigned support, std::vector<PlanarFace>& faces, unsigned repeated) {
        auto&      face = faces.back();
        auto&      ring = face.outer_;
        auto&      ids  = edge_ids_.back();
        const auto i    = std::find(ids.begin(), ids.end(), repeated) - ids.begin();
        std::rotate(ring.begin(), ring.begin() + i, ring.end());
        std::rotate(ids.begin(), ids.begin() + i, ids.end());
        const auto seam =
            std::size_t(std::find(ids.begin() + 1, ids.end(), ids.front()) - ids.begin());
        if (seam < 3 || seam + 3 > ids.size() || ring[0] != ring[seam + 1] ||
            ring[1] != ring[seam] || ring[0] == ring[1]) {
            return ReadStatus::INVALID;
        }
        const auto turn = [&](unsigned key) {
            const auto edge = edges_.find(key);
            return edge == edges_.end() || edge->second.other_ != 0;
        };
        if (ids.size() != 6 || !turn(ids[1]) || !turn(ids[4])) {
            return DivideWall(support, seam, faces);
        }
        const auto opposite = ExtraEdge();
        PlanarFace other;
        other.reversed_ = face.reversed_;
        other.outer_    = {ring[2], ring[3], ring[4], ring[5]};
        Ring second{ids[2], ids[3], ids[4], opposite};
        ring       = {ring[0], ring[1], ring[2], ring[5]};
        ids        = {ids[0], ids[1], opposite, ids[5]};
        auto left  = space_.Wall(support, ring, points_, face.reversed_);
        auto right = space_.Wall(support, other.outer_, points_, other.reversed_);
        if (!left || !right) {
            return ReadStatus::UNSUPPORTED;
        }
        const auto index = unsigned(faces.size() - 1);
        patches_.emplace_back(index, std::move(left));
        patches_.emplace_back(index + 1, std::move(right));
        faces.push_back(std::move(other));
        edge_ids_.push_back(std::move(second));
        return ReadStatus::SUCCESS;
    }

    /**
     * @brief Splits a cylindrical wall opposite its doubled seam, preserving all raised edges.
     * @param support Cylinder entity.
     * @param seam Second use of the same generator.
     * @param faces Candidate faces ending in the periodic wall.
     * @return Success for two charts sharing an antipodal generator.
     */
    ReadStatus SplitProfile(unsigned support, std::size_t seam, std::vector<PlanarFace>& faces) {
        auto& face = faces.back();
        auto& ring = face.outer_;
        auto& ids  = edge_ids_.back();
        if (model_.Get(support).type_ != "CYLINDRICAL_SURFACE") {
            return ReadStatus::UNSUPPORTED;
        }
        if (seam != 3 && ids.size() - seam == 3) {
            std::rotate(ring.begin(), ring.begin() + seam, ring.end());
            std::rotate(ids.begin(), ids.begin() + seam, ids.end());
            seam = 3;
        }
        if (seam != 3 || ids.size() < 7) {
            return ReadStatus::UNSUPPORTED;
        }

        const auto wall = space_.Wall(support, ring, points_, face.reversed_);
        if (!wall || !wall.CylinderSupport()) {
            return ReadStatus::INVALID;
        }
        const auto& cylinder = *wall.CylinderSupport();
        const auto  axis     = cylinder.z_;
        const auto  radial   = [&](unsigned vertex) {
            const auto d = points_[vertex] - cylinder.origin_;
            return d - glm::dot(d, axis) * axis;
        };
        const auto opposite = radial(ring[2]);
        const auto error    = cylinder.radius_ * 1e-11;
        if (glm::length(radial(ring[1]) + opposite) > error) {
            return ReadStatus::UNSUPPORTED;
        }
        std::size_t cut = 0;
        for (std::size_t j = 5; j < ring.size(); ++j) {
            if (glm::distance(radial(ring[j]), opposite) <= error) {
                cut = j;
                break;
            }
        }
        if (!cut) {
            for (std::size_t j = 4; j < ring.size(); ++j) {
                const auto a = ring[j], b = ring[(j + 1) % ring.size()];
                const auto edge = edges_.find(ids[j]);
                if (edge == edges_.end() || model_.Get(edge->second.curve_).type_ != "CIRCLE" ||
                    std::abs(glm::dot(axis, points_[a] - points_[b])) > error) {
                    continue;
                }
                const auto p       = points_[ring[2]];
                const auto station = p + glm::dot(points_[a] - p, axis) * axis;
                PlaneForm  frame;
                double     radius;
                if (!space_.Circle(edge->second.curve_, frame, radius)) {
                    return ReadStatus::INVALID;
                }
                if (glm::length(opposite) <= error ||
                    glm::length(glm::cross(axis, glm::cross(frame.du_, frame.dv_))) > 1e-10 ||
                    glm::length(frame.origin_ - station + opposite) > error ||
                    std::abs(radius - cylinder.radius_) > error) {
                    continue;
                }
                const auto forward = (edge->second.start_ == a) == edge->second.same_;
                const auto u       = RimParameter(frame, points_[forward ? a : b]);
                const auto v       = RimParameter(frame, points_[forward ? b : a]);
                const auto t       = RimParameter(frame, station);
                if (!u || !v || !t) {
                    return ReadStatus::INVALID;
                }
                if ((*t < *u ? *t + 4. : *t) >= (*v < *u ? *v + 4. : *v)) {
                    continue;
                }
                if (points_.size() >= (1u << 20)) {
                    return ReadStatus::LIMIT;
                }
                const auto vertex = unsigned(points_.size()), key = ExtraEdge();
                points_.push_back(station);
                RimChain chain{
                    {     a,              ids[j]},
                    {vertex,                 key},
                    {     b, edge->second.curve_}
                };
                if (!cuts_.emplace(ids[j], std::move(chain)).second) {
                    return ReadStatus::INVALID;
                }
                cut = j + 1;
                ring.insert(ring.begin() + cut, vertex);
                ids.insert(ids.begin() + cut, key);
                break;
            }
        }
        if (!cut) {
            return ReadStatus::UNSUPPORTED;
        }

        const auto generator = ExtraEdge();
        PlanarFace other;
        other.reversed_ = face.reversed_;
        other.outer_.assign(ring.begin() + 2, ring.begin() + cut + 1);
        Ring keys(ids.begin() + 2, ids.begin() + cut);
        keys.push_back(generator);
        ring.erase(ring.begin() + 3, ring.begin() + cut);
        ids.erase(ids.begin() + 3, ids.begin() + cut);
        ids[2]      = generator;
        auto first  = space_.Wall(support, ring, points_, face.reversed_);
        auto second = space_.Wall(support, other.outer_, points_, other.reversed_);
        if (!first || !second) {
            return ReadStatus::UNSUPPORTED;
        }
        patches_.emplace_back(unsigned(faces.size() - 1), std::move(first));
        patches_.emplace_back(unsigned(faces.size()), std::move(second));
        faces.push_back(std::move(other));
        edge_ids_.push_back(std::move(keys));
        return ReadStatus::SUCCESS;
    }

    /**
     * @brief Aligns two differently partitioned circular sides of a periodic wall.
     * @param support Cone or cylinder entity.
     * @param seam Offset of the second seam use after rotation.
     * @param faces Candidate shell ending at the periodic face.
     * @return Success for complete rational charts sharing a generator at every station.
     */
    ReadStatus DivideWall(unsigned support, std::size_t seam, std::vector<PlanarFace>& faces) {
        const auto& ring     = faces.back().outer_;
        const auto& ids      = edge_ids_.back();
        const auto  reversed = faces.back().reversed_;
        auto        fields   = StepCursor(model_.Get(support).fields_);
        unsigned    placement;
        glm::dmat4  frame;
        if (!fields.Label() || !fields.Reference(placement) || !space_.Frame(placement, frame)) {
            return ReadStatus::INVALID;
        }

        /*
         * Walk the first rim along the loop and the other one backwards. The
         * low rim runs counterclockwise on an outward-facing wall.
         */
        const auto z = glm::dvec3(frame[2]);
        const auto axis =
            (glm::dot(points_[ring[1]] - points_[ring[0]], z) < 0.) != reversed ? z : -z;
        std::array<StepRim, 2> rims;
        for (unsigned side = 0; side < 2; ++side) {
            auto&      rim   = rims[side];
            const auto count = side ? ids.size() - seam - 1 : seam - 1;
            rim.vertices_.push_back(ring[1 - side]);
            for (std::size_t i = 0; i < count; ++i) {
                const auto pos    = side ? ids.size() - 1 - i : 1 + i;
                const auto key    = ids[pos];
                const auto edge   = edges_.find(key);
                const auto source = arc_sources_.find(key);
                if (edge == edges_.end() && source == arc_sources_.end()) {
                    return ReadStatus::INVALID;
                }
                const auto curve =
                    edge == edges_.end() ? edges_.at(source->second).curve_ : edge->second.curve_;
                if (model_.Get(curve).type_ != "CIRCLE") {
                    return SplitProfile(support, seam, faces);
                }
                rim.vertices_.push_back(ring[side ? pos : pos + 1]);
                rim.edges_.push_back(key);
                rim.circles_.push_back(curve);
            }
            if (!rim.Measure(space_, axis, points_)) {
                return ReadStatus::INVALID;
            }
        }

        /*
         * The antipodal station keeps every chart within a half turn. Matching
         * original vertices retain their own identities on each end plane.
         */
        std::vector<double> stations{std::numbers::pi};
        for (const auto& rim : rims) {
            stations.insert(stations.end(), rim.angles_.begin(), rim.angles_.end());
        }
        std::ranges::sort(stations);
        std::size_t distinct = 0;
        for (const auto angle : stations) {
            if (!distinct || angle - stations[distinct - 1] > 1e-12) {
                stations[distinct++] = angle;
            }
        }
        stations.resize(distinct);
        for (auto& rim : rims) {
            if (stations.size() < rim.vertices_.size()) {
                return ReadStatus::INVALID;
            }
            Ring extra(stations.size() - rim.vertices_.size());
            for (auto& key : extra) {
                key = ExtraEdge();
            }
            if (!rim.Refine(stations, extra, points_, cuts_)) {
                return ReadStatus::INVALID;
            }
        }

        const auto first = ids.front();
        auto       start = first;
        faces.pop_back();
        edge_ids_.pop_back();
        const auto& a = rims[0];
        const auto& b = rims[1];
        for (std::size_t i = 0; i < a.edges_.size(); ++i) {
            const auto end  = i + 1 == a.edges_.size() ? first : ExtraEdge();
            auto&      face = faces.emplace_back();
            face.reversed_  = reversed;
            face.outer_ = {b.vertices_[i], a.vertices_[i], a.vertices_[i + 1], b.vertices_[i + 1]};
            edge_ids_.push_back({start, a.edges_[i], end, b.edges_[i]});
            auto chart = space_.Wall(support, face.outer_, points_, reversed);
            if (!chart) {
                return ReadStatus::UNSUPPORTED;
            }
            patches_.emplace_back(unsigned(faces.size() - 1), std::move(chart));
            start = end;
        }
        return ReadStatus::SUCCESS;
    }

    /**
     * @brief Compares loop sizes when every bound has the generic FACE_BOUND type.
     * @param ring Checked dense vertex indices.
     * @return Twice the unsigned area of a planar polygon.
     */
    double Area(const Ring& ring) const noexcept {
        glm::dvec3  sum{};
        const auto& origin = points_[ring.front()];
        for (std::size_t i = 2; i < ring.size(); ++i) {
            sum += glm::cross(points_[ring[i - 1]] - origin, points_[ring[i]] - origin);
        }
        return glm::length(sum);
    }

    /**
     * @brief Reads one closed cycle before applying its bound orientation.
     * @param id EDGE_LOOP or POLY_LOOP.
     * @param support Support identifier, zero for direct polygon loops.
     * @param ring Destination in loop order.
     * @param ids Optional outgoing edge identities in traversal order.
     * @param available Remaining corner budget on this face.
     * @return Success on a connected loop. Two-edge curved caps require explicit edge IDs.
     */
    ReadStatus Loop(unsigned id, unsigned support, Ring& ring, Ring* ids, std::size_t available) {
        auto fields = model_.Args(id, support ? "EDGE_LOOP" : "POLY_LOOP");
        View items;
        if (!fields.Label() || !fields.Group(items) || !fields.Done()) {
            return ReadStatus::INVALID;
        }
        StepCursor list(items);
        unsigned   next = 0;
        do {
            if (ring.size() >= available + unsigned(!support)) {
                return ReadStatus::LIMIT;
            }
            unsigned item, start;
            if (!list.Reference(item)) {
                return ReadStatus::INVALID;
            }
            if (support) {
                unsigned end, edge;
                bool     forward;
                if (!Use(item, support, start, end, edge, forward) ||
                    (!ring.empty() && start != next)) {
                    return ReadStatus::INVALID;
                }
                next = end;
                if (start == end) {
                    if (!ids || ring.size() + 2 > available || !Turn(edge, forward, ring, *ids)) {
                        return ReadStatus::INVALID;
                    }
                    continue;
                }
                if (ids) {
                    ids->push_back(edge);
                }
            } else if (!Vertex(item, true, start)) {
                return ReadStatus::INVALID;
            }
            if (support || ring.empty() || ring.back() != start) {
                ring.push_back(start);
            }
        } while (list.Take(","));
        if (!support && ring.back() == ring.front()) {
            ring.pop_back();
        }
        if (!list.Done() || ring.size() < (support && ids ? 2u : 3u) ||
            (support && next != ring.front())) {
            return ReadStatus::INVALID;
        }
        return ring.size() > available ? ReadStatus::LIMIT : ReadStatus::SUCCESS;
    }

    /**
     * @brief Resolves an oriented use and records its incident support once.
     * @param id Oriented edge reference.
     * @param support Owning support.
     * @param start Dense initial vertex in traversal order.
     * @param end Dense final vertex in traversal order.
     * @param key Receives the underlying EDGE_CURVE identity.
     * @param forward Whether the use follows the topological edge.
     * @return False for a missing, repeated or overused edge.
     */
    bool Use(
        unsigned  id,
        unsigned  support,
        unsigned& start,
        unsigned& end,
        unsigned& key,
        bool&     forward) {
        key     = id;
        forward = true;
        for (unsigned depth = 0;; ++depth) {
            const auto record = model_.Get(key);
            if (record.type_ == "EDGE_CURVE") {
                break;
            }
            const bool seam = record.type_ == "SEAM_EDGE";
            StepCursor fields(record.fields_);
            bool       same;
            unsigned   trim;
            if (depth >= 4 || (!seam && record.type_ != "ORIENTED_EDGE") ||
                !used_.insert(key).second || !fields.Label() || !fields.Take("*") ||
                !fields.Take(",") || !fields.Take("*") || !fields.Link(key) || !fields.Take(",") ||
                !fields.Flag(same) || (seam && !fields.Link(trim)) || !fields.Done()) {
                return false;
            }
            forward = forward == same;
        }
        const auto [it, fresh] = edges_.try_emplace(key);
        auto& edge             = it->second;
        if (fresh) {
            auto     row = model_.Args(key, "EDGE_CURVE");
            unsigned a, b;
            edge.curve_ = 0;
            if (!row.Label() || !row.Reference(a) || !row.Link(b) || !row.Take(",") ||
                !(row.Take("$") || row.Reference(edge.curve_)) || !row.Take(",") ||
                !row.Flag(edge.same_) || !row.Done() || !Vertex(a, false, edge.start_) ||
                !Vertex(b, false, edge.end_) || (edge.curve_ && !space_.Carrier(edge.curve_))) {
                return false;
            }
            edge.supports_.x = support;
        } else if (!edge.supports_.y) {
            edge.supports_.y = support;
        } else {
            return false;
        }
        start = forward ? edge.start_ : edge.end_;
        end   = forward ? edge.end_ : edge.start_;
        return true;
    }

    /**
     * @brief Splits a closed edge only once for both incident supports.
     * @param key Shared source edge.
     * @param forward Traversal sense relative to the topological edge.
     * @param ring Receives the source vertex and the new rim vertex.
     * @param ids Receives two outgoing arc identities in this traversal order.
     * @return False when the common bounded curve cannot be split.
     */
    bool Turn(unsigned key, bool forward, Ring& ring, Ring& ids) {
        auto& edge = edges_.at(key);
        if (!edge.other_) {
            auto pair = space_.SplitTurn(edge.curve_, points_[edge.start_], budget_);
            if (!pair || points_.size() >= (1u << 20)) {
                return false;
            }
            const auto middle = pair->first.Point(pair->first.Space().Range().y);
            if (!middle) {
                return false;
            }
            edge.opposite_ = unsigned(points_.size());
            edge.other_    = ExtraEdge();
            arc_sources_.emplace(edge.other_, key);
            points_.push_back(*middle);
            rims_.push_back({
                {edge.start_, edge.opposite_},
                std::move(pair->first), key
            });
            rims_.push_back({
                {edge.opposite_, edge.start_},
                std::move(pair->second), edge.other_
            });
        }
        ring.push_back(edge.start_);
        ring.push_back(edge.opposite_);
        const auto increasing = forward == edge.same_;
        ids.push_back(increasing ? key : edge.other_);
        ids.push_back(increasing ? edge.other_ : key);
        return true;
    }

    /**
     * @brief Maps an explicit point identity to a dense local index without welding by distance.
     * @param id VERTEX_POINT or direct Cartesian point.
     * @param direct Whether this is a polygon vertex.
     * @param index Position in the shared shell vertex table.
     * @return True for a valid, finite point.
     */
    bool Vertex(unsigned id, bool direct, unsigned& index) {
        const auto [it, fresh] = vertices_.try_emplace(id, unsigned(points_.size()));
        index                  = it->second;
        if (!fresh) {
            return true;
        }
        if (!direct) {
            auto fields = model_.Args(id, "VERTEX_POINT");
            if (!fields.Label() || !fields.Reference(id) || !fields.Done()) {
                return false;
            }
        }
        return space_.Point(id, points_.emplace_back());
    }

    /**
     * @brief Borrowed exchange and per-shell reconstruction tables.
     */
    const StepModel&                           model_;
    StepSpace                                  space_;
    Identifiers&                               used_;
    unsigned                                   extra_ = std::numeric_limits<unsigned>::max();
    std::vector<CurveEdge>                     rims_;
    RimCuts                                    cuts_;
    std::unordered_map<unsigned, unsigned>     arc_sources_;
    std::size_t&                               budget_;
    std::vector<std::pair<unsigned, Surface>>  patches_;
    std::vector<std::pair<unsigned, unsigned>> screws_;
    std::vector<Ring>                          edge_ids_;
    std::unordered_map<unsigned, unsigned>     vertices_;
    std::unordered_map<unsigned, EdgeRecord>   edges_;
    std::vector<glm::dvec3>                    points_;
};
}

/**
 * @brief Reads all supported body roots without exposing partially converted geometry.
 * @param bytes Complete Part 21 exchange.
 * @param result Caller-owned private candidate.
 * @return Status of the first failed root, or success.
 */
ReadStatus ReadStepBodies(std::string_view bytes, Geometry& result) {
    StepModel  model;
    const auto status = model.Parse(bytes, result.assembly_);
    if (status != ReadStatus::SUCCESS) {
        return status;
    }
    Identifiers used;
    std::size_t budget = kMaxControls;
    result.circular_sheets_.reserve(model.OpenShells().size());
    result.bodies_.reserve(
        model.Roots().size() - std::min(model.Roots().size(), model.OpenShells().size()));
    if (!WorkScope::Report("reading", bytes.size(), bytes.size())) {
        return ReadStatus::CANCELLED;
    }
    std::size_t converted = 0;
    for (const auto& [id, scale] : model.Roots()) {
        if (!WorkScope::Report("converting", converted++, model.Roots().size())) {
            return ReadStatus::CANCELLED;
        }
        const auto type = model.Get(id).type_;
        if (type == "GEOMETRIC_SET" || type == "GEOMETRIC_CURVE_SET") {
            const auto group = ReadSet(model, id, scale, used, budget, result);
            if (group != ReadStatus::SUCCESS) {
                return group;
            }
            continue;
        }
        const auto read =
            type == "SHELL_BASED_SURFACE_MODEL"
                ? ReadStepSheet(model, id, scale, used, result.circular_sheets_.emplace_back())
                : ShellReader(model, scale, model.AngleScale(id), used, budget)
                      .Read(id, result.bodies_);
        if (read != ReadStatus::SUCCESS) {
            return read;
        }
    }
    for (const auto patch : model.Patches()) {
        if (!used.contains(patch)) {
            return ReadStatus::UNSUPPORTED;
        }
    }
    for (const auto shell : model.OpenShells()) {
        if (!used.contains(shell)) {
            return ReadStatus::UNSUPPORTED;
        }
    }
    if (!WorkScope::Report("converting", converted, model.Roots().size()) ||
        WorkScope::Cancelled()) {
        return ReadStatus::CANCELLED;
    }
    return ReadStatus::SUCCESS;
}
}

}
