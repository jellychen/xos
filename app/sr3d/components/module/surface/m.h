/** @file m.h
 * @brief Window-local surface selection and uncommitted command parameters.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SURFACE_M_H
#define APP_SR3D_COMPONENTS_MODULE_SURFACE_M_H
#include "workplane.h"
#include "app/sr3d/event/command.h"
#include "sketch-input.h"
#include "app/sr3d/model/surface/boundary-snap.h"
#include "app/sr3d/model/surface/extrusion.h"
#include "app/sr3d/model/surface/drag-limit.h"
#include "app/sr3d/model/camera-lens.h"
#include "circular-input.h"
#include <algorithm>

namespace XOS::Sr3d::Detail {
enum class SurfaceSection {
    PLANE,
    ADD,
    DISPLAY,
    CAMERA,
    SNAPS,
    GEOMETRY,
    EXPORT,
    COUNT
};

enum class ExtrudePick { NONE, FREE, PIVOT, RESET };

struct SurfaceDraft {
    RectangleMode rectangle_ = RectangleMode::CORNER;
    static constexpr unsigned kAll     = 0b11110;
    static constexpr unsigned kDefault = 0b11100;
    unsigned                  filter_  = kDefault;
    bool                      engaged_{}, typing_{}, second_{}, collapsed_{}, matching_{};
    bool                      more_{}, vertical_{}, circumscribed_{};
    bool                      comb_{}, symmetric_{};
    // The disabled field keeps its independent value while geometry uses
    // equal extents. Only effective distances enter the operation history.
    double unlinked_distance_{};

    [[nodiscard]] bool CanSwapDistances() const {
        return op_.domain_ == SurfaceDomain::EDGE &&
               (op_.tool_ == SurfaceTool::CONIC || op_.tool_ == SurfaceTool::ASYMMETRIC) &&
               op_.amount_ > 0. && op_.secondary_ > 0. && op_.amount_ != op_.secondary_ &&
               !accept_ && !dragging_ && CompleteNumber();
    }
    void SwapDistances() {
        if (!CanSwapDistances()) return;
        std::swap(op_.amount_, op_.secondary_);
        second_ = !second_;
        digits_.clear();
        drag_limit_.reset();
    }
    // C/D drive both unlocked contacts. Tab and field edits target one contact.
    std::optional<SurfaceTool> contact_input_;
    [[nodiscard]] bool IndependentContacts() const {
        return op_.domain_ == SurfaceDomain::EDGE &&
               (op_.tool_ == SurfaceTool::CONIC || op_.tool_ == SurfaceTool::ASYMMETRIC);
    }
    // The single viewport ball can drive equal contacts without linking the fields.
    static constexpr int kContactGrip = 3;
    static constexpr int kContactRing = 4;
    [[nodiscard]] bool HasContactRing() const {
        return op_.domain_ == SurfaceDomain::EDGE && op_.amount_ != 0. &&
               (op_.tool_ == SurfaceTool::ROUND || op_.tool_ == SurfaceTool::CHAMFER ||
                op_.tool_ == SurfaceTool::ANGLED || IndependentContacts());
    }
    [[nodiscard]] double RingDistance() const {
        return IndependentContacts() || op_.tool_ == SurfaceTool::ANGLED
                   ? op_.secondary_ : std::abs(op_.amount_);
    }
    struct SetbackStart {
        double degrees_;
        int ticks_;
        bool operator==(const SetbackStart&) const = default;
    };
    std::optional<SetbackStart> setback_start_;

    // A millimeter edit takes ownership of the second setback. Seed the drag
    // from the existing cross-section, never from the numeric angle in degrees.
    bool UseSetbacks(const SurfaceModel& model) {
        if (op_.tool_ == SurfaceTool::ASYMMETRIC) return true;
        if (op_.tool_ != SurfaceTool::ANGLED) return false;
        const auto other = ChamferParameter(model, op_, SurfaceTool::ASYMMETRIC);
        if (!other && op_.amount_ != 0.) return false;
        if (dragging_) {
            // Match TransformField's original float readout on Escape or pointer cancel.
            setback_start_ = SetbackStart{
                op_.secondary_, int(std::round(float(other.value_or(0.)) * 1000.))};
        }
        op_.tool_ = SurfaceTool::ASYMMETRIC;
        op_.secondary_ = other.value_or(0.);
        drag_limit_.reset();
        return true;
    }
    bool RestoreSetbackAngle() {
        const auto start = setback_start_;
        setback_start_.reset();
        if (!start || op_.tool_ != SurfaceTool::ASYMMETRIC ||
            std::round(op_.secondary_ * 1000.) != start->ticks_) return false;
        op_.tool_ = SurfaceTool::ANGLED;
        op_.secondary_ = start->degrees_;
        return true;
    }
    [[nodiscard]] bool SharedContactGrip() const {
        return IndependentContacts() && op_.amount_ == op_.secondary_;
    }
    [[nodiscard]] bool SecondaryGrip() const {
        if (op_.tool_ == SurfaceTool::ANGLED) return false;
        if (IndependentContacts()) return op_.amount_ > 0. && op_.secondary_ == 0.;
        return second_ && op_.Paired() && !op_.Array();
    }
    // A linked ball uses the signed ROUND command directly. Unlinked
    // balls need a capture snapshot to preserve both kernel distances.
    [[nodiscard]] bool SignedBlendGrip() const {
        return op_.domain_ == SurfaceDomain::EDGE &&
               (op_.tool_ == SurfaceTool::ROUND || op_.tool_ == SurfaceTool::CHAMFER);
    }
    [[nodiscard]] double GripValue(bool second) const {
        if (second) return op_.secondary_;
        if (dragging_ && drag_limit_ && drag_limit_->contacts_) return drag_limit_->Value(op_);
        if (SignedBlendGrip() && op_.tool_ == SurfaceTool::CHAMFER)
            return -std::abs(op_.amount_);
        return op_.amount_;
    }
    [[nodiscard]] std::optional<SurfaceDrag::Contacts> ContactBall(const SurfaceModel* model) const {
        if (dragging_ && drag_limit_) return drag_limit_->contacts_;
        if (IndependentContacts() && (!WaitingForContact() || SharedContactGrip()))
            return SurfaceDrag::Contacts{op_.tool_};
        if (op_.tool_ != SurfaceTool::ANGLED || !model) return {};
        // A mixed selection can have different ratios. Never infer one from
        // the first edge alone or assume a right angle.
        auto unit = op_;
        unit.amount_ = 1.;
        if (auto ratio = ChamferParameter(*model, unit, SurfaceTool::ASYMMETRIC))
            return SurfaceDrag::Contacts{op_.tool_, op_.secondary_, *ratio};
        return {};
    }
    void BeginDimension(int input, const SurfaceModel* model = nullptr) {
        contact_input_.reset();
        if (IndependentContacts() && (input == 'C' || input == 'D')) {
            contact_input_ = input == 'C' ? SurfaceTool::ASYMMETRIC : SurfaceTool::CONIC;
        }
        engaged_ = true;
        typing_ = input >= 0;
        matching_ = false;
        if (input == kContactGrip && SignedBlendGrip()) {
            op_.amount_ = GripValue(false);
            op_.tool_ = SurfaceTool::ROUND;
        }
        if (input == kContactGrip) {
            if (auto ball = ContactBall(model)) {
                dragging_ = true;
                const bool valid = (SharedContactGrip() || op_.tool_ == SurfaceTool::ANGLED) &&
                                   candidate_ && !running_;
                drag_limit_ = SurfaceDrag{valid ? op_.amount_ : 0., false, IndependentContacts(), 0, ball};
            }
        }
        if (input == kContactRing && HasContactRing()) {
            if (!IndependentContacts() && op_.tool_ != SurfaceTool::ANGLED) {
                op_.tool_ = op_.tool_ == SurfaceTool::CHAMFER || op_.amount_ < 0.
                                ? SurfaceTool::ASYMMETRIC : SurfaceTool::CONIC;
                op_.secondary_ = op_.amount_ = std::abs(op_.amount_);
            }
            input = 2;
        }
        if (input == 2 && op_.Paired()) dragging_ = true;
        second_ = op_.Paired() && (input == 1 || input == 2) && !symmetric_;
        digits_.clear();
    }
    void TypeDimension(double number, bool magnitude) {
        if (contact_input_ && IndependentContacts()) {
            op_.tool_ = *contact_input_;
            op_.amount_ = op_.secondary_ = std::abs(number);
        } else {
            if (second_ && op_.TwoSided()) number = -number;
            (second_ ? op_.secondary_ : op_.amount_) = magnitude ? std::abs(number) : number;
        }
    }
    [[nodiscard]] bool WaitingForContact() const {
        if (!IndependentContacts()) return false;
        if (drag_limit_ && drag_limit_->anchor_ > 0.) return false;
        return op_.amount_ == 0. || op_.secondary_ == 0.;
    }
    void ToggleSymmetry() {
        if (!op_.TwoSided()) return;
        if (!symmetric_) unlinked_distance_ = op_.secondary_;
        symmetric_ = !symmetric_;
        op_.secondary_ = symmetric_ ? op_.amount_ : unlinked_distance_;
        second_ = false;
        digits_.clear();
    }
    unsigned                  bridge_slot_{};
    bool                      tangent_ = true, snap_ = true, grid_{}, planar_{};

    struct ViewOptions {
        std::array<bool, size_t(SurfaceSection::COUNT)> folded_{};
        int                                             matcap_ = -1;
        std::optional<CameraLens>                       lens_;

        std::optional<bool> perspective_;
        bool                rail_ = true, inspector_ = true, overlays_ = true, xray_{};
        bool                curves_ = true, faces_ = true, snaps_open_{};
        bool                edges_ = true, curve_points_ = true, controls_ = true, axes_ = true;
        bool                face_points_ = true;
        int                 spacing_     = 3;

        [[nodiscard]] double Step() const {
            constexpr std::array steps{.1, .2, .5, 1., 2., 5., 10., 20., 50., 100.};
            return steps.at(spacing_);
        }

        bool operator==(const ViewOptions&) const = default;
    } view_;

    // Temporary display state lives with the workplane, not in the CAD history.
    // Indices refer to native pieces. Newly appended pieces start visible.
    std::vector<uint8_t>                hidden_;
    std::optional<std::vector<uint8_t>> before_isolate_;
    std::optional<SurfaceTool>          repeat_;

    [[nodiscard]] bool Hidden(size_t i) const {
        return i < hidden_.size() && hidden_[i];
    }

    std::optional<SurfaceTool> pending_;
    std::vector<uint32_t>      seeds_;

    // Independent curves never enter the face/edge command selection.
    // A single inspected curve owns pole handles. A group only highlights its members.
    std::vector<uint32_t> curve_group_;
    std::shared_ptr<const CurveControls> curve_;
    std::optional<uint32_t>              curve_point_;
    std::optional<glm::dvec2>            region_grip_;
    std::optional<SurfaceOperation>      curve_change_;
    double knot_percent_ = 50.;

    [[nodiscard]] bool InsertingKnot() const {
        return curve_ && pending_ == SurfaceTool::INSERT_U;
    }

    void SelectCurve(const SurfaceModel& model, uint32_t id, bool toggle) {
        if (id >= model.curves_.size()) return;
        std::vector<uint32_t> ids;
        if (toggle) {
            ids = curve_group_;
            if (curve_) ids.push_back(curve_->id_);
        }
        if (!std::erase(ids, id)) ids.push_back(id);
        Clear();
        if (ids.size() == 1) curve_ = InspectCurve(model, ids.front());
        else curve_group_ = std::move(ids);
    }

    bool BeginRebuild() {
        if (accept_ || running_ || Active() || Selected() || pending_ || matching_ ||
            (!curve_ && curve_group_.empty())) return false;
        auto ids = curve_group_;
        if (curve_) ids.push_back(curve_->id_);
        CurveRebuild options;
        if (curve_) {
            options.points_ = std::clamp(int(curve_->poles_.size()) + int(curve_->closed_), 2, 512);
            if (!curve_->can_refit_) options.method_ = RebuildMethod::POINTS;
        }
        Clear();
        op_ = SurfaceOperation{SurfaceTool::REBUILD_CURVE, SurfaceDomain::EDGE, 0, std::move(ids)};
        op_.rebuild_ = options;
        engaged_ = running_ = true;
        return true;
    }

    bool UpdateRebuild(Command command, int value) {
        if (!op_.rebuild_ || accept_) return false;
        using C = Command;
        auto& spec = *op_.rebuild_;
        switch (command) {
        case C::SURFACE_REBUILD_MODE:
            if (value < 0 || value > int(RebuildMethod::EXPLICIT)) return false;
            if (!spec.Valid()) spec = {};
            spec.method_ = RebuildMethod(value);
            break;
        case C::SURFACE_REBUILD_CORNERS: spec.corners_ = !spec.corners_; break;
        case C::SURFACE_REBUILD_TOLERANCE: spec.tolerance_ = value * .001; break;
        case C::SURFACE_REBUILD_WEIGHT: spec.weight_ = value * .001; break;
        case C::SURFACE_REBUILD_COUNT: spec.points_ = int(std::round(value * .001)); break;
        case C::SURFACE_REBUILD_DEGREE: spec.degree_ = int(std::round(value * .001)); break;
        case C::SURFACE_REBUILD_SPANS: spec.spans_ = int(std::round(value * .001)); break;
        default: return false;
        }
        candidate_.reset();
        running_ = spec.Valid();
        rejected_ = !running_;
        return true;
    }

    std::optional<OffsetGuide> offset_guide_;

    bool BeginOffset(const SurfaceModel& model) {
        if (accept_ || running_ || Active() || Selected() || matching_ || model.curves_.empty() ||
            (pending_ && pending_ != SurfaceTool::OFFSET_CURVE)) return false;
        auto ids = curve_group_;
        if (curve_) ids.push_back(curve_->id_);
        if (ids.empty()) {
            pending_ = SurfaceTool::OFFSET_CURVE;
            return true;
        }
        auto guide = CurveOffsetGuide(model, ids);
        if (!guide) {
            rejected_ = true;
            return true;
        }
        Clear();
        offset_guide_ = guide;
        op_ = SurfaceOperation{SurfaceTool::OFFSET_CURVE, SurfaceDomain::EDGE, 0, std::move(ids)};
        engaged_ = true;
        return true;
    }

    bool ChangeChain(SurfaceTool tool) {
        if (accept_ || running_ || Active() || pending_ || matching_) return false;
        if (tool == SurfaceTool::JOIN_CURVES && curve_group_.size() >= 2) {
            curve_change_ = SurfaceOperation{tool, SurfaceDomain::EDGE, 0, curve_group_, 2, 0.};
        } else if (tool == SurfaceTool::UNJOIN_CURVE && curve_ && curve_->can_unjoin_) {
            curve_change_ = SurfaceOperation{tool, SurfaceDomain::EDGE, 0, {curve_->id_}, 2, 0.};
        } else return false;
        rejected_ = false;
        running_ = accept_ = true;
        return true;
    }

    void SelectChainResult(const SurfaceModel& model, const SurfaceOperation& op, size_t oldCount) {
        Clear();
        Filter(SurfaceDomain::EDGE, false);
        if (op.tool_ == SurfaceTool::JOIN_CURVES) {
            curve_ = InspectCurve(model, std::ranges::min(op.ids_));
        } else {
            curve_group_ = op.ids_;
            for (size_t i = oldCount; i < model.curves_.size(); ++i) curve_group_.push_back(uint32_t(i));
        }
    }

    bool ChangeCurve(SurfaceTool tool, double percent = 0.) {
        if (!curve_ || accept_ || running_ || Active() ||
            (pending_ && !(InsertingKnot() && tool == SurfaceTool::INSERT_U))) return false;
        if (tool == SurfaceTool::INSERT_U) {
            if (!curve_->clamped_ || !(percent > 0. && percent < 100.)) return false;
            knot_percent_ = percent;
        } else if (tool == SurfaceTool::DEGREE_U) {
            if (!curve_->clamped_ || curve_->degree_ >= 16) return false;
        } else if (tool != SurfaceTool::REVERSE) return false;
        curve_change_ = SurfaceOperation{tool, SurfaceDomain::EDGE, 0, {curve_->id_}, 2, percent};
        rejected_ = false;
        running_ = accept_ = true;
        return true;
    }

    RegionExtrusion extrusion_;
    ExtrudePick extrude_pick_{};
    std::optional<glm::dvec3> extrude_start_, extrude_pivot_;
    bool extrude_bad_pick_{};

    bool PickingExtrusion() const { return extrude_pick_ != ExtrudePick::NONE; }

    bool BeginExtrudePick(ExtrudePick mode) {
        if (!engaged_ || !op_.TwoSided() || accept_ || dragging_ || picking_extrude_targets_ ||
            mode < ExtrudePick::NONE || mode > ExtrudePick::RESET) return false;
        extrude_start_.reset();
        extrude_bad_pick_ = false;
        extrude_pick_ = mode == extrude_pick_ ? ExtrudePick::NONE : mode;
        digits_.clear();
        drag_limit_.reset();
        if (mode == ExtrudePick::RESET) {
            extrude_pick_ = ExtrudePick::NONE;
            extrude_pivot_.reset();
            op_.extrude_axis_.reset();
            RefreshExtrusion();
        }
        return true;
    }

    // Picked points are in the original centered model frame. The first point
    // stays provisional until the second one defines a nondegenerate vector.
    bool PickExtrusion(const SurfaceModel& model, glm::dvec3 point) {
        if (!PickingExtrusion() || !op_.TwoSided() || accept_ || op_.ids_.empty() ||
            !std::isfinite(glm::length(point))) return false;
        extrude_bad_pick_ = false;
        if (extrude_pick_ == ExtrudePick::PIVOT) {
            extrude_pivot_ = point;
        } else if (!extrude_start_) {
            extrude_start_ = point;
            return true;
        } else {
            const auto delta = point - *extrude_start_;
            const auto length = glm::length(delta);
            if (!(length >= 1.e-5 && length <= 1.e6)) return extrude_bad_pick_ = true;
            const auto axis = delta / length;
            for (auto id : op_.ids_) {
                if (op_.FaceExtrude()) {
                    if (op_.piece_ >= model.pieces_.size()) return false;
                    const auto& planes = model.pieces_[op_.piece_].planes_;
                    if (id >= planes.size() || !planes[id]) return false;
                    if (std::abs(glm::dot(axis, planes[id]->normal_)) < 1.e-8)
                        return extrude_bad_pick_ = true;
                } else if (op_.Region()) {
                    auto sections = op_.source_ == ExtrudeSource::PROFILE ? model.Regions()
                        : std::span<const CurveSection>(model.sections_);
                    if (id >= sections.size()) return false;
                    if (std::abs(glm::dot(axis, sections[id].plane_.normal_)) < 1.e-8)
                        return extrude_bad_pick_ = true;
                }
            }
            extrude_pivot_ = extrude_start_;
            op_.extrude_axis_ = axis;
            op_.amount_ = length;
            if (symmetric_) op_.secondary_ = length;
            extrusion_.Resolve(model, op_);
            second_ = false;
            RefreshExtrusion();
        }
        extrude_pick_ = ExtrudePick::NONE;
        extrude_start_.reset();
        return true;
    }
    std::optional<SurfaceDrag> drag_limit_;
    bool            picking_extrude_targets_{};

    [[nodiscard]] bool SelectingRegions() const {
        return op_.source_ == ExtrudeSource::PROFILE && !picking_extrude_targets_ && !accept_ &&
               !running_ && !candidate_ && op_.amount_ == 0 && op_.secondary_ == 0 &&
               digits_.empty();
    }

    bool PickRegion(
        const SurfaceModel&       model,
        uint32_t                  id,
        std::optional<glm::dvec2> grip,
        bool                      toggle) {
        const auto regions = model.Regions();
        if (id >= regions.size()) {
            return false;
        }
        if (toggle && SelectingRegions() && !op_.ids_.empty()) {
            auto&      ids   = op_.ids_;
            const auto found = std::ranges::find(ids, id);
            if (found != ids.end()) {
                const bool last = id == ids.back();
                ids.erase(found);
                if (ids.empty()) {
                    Clear();
                } else if (last) {
                    region_grip_.reset();
                }
            } else {
                if (!CompatibleRegions(regions, ids.front(), id)) {
                    return false;
                }
                ids.push_back(id);
                region_grip_ = grip;
            }
        } else {
            const bool engaged = pending_ == SurfaceTool::EXTRUDE;
            Clear();
            op_.tool_    = SurfaceTool::EXTRUDE;
            op_.source_  = ExtrudeSource::PROFILE;
            op_.ids_     = {id};
            region_grip_ = grip;
            engaged_     = engaged;
        }
        return true;
    }

    [[nodiscard]] std::vector<uint32_t> ExtrudeTargets(const SurfaceModel& model) const {
        std::vector<uint32_t> solids;
        for (uint32_t i = 0; i < model.pieces_.size(); ++i) {
            if (!Hidden(i) && model.pieces_[i].kind_ == SurfaceKind::SOLID) {
                solids.push_back(i);
            }
        }
        return solids;
    }

    void StartFaceExtrusion(const SurfaceModel& model) {
        if (!op_.FaceExtrude()) return;
        extrusion_ = {ExtrudeMode::UNION, {op_.piece_}};
        extrusion_.automatic_ = op_.ids_.size() == 1;
        extrusion_.Resolve(model, op_);
    }

    void RefreshExtrusion() {
        candidate_.reset();
        rejected_ = op_.amount_ != 0 && op_.amount_ == -op_.secondary_;
        running_  = !picking_extrude_targets_ && !rejected_ &&
                   (op_.amount_ != 0 || op_.secondary_ != 0) &&
                   (!extrusion_.Combining() || !extrusion_.targets_.empty());
    }

    void PickExtrudeTarget(uint32_t id, bool toggle) {
        extrusion_.automatic_ = false;
        auto& ids   = extrusion_.targets_;
        auto  found = std::ranges::find(ids, id);
        if (!toggle) {
            ids                      = {id};
            picking_extrude_targets_ = false;
        } else if (found == ids.end()) {
            ids.push_back(id);
        } else {
            ids.erase(found);
        }
        RefreshExtrusion();
    }

    [[nodiscard]] const SurfaceOperation& OutputOperation() const {
        if (candidate_ && extrusion_.Combining() && !candidate_->surface_->history_.empty()) {
            return candidate_->surface_->history_.back();
        }
        return op_;
    }

    [[nodiscard]] const SurfaceOperation& Evaluation() const {
        return curve_change_ ? *curve_change_ : op_;
    }

    void Filter(SurfaceDomain domain, bool toggle) {
        unsigned bit = 1u << unsigned(domain);
        filter_      = domain == SurfaceDomain::AUTO ? kDefault : toggle ? (filter_ ^ bit) : bit;
        if (!filter_) {
            filter_ = kDefault;
        }
    }

    void ApplyFilter(int choice, bool toggle) {
        if (choice == 5) {
            filter_ = kAll;
        } else if (choice >= 0 && choice <= int(SurfaceDomain::BODY)) {
            Filter(SurfaceDomain(choice), toggle);
        } else {
            return;
        }
        // A filter controls the next pick. It never discards a passive selection
        // or closes its automatic fillet / push-face panel.
        if (Active() || pending_ || matching_ || InBoolean()) {
            Clear();
        }
    }

    [[nodiscard]] SurfaceDomain FilterName() const {
        for (int i = 1; i <= 4; ++i) {
            if (filter_ == (1u << i)) {
                return SurfaceDomain(i);
            }
        }
        return SurfaceDomain::AUTO;
    }

    [[nodiscard]] bool Allows(SurfaceDomain domain) const {
        if (InCut()) {
            if (picking_tools_) {
                return domain == SurfaceDomain::EDGE || domain == SurfaceDomain::FACE;
            }
            return domain == (CuttingCurves() ? SurfaceDomain::EDGE : SurfaceDomain::BODY);
        }
        if (op_.CurveEdit()) {
            return domain == SurfaceDomain::EDGE;
        }
        if (pending_ == SurfaceTool::EXTRUDE ||
            (op_.source_ == ExtrudeSource::PROFILE && engaged_)) {
            return domain == SurfaceDomain::EDGE || domain == SurfaceDomain::FACE;
        }
        if (pending_ && *pending_ < SurfaceTool::RECTANGLE) {
            return domain == SurfaceDomain::BODY;
        }
        if (pending_ || matching_) {
            return domain == SurfaceDomain::FACE;
        }
        return (filter_ & (1u << unsigned(domain))) != 0;
    }

    [[nodiscard]] bool BodyFirst(uint32_t piece) const {
        using D = SurfaceDomain;
        return Allows(D::BODY) && (!Selected() || op_.piece_ != piece || FilterName() == D::BODY);
    }

    [[nodiscard]] bool ShortcutNumbers() const {
        return !typing_ && !Active() && !pending_ && !matching_;
    }

    StrokeInput stroke_;
    SplineDraft spline_;

    [[nodiscard]] bool PointStroke() const {
        return op_.tool_ == SurfaceTool::LINE || op_.tool_ == SurfaceTool::SPLINE ||
               CircularTool(op_.tool_);
    }

    SplineMode spline_mode_ = SplineMode::THROUGH;

    [[nodiscard]] bool UsingSpline() const {
        return pending_ == SurfaceTool::SPLINE || op_.tool_ == SurfaceTool::SPLINE;
    }

    [[nodiscard]] SplineMode OpenSplineMode() const {
        return spline_mode_;
    }

    [[nodiscard]] bool PlanarStroke() const {
        return op_.knife_ || CanFlipArc(op_.tool_) || (planar_ && work_.Locked());
    }

    bool SetSplineMode(SplineMode mode, const SurfaceModel* model = nullptr) {
        if (!UsingSpline() || accept_ || spline_mode_ == mode ||
            (mode != SplineMode::THROUGH && mode != SplineMode::CONTROL)) {
            return false;
        }
        spline_mode_ = mode;
        if (op_.tool_ == SurfaceTool::SPLINE) {
            op_.spline_ = OpenSplineMode();
            RefreshStroke(model);
        }
        return true;
    }

    KnifeStage knife_stage_{};

    [[nodiscard]] bool FixKnifeStart() const {
        return op_.knife_ && knife_stage_ == KnifeStage::FIX_START;
    }

    [[nodiscard]] bool ContinueKnife() const {
        return op_.knife_ && knife_stage_ == KnifeStage::CONTINUE;
    }

    [[nodiscard]] size_t NextStrokeIndex() const {
        if (FixKnifeStart()) return 0;
        return op_.path_.size() - size_t(RetryingKnife());
    }

    // After a rejected knife stroke the next click replaces the endpoint.
    // Keep that endpoint in history, but never measure the retry from it.
    [[nodiscard]] bool RetryingKnife() const {
        return op_.knife_ && op_.path_.size() >= 2 && rejected_;
    }

    [[nodiscard]] bool KnifeComplete() const {
        return op_.knife_ && op_.path_.size() >= 2 && knife_stage_ == KnifeStage::EVALUATE && !rejected_;
    }

    [[nodiscard]] glm::dvec3 StrokeAnchor() const {
        return op_.StrokePoint(op_.path_.size() - (RetryingKnife() ? 2 : 1));
    }

    void RefreshStroke(const SurfaceModel* model = nullptr) {
        if (!op_.knife_ || op_.path_.empty()) knife_stage_ = KnifeStage::EVALUATE;
        else if (model) knife_stage_ = ClassifyKnife(*model, op_);
        rejected_ = false;
        running_  = CircularTool(op_.tool_) ? op_.path_.size() == CircularClicks(op_.tool_)
                                           : op_.path_.size() >= 2 && (!op_.knife_ || KnifeComplete());
        candidate_.reset();
    }

    void BeginStroke() {
        knife_stage_ = KnifeStage::EVALUATE;
        stroke_     = {};
        spline_     = {};
        op_.flip_arc_ = op_.tilt_circle_ = false;
        op_.spline_ = op_.tool_ == SurfaceTool::SPLINE ? OpenSplineMode() : SplineMode::LEGACY;
        if (op_.tool_ == SurfaceTool::SPIRAL) {
            op_.spline_ = SplineMode::NATURAL;
            op_.amount_ = 3.;
        }
    }

    Workplane                          work_;
    std::shared_ptr<const SketchPlane> support_;
    SurfaceOperation                   op_;
    SurfaceVersion                     candidate_;
    std::string                        digits_, query_;
    bool                               wire_ = true, finder_{}, isolate_{};
    int                                cursor_{};
    static constexpr int               kPageSize = 5;
    int                                page_{};
    bool                               dragging_{}, running_{}, rejected_{}, accept_{};
    bool                               operator==(const SurfaceDraft&) const = default;

    [[nodiscard]] bool Selected() const {
        return op_.plane_ || !op_.ids_.empty();
    }

    void FinishOutline(SurfaceProfile profile) {
        profile.mode_ = ProfileMode::OUTLINE;
        op_.profile_ = profile;
        op_.amount_ = 0.;
        candidate_.reset();
        digits_.clear();
        dragging_ = typing_ = rejected_ = false;
        running_ = true;
    }

    [[nodiscard]] ProfileMode DepthMode() const {
        return op_.plane_ ? ProfileMode::SEPARATE : ProfileMode::JOIN_CUT;
    }

    [[nodiscard]] bool Drawing() const {
        return (op_.Sketch() && !op_.profile_) || op_.Stroke();
    }

    // A lone sign or decimal point is an unfinished edit, never a center cut.
    [[nodiscard]] bool CompleteNumber() const {
        return digits_.empty() || digits_.find_first_of("0123456789") != std::string::npos;
    }

    [[nodiscard]] bool Active() const {
        return InCut() ||
               (Selected() && (((op_.TwoSided() || op_.tool_ == SurfaceTool::SLICE) && engaged_) ||
                               op_.Stroke() || op_.CurveEdit() || op_.Sketch() ||
                               op_.amount_ != 0 || !digits_.empty()));
    }

    [[nodiscard]] bool Immediate() const {
        using T = SurfaceTool;
        return (op_.CurveEdit() && op_.tool_ != T::OFFSET_CURVE) || op_.tool_ == T::REVERSE || op_.tool_ == T::RULED ||
               op_.tool_ == T::SWEEP || op_.tool_ == T::DEGREE_U || op_.tool_ == T::DEGREE_V ||
               op_.tool_ == T::DELETE_PIECE ||
               (op_.tool_ >= SurfaceTool::UNION && op_.tool_ <= SurfaceTool::INTERSECT);
    }

    // While picking, show the original assembly. Candidate indices can change
    // when a tool disappears or an operation creates disconnected fragments.
    bool                  picking_tools_{};
    std::vector<uint32_t> before_boolean_;

    SurfaceVersion            operands_, moved_;
    std::optional<ToolMotion> motion_;

    // Picking a cutting tool never changes the user's selection filters.
    // Restore the passive selection on Escape, including a preselected wire.
    struct CutSelection {
        SurfaceOperation                     op_;
        std::shared_ptr<const CurveControls> curve_;
        std::optional<uint32_t>              point_;
        std::vector<uint32_t>                seeds_;
    };

    std::shared_ptr<const CutSelection> before_cut_;

    [[nodiscard]] bool InCut() const {
        return op_.cut_.has_value();
    }

    [[nodiscard]] bool CuttingCurves() const {
        return InCut() && op_.domain_ == SurfaceDomain::AUTO;
    }

    [[nodiscard]] bool CanCutByAxis(const SurfaceModel& model) const {
        return InCut() && !CuttingCurves() && op_.ids_.size() == 1 && op_.cut_->tools_.empty() &&
               op_.piece_ < model.pieces_.size() &&
               model.pieces_[op_.piece_].kind_ == SurfaceKind::SOLID;
    }

    void RefreshCut() {
        candidate_.reset();
        rejected_  = false;
        op_.piece_ = CuttingCurves() || op_.ids_.empty() ? 0 : op_.ids_.front();
        running_   = !op_.ids_.empty() && !op_.cut_->tools_.empty();
    }

    void BeginCut(const SurfaceModel& model, bool wires = false) {
        auto previous = before_cut_;
        if (!previous && !pending_ && !Active()) {
            previous = std::make_shared<CutSelection>(op_, curve_, curve_point_, seeds_);
        }
        Clear();
        before_cut_ = std::move(previous);
        engaged_    = true;
        op_.tool_   = SurfaceTool::SLICE;
        op_.domain_ = wires ? SurfaceDomain::AUTO : SurfaceDomain::BODY;
        auto& cut   = op_.cut_.emplace();
        if (before_cut_) {
            const auto& last = before_cut_->op_;
            if (!wires) {
                if (last.domain_ == SurfaceDomain::BODY) {
                    for (auto id : last.ids_) {
                        if (id < model.pieces_.size() && !Hidden(id) &&
                            model.pieces_[id].kind_ != SurfaceKind::DISK) {
                            op_.ids_.push_back(id);
                        }
                    }
                } else if (
                    last.domain_ == SurfaceDomain::FACE && !last.ids_.empty() &&
                    last.piece_ < model.pieces_.size() &&
                    model.pieces_[last.piece_].kind_ != SurfaceKind::DISK) {
                    op_.ids_.push_back(last.piece_);
                }
            }
            if (auto curve = before_cut_->curve_; curve && curve->id_ < model.curves_.size()) {
                if (wires) {
                    op_.ids_ = {curve->id_};
                } else {
                    cut.tools_.push_back({curve->id_});
                }
            }
        }
        picking_tools_ = !op_.ids_.empty();
        RefreshCut();
    }

    void CancelCut() {
        auto before = before_cut_;
        Clear();
        if (before) {
            op_          = before->op_;
            curve_       = before->curve_;
            curve_point_ = before->point_;
            seeds_       = before->seeds_;
            page_        = op_.piece_ / kPageSize;
        }
    }

    [[nodiscard]] bool EligibleCutter(const SurfaceModel& model, Cutter ref) const {
        if (ref.piece_) {
            if (*ref.piece_ >= model.pieces_.size() || Hidden(*ref.piece_)) {
                return false;
            }
            const auto& piece = model.pieces_[*ref.piece_];
            if (piece.kind_ != SurfaceKind::SOLID || ref.id_ >= piece.planes_.size() ||
                !piece.planes_[ref.id_]) {
                return false;
            }
        } else if (ref.id_ >= model.curves_.size()) {
            return false;
        }
        return CuttingCurves() == ref.piece_.has_value() ||
               std::ranges::find(op_.ids_, ref.piece_.value_or(ref.id_)) == op_.ids_.end();
    }

    bool PickCut(
        const SurfaceModel& model,
        SurfaceDomain       domain,
        uint32_t            piece,
        uint32_t            id,
        bool                curve,
        bool                toggle) {
        if (!InCut() || accept_) {
            return false;
        }
        auto& blades = op_.cut_->tools_;
        auto& ids    = op_.ids_;
        auto  select = [&](auto& list, auto item, size_t limit) {
            auto where = std::ranges::find(list, item);
            if (!toggle) {
                list = {item};
            } else if (where != list.end()) {
                list.erase(where);
            } else if (list.size() < limit) {
                list.push_back(item);
            }
        };
        if (picking_tools_) {
            if (!curve && domain != SurfaceDomain::FACE) {
                return false;
            }
            Cutter ref{id};
            if (!curve) {
                ref.piece_ = piece;
            }
            if (!EligibleCutter(model, ref)) {
                return false;
            }
            select(blades, ref, 256);
            if (ids.empty() && !toggle) {
                picking_tools_ = false;
            }
        } else {
            if (CuttingCurves() != curve) {
                return false;
            }
            if (curve) {
                if (id >= model.curves_.size() ||
                    std::ranges::find(blades, Cutter{id}) != blades.end()) {
                    return false;
                }
            } else {
                if (domain != SurfaceDomain::BODY || piece >= model.pieces_.size() ||
                    Hidden(piece) || model.pieces_[piece].kind_ == SurfaceKind::DISK ||
                    std::ranges::any_of(
                        blades, [&](const auto& tool) { return tool.piece_ == piece; })) {
                    return false;
                }
                id = piece;
            }
            select(ids, id, 4096);
            if (!toggle) {
                picking_tools_ = true;
            }
        }
        RefreshCut();
        return true;
    }

    void RemoveCutPick() {
        if (picking_tools_ && !op_.cut_->tools_.empty()) {
            op_.cut_->tools_.pop_back();
        } else if (!op_.ids_.empty()) {
            picking_tools_ = false;
            op_.ids_.pop_back();
        } else if (!op_.cut_->tools_.empty()) {
            picking_tools_ = true;
            op_.cut_->tools_.pop_back();
        }
        RefreshCut();
    }

    [[nodiscard]] bool HasOperands() const {
        return InBoolean() && op_.targets_ && op_.targets_ < op_.ids_.size();
    }

    void BeginMotion(SurfaceTool kind, int axis, const SurfaceVersion& original = {}) {
        if (!HasOperands() || pending_ || accept_) {
            return;
        }
        motion_ = ToolMotion{kind, axis, kind == SurfaceTool::SCALE ? 1. : 0.};
        digits_.clear();
        // An identity placement can retain the completed result. Replacing it here
        // would flash the uncut bodies at the start of every drag.
        if (!running_ && candidate_ && (operands_ || original)) {
            moved_ = operands_ ? operands_ : original;
        } else {
            moved_.reset();
            RefreshBoolean();
        }
    }

    // Scrubbing keeps the last evaluated pair visible while the worker
    // coalesces intermediate samples. A cancelled placement never reaches history.
    void MotionAmount(double value) {
        if (!motion_) {
            return;
        }
        motion_->value_ = value;
        rejected_ =
            !(std::abs(value) <= 1.e6) || (motion_->kind_ == SurfaceTool::SCALE && value <= 0.);
        running_ = !rejected_ && CompleteNumber();
        if (!running_) {
            candidate_.reset();
            moved_.reset();
        }
    }

    void EndMotion(bool accept) {
        if (!motion_) {
            return;
        }
        if (accept && moved_) {
            operands_ = std::move(moved_);
        }
        motion_.reset();
        moved_.reset();
        digits_.clear();
        dragging_ = accept_ = false;
        if (!accept) {
            RefreshBoolean();
        }
    }

    void CancelBoolean() {
        auto previous = std::move(before_boolean_);
        Clear();
        if (!previous.empty()) {
            op_.domain_ = SurfaceDomain::BODY;
            op_.tool_   = SurfaceTool::MOVE;
            op_.piece_  = previous.front();
            op_.ids_    = std::move(previous);
            page_       = op_.piece_ / kPageSize;
        }
    }

    void SwapBoolean() {
        if (!InBoolean() || !op_.targets_ || op_.targets_ >= op_.ids_.size()) {
            return;
        }
        std::rotate(op_.ids_.begin(), op_.ids_.begin() + op_.targets_, op_.ids_.end());
        op_.targets_ = op_.ids_.size() - op_.targets_;
        RefreshBoolean();
        page_ = op_.piece_ / kPageSize;
    }

    [[nodiscard]] bool InBoolean() const {
        return engaged_ && op_.Boolean();
    }

    void RefreshBoolean(bool pick = false) {
        candidate_.reset();
        rejected_   = false;
        op_.piece_  = op_.ids_.empty() ? 0 : op_.ids_.front();
        running_    = !pick && op_.targets_ && op_.ids_.size() > op_.targets_;
        op_.amount_ = running_ ? 1. : 0.;
        pending_    = running_ ? std::nullopt : std::optional{SurfaceTool::UNION};
    }

    void BeginBoolean(const SurfaceModel& model, SurfaceTool mode = SurfaceTool::CUT) {
        std::vector<uint32_t> ids;
        if (op_.domain_ == SurfaceDomain::BODY) {
            for (auto id : op_.ids_) {
                if (id < model.pieces_.size() && model.pieces_[id].kind_ == SurfaceKind::SOLID) {
                    ids.push_back(id);
                }
            }
        }
        auto previous =
            op_.domain_ == SurfaceDomain::BODY ? std::move(op_.ids_) : std::vector<uint32_t>{};
        Clear();
        before_boolean_ = std::move(previous);
        op_.domain_     = SurfaceDomain::BODY;
        op_.tool_       = mode;
        op_.ids_        = std::move(ids);
        op_.targets_    = op_.ids_.empty() ? 0 : 1;
        picking_tools_  = op_.targets_ != 0;
        engaged_        = true;
        RefreshBoolean();
        page_ = op_.piece_ / kPageSize;
    }

    void PickBoolean(uint32_t id, bool extend) {
        auto&      ids   = op_.ids_;
        auto&      n     = op_.targets_;
        const auto split = ids.begin() + n;
        auto       first = picking_tools_ ? split : ids.begin();
        auto       last  = picking_tools_ ? ids.end() : split;
        auto       found = std::find(ids.begin(), ids.end(), id);
        if (found != ids.end() && (found < first || found >= last)) {
            // Swapping the two roles never duplicates a body.
            if (ids.size() == 2 && n == 1 && !extend) {
                std::swap(ids[0], ids[1]);
            } else {
                return;
            }
        } else if (extend && found != ids.end()) {
            ids.erase(found);
            if (!picking_tools_) {
                --n;
            }
        } else {
            if (!extend) {
                ids.erase(first, last);
                if (!picking_tools_) {
                    n = 0;
                }
            }
            if (picking_tools_) {
                ids.push_back(id);
            } else {
                ids.insert(ids.begin() + n, id);
                ++n;
            }
        }
        if (!n) {
            picking_tools_ = false;
        } else if (ids.size() == n && !extend) {
            picking_tools_ = true;
        }
        RefreshBoolean();
        page_ = id / kPageSize;
    }

    void BeginBridge() {
        Clear();
        pending_ = op_.tool_ = SurfaceTool::BRIDGE;
        op_.domain_          = SurfaceDomain::EDGE;
        op_.bridge_.emplace();
        engaged_ = true;
    }

    bool PickBridge(uint32_t id, double parameter) {
        auto& ids   = op_.ids_;
        auto  index = bridge_slot_;
        if (!op_.bridge_ || index > 1 || index > ids.size() ||
            (ids.size() > 1 - index && ids[1 - index] == id) ||
            !(parameter >= 0. && parameter <= 1.)) {
            return false;
        }
        if (index == ids.size()) {
            ids.push_back(id);
        } else {
            ids[index] = id;
        }
        auto& end      = op_.bridge_->ends_[index];
        end.parameter_ = parameter;
        end.forward_   = parameter >= .5;
        bridge_slot_   = 1;
        if (ids.size() == 2) {
            pending_.reset();
        }
        UpdateBridge();
        return true;
    }

    void UpdateBridge() {
        if (!dragging_) {
            candidate_.reset();
        }
        rejected_ = false;
        running_  = op_.ids_.size() == 2 && !pending_;
    }

    bool BeginTangent(const SurfaceModel& model, uint32_t id, double parameter) {
        auto frame = TangentSupport(model, id, parameter);
        if (!frame) return false;
        const bool reverse = op_.flip_arc_;
        Clear();
        op_.tool_ = SurfaceTool::TANGENT_ARC;
        op_.plane_ = *frame;
        op_.flip_arc_ = reverse;
        support_ = std::make_shared<const SketchPlane>(FreePlane(*frame));
        engaged_ = true;
        spline_.Set(op_, 0, {});
        return true;
    }

    void BeginDrawing(SurfaceTool tool, const MeshVersion& version) {
        const auto target = op_.piece_;
        Clear();
        op_.piece_ = target;
        op_.tool_  = tool;
        op_.plane_ = work_.OffsetFrame();
        support_   = std::make_shared<const SketchPlane>(
            DrawingSupport(version, *op_.plane_, !PointStroke()));
        BeginStroke();
        engaged_ = true;
    }

    [[nodiscard]] const SketchPlane& Support(const SurfaceModel& model) const {
        if (support_) {
            return *support_;
        }
        return model.pieces_.at(op_.piece_).planes_.at(op_.ids_.at(0)).value();
    }

    void Clear() {
        const auto rectangle = rectangle_;
        const auto mode   = spline_mode_;
        const auto work   = work_;
        const auto filter = filter_;
        const bool wire = wire_, tangent = tangent_, snap = snap_, grid = grid_;
        const bool isolated = isolate_, planar = planar_;
        const auto view   = view_;
        auto       hidden = std::move(hidden_);
        auto       prior  = std::move(before_isolate_);
        const auto repeat = repeat_;
        *this             = {};
        hidden_           = std::move(hidden);
        before_isolate_   = std::move(prior);
        repeat_           = repeat;
        view_             = view;
        rectangle_        = rectangle;
        spline_mode_      = mode;
        work_             = work;
        filter_           = filter;
        wire_             = wire;
        tangent_          = tangent;
        grid_             = grid;
        snap_             = snap;
        isolate_          = isolated;
        planar_           = planar;
    }
};
}
#endif
